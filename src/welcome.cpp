#include "welcome.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>

namespace {

// /usr/share/hurunagus when nothing else is given: the payload root the image
// bakes, same directory the config payload lives under.
QString defaultPayloadRoot()
{
    return QStringLiteral("/usr/share/hurunagus");
}

}  // namespace

Welcome::Welcome(QString payloadRoot, QObject *parent)
    : QObject(parent)
    , m_payloadRoot(payloadRoot.isEmpty() ? defaultPayloadRoot() : std::move(payloadRoot))
{
}

Welcome::~Welcome()
{
    // Same reason as Status: a destroyed QProcess that is still running aborts
    // with "Destroyed while process is still running" and orphans flatpak.
    if (m_install && m_install->state() != QProcess::NotRunning) {
        m_install->kill();
        m_install->waitForFinished(2000);
    }
}

QString Welcome::payloadPath(const QString &name) const
{
    return m_payloadRoot + QLatin1Char('/') + name;
}

// One line per app: the flatpak id, optionally followed by "  # summary".
// Blank lines and comments are ignored, so the file can be curated by hand.
QVariantList Welcome::parseFlatpakList(const QString &text)
{
    QVariantList rows;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;

        QString summary;
        const int hash = line.indexOf(QLatin1Char('#'));
        if (hash > 0) {
            summary = line.mid(hash + 1).trimmed();
            line = line.left(hash).trimmed();
        }
        if (line.isEmpty())
            continue;

        QVariantMap row;
        row.insert(QStringLiteral("id"), line);
        row.insert(QStringLiteral("name"), line.section(QLatin1Char('.'), -1));
        row.insert(QStringLiteral("summary"), summary);
        row.insert(QStringLiteral("installed"), false);
        rows.append(row);
    }
    return rows;
}

// `rpm-ostree db diff` output: section headers, then indented entries. An
// upgrade prints "pkg old -> new"; an add or remove prints just "pkg version".
QVariantList Welcome::parseDbDiff(const QString &text)
{
    QVariantList rows;
    QString section;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (!line.startsWith(QLatin1Char(' ')) && line.endsWith(QLatin1Char(':'))) {
            section = line.left(line.size() - 1).trimmed().toLower();
            continue;
        }
        if (section.isEmpty())
            continue;

        QString name = line;
        QString detail;
        // Real formats, from the box rather than from memory:
        //   Added:/Removed:  "pipewire-config-raop-1.6.12-1.fc45.x86_64"
        //   Upgraded:        "kmscon 10.1.2-1.fc45 -> 10.1.3-2.fc45"
        // so an upgrade names the package, then gives two versions around the
        // arrow, while an add/remove carries a single NVR to be stripped.
        const int arrow = line.indexOf(QStringLiteral(" -> "));
        if (arrow > 0) {
            const QString left = line.left(arrow).trimmed();
            const QString right = line.mid(arrow + 4).trimmed();
            const int space = left.indexOf(QLatin1Char(' '));
            if (space > 0) {
                name = left.left(space);
                detail = left.mid(space + 1).trimmed() + QStringLiteral(" -> ") + right;
            } else {
                name = left;
                detail = right;
            }
        }
        // Strip the trailing version off "name-1.2.3-1.fc45.x86_64" only when the
        // arrow form is absent: with an arrow the versions are already separate.
        if (detail.isEmpty() && name.contains(QLatin1Char('-'))) {
            const QStringList parts = name.split(QLatin1Char('-'));
            if (parts.size() > 2) {
                QStringList keep = parts;
                keep.removeLast();
                keep.removeLast();
                name = keep.join(QLatin1Char('-'));
            }
        }

        QVariantMap row;
        row.insert(QStringLiteral("section"), section);
        row.insert(QStringLiteral("name"), name);
        row.insert(QStringLiteral("detail"), detail);
        rows.append(row);
    }
    return rows;
}

