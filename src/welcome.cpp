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

// Terminate first so flatpak/rpm-ostree can stop cleanly; kill only as fallback.
void terminateProcess(QProcess *process)
{
    if (!process || process->state() == QProcess::NotRunning)
        return;
    process->terminate();
    if (!process->waitForFinished(1000)) {
        process->kill();
        process->waitForFinished(1000);
    }
}

}  // namespace

Welcome::Welcome(QString payloadRoot, QObject *parent)
    : QObject(parent)
    , m_payloadRoot(payloadRoot.isEmpty() ? defaultPayloadRoot() : std::move(payloadRoot))
{
    m_listTimer.setSingleShot(true);
    m_listTimer.setInterval(15000);
    connect(&m_listTimer, &QTimer::timeout, this, [this]() {
        if (m_list) {
            m_listTimedOut = true;
            m_list->kill();
        }
    });
    m_deltaTimer.setSingleShot(true);
    m_deltaTimer.setInterval(30000);
    connect(&m_deltaTimer, &QTimer::timeout, this, [this]() {
        if (m_delta) {
            m_deltaTimedOut = true;
            m_delta->kill();
        }
    });
}

Welcome::~Welcome()
{
    // Same reason as Status: a destroyed QProcess that is still running aborts
    // with "Destroyed while process is still running" and orphans flatpak.
    m_listTimer.stop();
    m_deltaTimer.stop();
    terminateProcess(m_install);
    terminateProcess(m_list);
    terminateProcess(m_delta);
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
    QSet<QString> seen;
    // App ids are [A-Za-z0-9_.-] and never start with '-': the file is trusted
    // image content, but a malformed line must not become a flatpak option
    // (--system and friends) when the ids are passed as install arguments.
    static const QRegularExpression idPattern(
        QStringLiteral(R"re(^[A-Za-z0-9_][A-Za-z0-9_.\-]*$)re"));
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
        if (line.isEmpty() || !idPattern.match(line).hasMatch() || seen.contains(line))
            continue;
        seen.insert(line);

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
        // Headers are flush left, entries indented -- judge the *raw* line:
        // testing the trimmed line for a leading space can never fire.
        const bool indented =
            raw.startsWith(QLatin1Char(' ')) || raw.startsWith(QLatin1Char('\t'));
        if (!indented && line.endsWith(QLatin1Char(':'))) {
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
        // The stripped "version-release.arch" becomes the detail instead of
        // being thrown away, so added/removed rows show what they carried.
        if (detail.isEmpty() && name.contains(QLatin1Char('-'))) {
            const QStringList parts = name.split(QLatin1Char('-'));
            if (parts.size() > 2) {
                detail = parts.mid(parts.size() - 2).join(QLatin1Char('-'));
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

void Welcome::beginListRead(bool afterInstall)
{
    m_afterInstallList = afterInstall;
    m_refreshing = true;
    m_installedKnown = false;
    m_candidates.clear();
    m_installedCount = 0;
    m_listOutput.clear();
    m_listTimedOut = false;
    m_listSettled = false;

    QFile file(payloadPath(QStringLiteral("flatpaks.list")));
    m_listPresent = file.exists() && file.open(QIODevice::ReadOnly | QIODevice::Text);
    m_pendingFlatpaks = m_listPresent ? parseFlatpakList(QString::fromUtf8(file.readAll()))
                                      : QVariantList();
    if (m_listPresent)
        file.close();
    // Show the rows at once (installed unknown until flatpak answers); the
    // QML disables ticking/installing while installedKnown is false.
    m_flatpaks = m_pendingFlatpaks;
    emit changed();

    if (!m_listPresent) {
        m_flatpaks.clear();
        m_pendingFlatpaks.clear();
        continueAfterList();
        return;
    }

    // One call for the whole installed set instead of one per row.
    auto *proc = new QProcess(this);
    m_list = proc;
    proc->setProgram(QStringLiteral("flatpak"));
    proc->setArguments({QStringLiteral("list"), QStringLiteral("--app"),
                        QStringLiteral("--columns=application")});
    proc->setProcessChannelMode(QProcess::SeparateChannels);
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        if (m_list == proc)
            m_listOutput += proc->readAllStandardOutput();
    });
    connect(proc, &QProcess::finished, this,
            [this, proc](int exitCode, QProcess::ExitStatus status) {
                if (m_listSettled || m_list != proc)
                    return;
                m_listSettled = true;
                m_listOutput += proc->readAllStandardOutput();
                proc->deleteLater();
                m_list = nullptr;
                m_listTimer.stop();
                applyInstalledList(!m_listTimedOut && status == QProcess::NormalExit
                                   && exitCode == 0);
                continueAfterList();
            });

    proc->start();
    m_listTimer.start();
    if (!proc->waitForStarted(2000)) {
        if (!m_listSettled) {
            m_listSettled = true;
            proc->deleteLater();
            if (m_list == proc)
                m_list = nullptr;
            m_listTimer.stop();
            applyInstalledList(false);
            continueAfterList();
        }
    }
}

void Welcome::applyInstalledList(bool ok)
{
    m_installedKnown = ok;
    if (!ok) {
        // Fail closed: unknown is not "nothing installed". No candidates, so
        // autostart does not offer the list on the strength of a failed call.
        m_candidates.clear();
        m_installedCount = 0;
        m_flatpaks = m_pendingFlatpaks;
        m_logIsError = true;
        appendLog(tr("Could not check which flatpaks are installed "
                     "(flatpak list failed or timed out).\n"));
        return;
    }

    QSet<QString> installed;
    for (const QString &line : QString::fromUtf8(m_listOutput)
                                   .split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        installed.insert(line.trimmed());

    m_installedCount = 0;
    m_candidates.clear();
    m_flatpaks.clear();
    for (const QVariant &entry : m_pendingFlatpaks) {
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

void Welcome::continueAfterList()
{
    emit changed();
    if (m_refreshWantsDelta) {
        m_refreshWantsDelta = false;
        startDelta();
        return;
    }
    m_refreshing = false;
    emit changed();
    emit refreshed();
    if (m_afterInstallList) {
        m_afterInstallList = false;
        emit logChanged();
        emit finished(m_pendingInstallOk);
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

void Welcome::startDelta()
{
    m_changes.clear();
    m_changeSummary.clear();
    m_deltaOutput.clear();
    m_deltaTimedOut = false;
    m_deltaSettled = false;

    auto *proc = new QProcess(this);
    m_delta = proc;
    proc->setProgram(QStringLiteral("rpm-ostree"));
    proc->setArguments({QStringLiteral("db"), QStringLiteral("diff")});
    proc->setProcessChannelMode(QProcess::SeparateChannels);
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        if (m_delta == proc)
            m_deltaOutput += proc->readAllStandardOutput();
    });
    connect(proc, &QProcess::finished, this,
            [this, proc](int exitCode, QProcess::ExitStatus status) {
                if (m_deltaSettled || m_delta != proc)
                    return;
                m_deltaSettled = true;
                m_deltaOutput += proc->readAllStandardOutput();
                proc->deleteLater();
                m_delta = nullptr;
                m_deltaTimer.stop();
                applyDelta(!m_deltaTimedOut && status == QProcess::NormalExit && exitCode == 0);
                m_refreshing = false;
                emit changed();
                emit refreshed();
            });

    proc->start();
    m_deltaTimer.start();
    if (!proc->waitForStarted(2000)) {
        if (!m_deltaSettled) {
            m_deltaSettled = true;
            proc->deleteLater();
            if (m_delta == proc)
                m_delta = nullptr;
            m_deltaTimer.stop();
            applyDelta(false);
            m_refreshing = false;
            emit changed();
            emit refreshed();
        }
    }
}

void Welcome::applyDelta(bool ok)
{
    if (!ok) {
        // A failed diff is not "the only deployment": say it could not be read.
        m_changes.clear();
        m_changeSummary =
            tr("Could not read the package delta (rpm-ostree is slow, absent, or failed).");
        return;
    }
    const QString text = QString::fromUtf8(m_deltaOutput);
    if (text.trimmed().isEmpty()) {
        m_changes.clear();
        m_changeSummary = tr("Nothing to compare: this is the only deployment on the box.");
        return;
    }
    m_changes = parseDbDiff(text);

    int added = 0;
    int removed = 0;
    int upgraded = 0;
    int other = 0;
    for (const QVariant &entry : m_changes) {
        const QString section = entry.toMap().value(QStringLiteral("section")).toString();
        if (section == QLatin1String("added"))
            ++added;
        else if (section == QLatin1String("removed"))
            ++removed;
        else if (section == QLatin1String("upgraded"))
            ++upgraded;
        else
            ++other;
    }
    m_changeSummary = tr("%1 added, %2 removed, %3 upgraded against the previous deployment")
                          .arg(added)
                          .arg(removed)
                          .arg(upgraded);
    if (other > 0)
        m_changeSummary += tr(" (%1 other)").arg(other);
}

void Welcome::refresh()
{
    if (m_busy || m_refreshing)
        return;
    readChangelog();
    m_refreshWantsDelta = true;
    beginListRead(false);
}

void Welcome::refreshCandidates()
{
    if (m_busy || m_refreshing)
        return;
    m_refreshWantsDelta = false;
    beginListRead(false);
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
    if (m_busy || m_refreshing)
        return;

    // Defence in depth (the list parser already validates): never let an id
    // beginning with '-' reach flatpak as an option, and install each once.
    QStringList clean;
    for (const QString &id : ids) {
        if (!id.isEmpty() && !id.startsWith(QLatin1Char('-')) && !clean.contains(id))
            clean.append(id);
    }
    if (clean.isEmpty())
        return;

    m_log.clear();
    m_logIsError = false;
    m_lastExit = 0;
    m_busy = true;
    emit logChanged();
    emit changed();

    QStringList arguments{QStringLiteral("install"), QStringLiteral("--user"), QStringLiteral("-y"),
                          QStringLiteral("flathub")};
    arguments += clean;

    m_install = new QProcess(this);
    m_install->setProgram(QStringLiteral("flatpak"));
    m_install->setArguments(arguments);
    m_install->setProcessChannelMode(QProcess::MergedChannels);
    appendLog(QStringLiteral("$ flatpak ") + arguments.join(QLatin1Char(' ')) + QLatin1Char('\n'));

    connect(m_install, &QProcess::readyReadStandardOutput, this, [this]() {
        if (m_install)
            appendLog(QString::fromUtf8(m_install->readAllStandardOutput()));
    });
    connect(m_install, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) {
                if (!m_install)
                    return;
                appendLog(QString::fromUtf8(m_install->readAllStandardOutput()));
                m_lastExit = status == QProcess::NormalExit ? exitCode : -1;
                m_logIsError = m_lastExit != 0;
                m_pendingInstallOk = m_lastExit == 0;
                m_busy = false;
                m_install->deleteLater();
                m_install = nullptr;
                // Re-read (async) so the rows show what landed, not what was
                // asked for; finished(ok) follows when that read settles.
                beginListRead(true);
            });
    m_install->start();
    if (!m_install->waitForStarted(2000)) {
        // Could not start at all: report it instead of leaving busy set with
        // only the echoed command in the log.
        m_install->deleteLater();
        m_install = nullptr;
        m_lastExit = -1;
        m_logIsError = true;
        m_busy = false;
        appendLog(tr("Could not run flatpak.\n"));
        emit logChanged();
        emit changed();
        emit finished(false);
    }
}