void Welcome::readList()
{
    m_flatpaks.clear();
    m_candidates.clear();
    m_installedCount = 0;

    QFile file(payloadPath(QStringLiteral("flatpaks.list")));
    m_listPresent = file.exists() && file.open(QIODevice::ReadOnly | QIODevice::Text);
    if (!m_listPresent)
        return;

    const QVariantList parsed = parseFlatpakList(QString::fromUtf8(file.readAll()));
    file.close();

    // One call for the whole installed set instead of one per row.
    QProcess process;
    process.start(QStringLiteral("flatpak"),
                  {QStringLiteral("list"), QStringLiteral("--app"),
                   QStringLiteral("--columns=application")});
    process.waitForFinished(15000);
    QSet<QString> installed;
    for (const QString &line : QString::fromUtf8(process.readAllStandardOutput())
                                   .split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        installed.insert(line.trimmed());

    for (const QVariant &entry : parsed) {
        QVariantMap row = entry.toMap();
        const QString id = row.value(QStringLiteral("id")).toString();
        const bool present = installed.contains(id);
        row.insert(QStringLiteral("installed"), present);
        if (present)
            ++m_installedCount;
        else
            m_candidates.append(id);
        m_flatpaks.append(row);
    }
}

void Welcome::readChangelog()
{
    m_changelog.clear();
    m_changelogTitle.clear();
    QFile file(payloadPath(QStringLiteral("changelog.md")));
    if (!file.exists() || !file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;
    m_changelog = QString::fromUtf8(file.readAll());
    // First markdown heading becomes the section title.
    const QStringList lines = m_changelog.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("# "))) {
            m_changelogTitle = trimmed.mid(2).trimmed();
            break;
        }
    }
}

void Welcome::readDelta()
{
    m_changes.clear();
    m_changeSummary.clear();

    QProcess process;
    process.start(QStringLiteral("rpm-ostree"), {QStringLiteral("db"), QStringLiteral("diff")});
    if (!process.waitForFinished(30000)) {
        m_changeSummary = tr("Could not read the package delta (rpm-ostree is slow or absent).");
        return;
    }
    const QString text = QString::fromUtf8(process.readAllStandardOutput());
    if (text.trimmed().isEmpty()) {
        m_changeSummary = tr("Nothing to compare: this is the only deployment on the box.");
        return;
    }
    m_changes = parseDbDiff(text);

    int added = 0;
    int removed = 0;
    int upgraded = 0;
    for (const QVariant &entry : m_changes) {
        const QString section = entry.toMap().value(QStringLiteral("section")).toString();
        if (section == QLatin1String("added"))
            ++added;
        else if (section == QLatin1String("removed"))
            ++removed;
        else
            ++upgraded;
    }
    m_changeSummary = tr("%1 added, %2 removed, %3 upgraded against the previous deployment")
                          .arg(added)
                          .arg(removed)
                          .arg(upgraded);
}

void Welcome::refresh()
{
    readList();
    readChangelog();
    readDelta();
    emit changed();
}

void Welcome::appendLog(const QString &text)
{
    if (text.isEmpty())
        return;
    m_log += text;
    emit logChanged();
}

void Welcome::install(const QStringList &ids)
{
    if (m_busy || ids.isEmpty())
        return;

    m_log.clear();
    m_logIsError = false;
    m_lastExit = 0;
    m_busy = true;
    emit logChanged();
    emit changed();

    QStringList arguments{QStringLiteral("install"), QStringLiteral("--user"), QStringLiteral("-y"),
                          QStringLiteral("flathub")};
    arguments += ids;

    m_install = new QProcess(this);
    m_install->setProgram(QStringLiteral("flatpak"));
    m_install->setArguments(arguments);
    m_install->setProcessChannelMode(QProcess::MergedChannels);
    appendLog(QStringLiteral("$ flatpak ") + arguments.join(QLatin1Char(' ')) + QLatin1Char('\n'));

    connect(m_install, &QProcess::readyReadStandardOutput, this, [this]() {
        appendLog(QString::fromUtf8(m_install->readAllStandardOutput()));
    });
    connect(m_install, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) {
                appendLog(QString::fromUtf8(m_install->readAllStandardOutput()));
                m_lastExit = status == QProcess::NormalExit ? exitCode : -1;
                m_logIsError = m_lastExit != 0;
                m_busy = false;
                m_install->deleteLater();
                m_install = nullptr;
                // Re-read so the rows show what landed, not what was asked for.
                readList();
                emit logChanged();
                emit changed();
                emit finished(m_lastExit == 0);
            });
    m_install->start();
}
