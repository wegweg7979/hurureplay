#include "status.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace {

// `cp -a` keeps the ORIGINAL file's mtime on the backup, so a replay's backups
// cannot be found by date. The stamp lives in the name instead -- that is the
// only ordering there is.
const QRegularExpression &backupName()
{
    static const QRegularExpression re(
        QStringLiteral(R"re(\.pre-hurunagus-(\d+)$)re"));
    return re;
}

QString formatStamp(qint64 seconds)
{
    return QDateTime::fromSecsSinceEpoch(seconds).toString(QStringLiteral("d MMM HH:mm"));
}

void walkIds(const QJsonValue &value, QStringList *ids, QStringList *disabled)
{
    if (value.isArray()) {
        const QJsonArray array = value.toArray();
        for (const QJsonValue &entry : array)
            walkIds(entry, ids, disabled);
        return;
    }
    if (!value.isObject())
        return;

    const QJsonObject object = value.toObject();
    const QJsonValue id = object.value(QStringLiteral("id"));
    if (id.isString() && !id.toString().isEmpty() && !ids->contains(id.toString()))
        ids->append(id.toString());

    const QJsonValue off = object.value(QStringLiteral("disabledPlugins"));
    if (off.isArray()) {
        const QJsonArray array = off.toArray();
        for (const QJsonValue &entry : array) {
            if (entry.isString() && !disabled->contains(entry.toString()))
                disabled->append(entry.toString());
        }
    }

    for (auto it = object.begin(); it != object.end(); ++it) {
        if (it.key() == QLatin1String("id") || it.key() == QLatin1String("disabledPlugins"))
            continue;
        walkIds(it.value(), ids, disabled);
    }
}

}  // namespace

Status::Status(const QString &payloadDir, const QString &home, QObject *parent,
               bool readOnlyScan)
    : QObject(parent),
      m_payloadDir(payloadDir.isEmpty()
                       ? QStringLiteral("/usr/share/hurunagus/config")
                       : payloadDir),
      m_home(home.isEmpty() ? QDir::homePath() : home),
      m_readOnlyScan(readOnlyScan)
{
    m_themeConf = QStringLiteral("/usr/share/hurunagus/theme.conf");
    if (!payloadDir.isEmpty()) {
        // A test payload carries its theme.conf beside the tree, which is how the
        // script's own HURUNAGUS_THEME_CONF override works.
        const QString local = QDir(QFileInfo(m_payloadDir).absolutePath())
                                  .absoluteFilePath(QStringLiteral("theme.conf"));
        if (QFileInfo::exists(local))
            m_themeConf = local;
    }
    readState();
}

// Quitting while a scan or a replay is still running otherwise leaves Qt warning
// "QProcess: Destroyed while process is still running" and orphans the child.
// Terminate first so a replay caught mid-write gets a chance to stop cleanly;
// kill only if it ignores that. The deployment read is tracked too now.
Status::~Status()
{
    for (QProcess *process : {m_scan, m_replay, m_deployments}) {
        if (!process || process->state() == QProcess::NotRunning)
            continue;
        process->terminate();
        if (!process->waitForFinished(1000)) {
            process->kill();
            process->waitForFinished(1000);
        }
    }
}

QString Status::statePath() const
{
    return m_home + QStringLiteral("/.local/state/hurunagus/replay-helper.json");
}

QString Status::executablePath() const
{
    const QString found = QStandardPaths::findExecutable(
        QStringLiteral("omarchy-hurunagus-configs"));
    if (!found.isEmpty())
        return found;
    // /usr/sbin is not on a normal user's PATH on every distro setup, and atomic
    // Fedora puts the tool there.
    return QStringLiteral("/usr/sbin/omarchy-hurunagus-configs");
}

QProcessEnvironment Status::childEnv() const
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // --home / --payload-dir are testing seams; carrying them into the child is
    // what makes the measurement and the write agree.
    if (m_home != QDir::homePath())
        env.insert(QStringLiteral("HOME"), m_home);
    if (!m_payloadDir.isEmpty()
        && m_payloadDir != QLatin1String("/usr/share/hurunagus/config")) {
        env.insert(QStringLiteral("HURUNAGUS_CONFIGS_DIR"), m_payloadDir);
        env.insert(QStringLiteral("HURUNAGUS_THEME_CONF"), m_themeConf);
    }
    return env;
}

QString Status::commandText(bool noTheme, bool noReload)
{
    QString command = QStringLiteral("omarchy-hurunagus-configs");
    if (noTheme)
        command += QStringLiteral(" --no-theme");
    if (noReload)
        command += QStringLiteral(" --no-reload");
    return command;
}

QVector<Status::PlanLine> Status::parsePlan(const QString &text, int *created, int *backedUp,
                                            int *identical)
{
    QVector<PlanLine> lines;
    int create = 0;
    int backup = 0;
    int same = 0;

    const QStringList rows = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &row : rows) {
        const int tab = row.indexOf(QLatin1Char('\t'));
        if (tab <= 0)
            continue;
        PlanLine line{row.left(tab), row.mid(tab + 1)};
        if (line.action != QLatin1String("identical")
            && line.action != QLatin1String("create")
            && line.action != QLatin1String("backup"))
            continue;
        if (line.action == QLatin1String("create"))
            ++create;
        else if (line.action == QLatin1String("backup"))
            ++backup;
        else
            ++same;
        lines.append(line);
    }

    if (created)
        *created = create;
    if (backedUp)
        *backedUp = backup;
    if (identical)
        *identical = same;
    return lines;
}

QVector<Status::Deployment> Status::parseDeployments(const QByteArray &json)
{
    QVector<Deployment> deployments;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return deployments;

    const QJsonArray array = document.object().value(QStringLiteral("deployments")).toArray();
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        Deployment deployment;
        deployment.version = object.value(QStringLiteral("version")).toString();
        deployment.checksum = object.value(QStringLiteral("checksum")).toString();
        deployment.reference = object.value(QStringLiteral("container-image-reference")).toString();
        deployment.booted = object.value(QStringLiteral("booted")).toBool();
        deployment.staged = object.value(QStringLiteral("staged")).toBool();
        const QJsonValue stamp = object.value(QStringLiteral("timestamp"));
        if (stamp.isDouble())
            deployment.timestamp = formatStamp(static_cast<qint64>(stamp.toDouble()));
        deployments.append(deployment);
    }
    return deployments;
}

QPair<QString, QString> Status::parseThemeConf(const QString &text)
{
    QPair<QString, QString> theme;
    const QRegularExpression re(QStringLiteral(R"re(^\s*(THEME|BACKGROUND)\s*=\s*["']?([^"'\n]*)["']?\s*$)re"),
                                QRegularExpression::MultilineOption);
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto match = it.next();
        if (match.captured(1) == QLatin1String("THEME"))
            theme.first = match.captured(2).trimmed();
        else
            theme.second = match.captured(2).trimmed();
    }
    return theme;
}

QStringList Status::shellIds(const QByteArray &json)
{
    QStringList ids;
    QStringList disabled;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError)
        return ids;
    walkIds(document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object()),
            &ids, &disabled);
    for (const QString &off : disabled)
        ids.removeAll(off);
    return ids;
}

QVariantList Status::computePluginRisk(const QByteArray &userShell, const QByteArray &payloadShell,
                                       const QStringList &localPlugins)
{
    const QStringList running = shellIds(userShell);
    const QStringList payload = shellIds(payloadShell);

    QVariantList risky;
    for (const QString &id : running) {
        if (payload.contains(id))
            continue;
        if (!localPlugins.contains(id))
            continue;
        risky.append(QVariantMap{{QStringLiteral("id"), id}});
    }
    return risky;
}

void Status::readState()
{
    QFile file(statePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return;
    const QJsonObject object = document.object();
    m_seenImage = object.value(QStringLiteral("seenImage")).toString();
    m_lastReplayAt = object.value(QStringLiteral("lastReplayAt")).toString();
    m_lastReplayImage = object.value(QStringLiteral("lastReplayImage")).toString();
    m_noTheme = object.value(QStringLiteral("noTheme")).toBool(false);
    m_noReload = object.value(QStringLiteral("noReload")).toBool(false);
    m_seenImageOnOpen = m_seenImage;
    m_previousImage = m_seenImage;
}

void Status::writeState(const QStringList &fields)
{
    if (fields.isEmpty())
        return;
    const QFileInfo info(statePath());
    if (!QDir().mkpath(info.absolutePath()))
        return;

    // Merge-on-write under a lock: start from what is on disk now and overlay
    // only the fields this caller owns. Writing our whole in-memory snapshot
    // would clobber newer fields another process (a --check timer, a
    // second window) recorded since we read the file at construction.
    QLockFile lock(statePath() + QStringLiteral(".lock"));
    const bool locked = lock.tryLock(1000);
    Q_UNUSED(locked);

    QJsonObject object;
    QFile existing(statePath());
    if (existing.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QJsonDocument document = QJsonDocument::fromJson(existing.readAll());
        if (document.isObject())
            object = document.object();
    }

    if (fields.contains(QStringLiteral("seenImage")))
        object.insert(QStringLiteral("seenImage"), m_seenImage);
    if (fields.contains(QStringLiteral("lastReplayAt")))
        object.insert(QStringLiteral("lastReplayAt"), m_lastReplayAt);
    if (fields.contains(QStringLiteral("lastReplayImage")))
        object.insert(QStringLiteral("lastReplayImage"), m_lastReplayImage);
    if (fields.contains(QStringLiteral("noTheme")))
        object.insert(QStringLiteral("noTheme"), m_noTheme);
    if (fields.contains(QStringLiteral("noReload")))
        object.insert(QStringLiteral("noReload"), m_noReload);

    // Atomic: a half-written state file would be read as "no state" and make the
    // app claim the image changed on the next start.
    QSaveFile file(statePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
    file.commit();
}

void Status::rememberFlags(bool noTheme, bool noReload)
{
    if (m_noTheme == noTheme && m_noReload == noReload)
        return;
    m_noTheme = noTheme;
    m_noReload = noReload;
    writeState({QStringLiteral("noTheme"), QStringLiteral("noReload")});
    emit changed();
}

void Status::readThemeConf()
{
    // Clear first: a deleted/unreadable theme.conf must not leave the previous
    // scan's theme and wallpaper on screen.
    m_themeName.clear();
    m_background.clear();
    QFile file(m_themeConf);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;
    const QPair<QString, QString> theme =
        parseThemeConf(QString::fromUtf8(file.readAll()));
    m_themeName = theme.first;
    m_background = theme.second;
}

QVariantList Status::scanBackups(const QString &payloadDir, const QString &home)
{
    QVariantList backups;
    if (!QFileInfo(payloadDir).isDir())
        return backups;

    // A backup is always the sibling of a payload file: <path>.pre-hurunagus-<ts>.
    // So the payload's own directories are the only ones that need listing. A
    // recursive walk of the payload's roots instead cost ten seconds a scan here
    // -- ~/.local alone is 188 GB -- and a walk of $HOME as a whole also stalls
    // on the rclone FUSE mounts (~/GoogleDrive, ~/iCloudDrive).
    QSet<QString> directories;
    QDirIterator payload(payloadDir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                         QDirIterator::Subdirectories);
    const QDir root(payloadDir);
    while (payload.hasNext())
        directories.insert(root.relativeFilePath(payload.next()).section(QLatin1Char('/'), 0, -2));

    QMap<QString, int> counts;
    for (const QString &relative : directories) {
        const QString path = relative.isEmpty() ? home : home + QLatin1Char('/') + relative;
        const QStringList names =
            QDir(path).entryList({QStringLiteral("*.pre-hurunagus-*")},
                                 QDir::Files | QDir::Hidden | QDir::System
                                     | QDir::NoDotAndDotDot);
        for (const QString &name : names) {
            const auto match = backupName().match(name);
            if (match.hasMatch())
                counts[match.captured(1)] += 1;
        }
    }

    QList<qint64> stamps;
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        bool ok = false;
        const qint64 stamp = it.key().toLongLong(&ok);
        if (ok)
            stamps.append(stamp);
    }
    std::sort(stamps.begin(), stamps.end(), std::greater<qint64>());
    for (int i = 0; i < stamps.size() && i < 5; ++i) {
        const qint64 stamp = stamps.at(i);
        backups.append(QVariantMap{
            {QStringLiteral("stamp"), QString::number(stamp)},
            {QStringLiteral("when"), formatStamp(stamp)},
            {QStringLiteral("count"), counts.value(QString::number(stamp))},
        });
    }
    return backups;
}

void Status::collectBackups()
{
    m_backups = m_payloadPresent ? scanBackups(m_payloadDir, m_home) : QVariantList();
}

// A scan that could not produce a verdict. Distinct from "no payload": the
// directory is there, but the tool crashed, would not start, or printed no
// usable plan -- none of which may be reported as "in sync".
void Status::failScan(const QString &message)
{
    m_scanFailed = true;
    m_scanError = message;
    m_entries.clear();
    m_created = m_backedUp = m_identical = m_changes = 0;
    m_logIsError = true;
    appendLog(message);
    emit changed();
}

void Status::clearDeploymentContext()
{
    m_imageVersion.clear();
    m_imageDigest.clear();
    m_imageBootedAt.clear();
    m_previousImage = m_seenImageOnOpen;
    m_imageChanged = false;
    m_staged = false;
    m_stagedVersion.clear();
}

void Status::refresh()
{
    if (m_scanning || running())
        return;

    m_scanning = true;
    m_scanFailed = false;
    m_scanError.clear();
    m_entries.clear();
    m_created = m_backedUp = m_identical = m_changes = 0;
    m_payloadPresent = QFileInfo(m_payloadDir).isDir();
    readThemeConf();
    emit changed();

    if (!m_payloadPresent) {
        collectBackups();
        startDeployments();
        return;
    }
    startPlan();
}

void Status::startPlan()
{
    m_scanStdout.clear();
    m_scanStderr.clear();
    m_scan = new QProcess(this);
    m_scan->setProgram(executablePath());
    m_scan->setArguments({QStringLiteral("--plan")});
    m_scan->setProcessChannelMode(QProcess::SeparateChannels);
    m_scan->setProcessEnvironment(childEnv());

    // Drain both channels as they arrive: reading only at finished would let
    // a chatty tool block on a full pipe while we wait for it to exit.
    connect(m_scan, &QProcess::readyReadStandardOutput, this, [this]() {
        if (m_scan)
            m_scanStdout += m_scan->readAllStandardOutput();
    });
    connect(m_scan, &QProcess::readyReadStandardError, this, [this]() {
        if (m_scan)
            m_scanStderr += m_scan->readAllStandardError();
    });

    connect(m_scan, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) {
                if (!m_scan)
                    return;
                const QString out =
                    QString::fromUtf8(m_scanStdout + m_scan->readAllStandardOutput());
                const QString err =
                    QString::fromUtf8(m_scanStderr + m_scan->readAllStandardError());
                m_scan->deleteLater();
                m_scan = nullptr;
                m_scanStdout.clear();
                m_scanStderr.clear();

                const bool crashed = status != QProcess::NormalExit;
                // A nonzero exit that still printed a full plan is the tool
                // reporting drift its own way; the lines are the verdict. What
                // must never pass as "in sync" is a crash or stdout with no
                // parseable payload files at all.
                const QVector<PlanLine> lines =
                    crashed ? QVector<PlanLine>()
                            : parsePlan(out, &m_created, &m_backedUp, &m_identical);

                if (crashed || lines.isEmpty()) {
                    const QString firstLine = err.trimmed().section(QLatin1Char('\n'), 0, 0);
                    QString message;
                    if (crashed) {
                        message = firstLine.isEmpty()
                                      ? tr("The replay command did not finish cleanly.")
                                      : firstLine;
                    } else if (exitCode != 0) {
                        message = tr("The replay command exited %1 without a usable plan.")
                                      .arg(exitCode);
                        if (!firstLine.isEmpty())
                            message += QLatin1Char(' ') + firstLine;
                    } else {
                        message = tr("The replay command printed no payload files.");
                    }
                    failScan(message);
                    if (!err.trimmed().isEmpty() && err.trimmed() != message)
                        appendLog(err.trimmed());
                } else {
                    m_entries.clear();
                    for (const PlanLine &line : lines) {
                        m_entries.append(QVariantMap{
                            {QStringLiteral("rel"), line.path},
                            {QStringLiteral("action"), line.action},
                            {QStringLiteral("kind"),
                             line.path.section(QLatin1Char('/'), 0, 0)},
                        });
                    }
                    // Changes first: after a rebase the handful that differ are
                    // what the user is here for.
                    std::stable_sort(m_entries.begin(), m_entries.end(),
                                     [](const QVariant &a, const QVariant &b) {
                                         const auto left = a.toMap();
                                         const auto right = b.toMap();
                                         const bool aSame =
                                             left.value(QStringLiteral("action")).toString()
                                             == QLatin1String("identical");
                                         const bool bSame =
                                             right.value(QStringLiteral("action")).toString()
                                             == QLatin1String("identical");
                                         if (aSame != bSame)
                                             return !aSame;
                                         return left.value(QStringLiteral("rel")).toString()
                                             < right.value(QStringLiteral("rel")).toString();
                                     });
                    m_changes = m_created + m_backedUp;
                }
                emit changed();
                startDeployments();
            });

    m_scan->start();
    if (!m_scan->waitForStarted(2000)) {
        m_scan->deleteLater();
        m_scan = nullptr;
        m_scanStdout.clear();
        m_scanStderr.clear();
        failScan(tr("Could not run %1.").arg(executablePath()));
        startDeployments();
    }
}

void Status::startDeployments()
{
    // Reading the deployment costs a few hundred milliseconds; the window is
    // already showing what the plan said, so this only fills in the header.
    // The process is tracked in m_deployments so the destructor can stop it
    // like the others, and its output is drained as it arrives.
    m_deploymentOutput.clear();
    auto *proc = new QProcess(this);
    m_deployments = proc;
    proc->setProgram(QStringLiteral("rpm-ostree"));
    proc->setArguments({QStringLiteral("status"), QStringLiteral("--json")});
    proc->setProcessChannelMode(QProcess::MergedChannels);

    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        if (m_deployments == proc)
            m_deploymentOutput += proc->readAllStandardOutput();
    });

    connect(proc, &QProcess::finished, this,
            [this, proc](int exitCode, QProcess::ExitStatus status) {
                if (m_deployments != proc)
                    return;
                m_deploymentOutput += proc->readAllStandardOutput();
                const QByteArray out = m_deploymentOutput;
                m_deploymentOutput.clear();
                proc->deleteLater();
                m_deployments = nullptr;

                if (status != QProcess::NormalExit || exitCode != 0 || out.isEmpty()) {
                    // Unknown deployment, shown as unknown -- not the previous
                    // scan's image and staged state presented as current.
                    clearDeploymentContext();
                    finishRefresh();
                    return;
                }

                // Reset before filling: a rescan must not keep a staged
                // deployment (or image) that this read no longer reports.
                clearDeploymentContext();
                const QVector<Deployment> deployments = parseDeployments(out);
                for (const Deployment &deployment : deployments) {
                    if (deployment.booted) {
                        m_imageVersion = deployment.version;
                        m_imageDigest = deployment.checksum.left(12);
                        m_imageBootedAt = deployment.timestamp;
                    }
                    if (deployment.staged) {
                        m_staged = true;
                        m_stagedVersion = deployment.version;
                    }
                }

                // Judge against the image seen when this process started, so
                // rescans keep the notice; only a persisting scan (the GUI, or
                // a replay) records it as seen. Read-only scans (--check,
                // --autostart) report it without consuming it.
                m_previousImage = m_seenImageOnOpen;
                m_imageChanged = !m_seenImageOnOpen.isEmpty() && !m_imageVersion.isEmpty()
                    && m_seenImageOnOpen != m_imageVersion;
                if (!m_readOnlyScan && !m_imageVersion.isEmpty()
                    && m_seenImage != m_imageVersion) {
                    m_seenImage = m_imageVersion;
                    writeState({QStringLiteral("seenImage")});
                }
                finishRefresh();
            });

    proc->start();
    if (!proc->waitForStarted(1500)) {
        proc->deleteLater();
        if (m_deployments == proc)
            m_deployments = nullptr;
        m_deploymentOutput.clear();
        clearDeploymentContext();
        finishRefresh();
    }
}

void Status::finishRefresh()
{
    m_scanning = false;
    collectBackups();

    // The plugins this replay would switch off: enabled here, named in this
    // machine's shell.json, and absent from the payload's copy of it -- because
    // the replay writes shell.json whole, and "enabled" IS a reference in it.
    QFile userShell(m_home + QStringLiteral("/.config/omarchy/shell.json"));
    QFile payloadShell(m_payloadDir + QStringLiteral("/.config/omarchy/shell.json"));
    if (userShell.open(QIODevice::ReadOnly) && payloadShell.open(QIODevice::ReadOnly)) {
        QStringList local;
        const QDir plugins(m_home + QStringLiteral("/.config/omarchy/plugins"));
        const QStringList entries = plugins.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        local = entries;
        m_riskyPlugins = computePluginRisk(userShell.readAll(), payloadShell.readAll(), local);
    } else {
        m_riskyPlugins.clear();
    }

    m_updatedAt = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    emit changed();
}

void Status::appendLog(const QString &text)
{
    if (text.isEmpty())
        return;
    m_log += text;
    if (!m_log.endsWith(QLatin1Char('\n')))
        m_log += QLatin1Char('\n');
    emit logChanged();
}

void Status::replay(bool noTheme, bool noReload)
{
    if (running() || m_scanning)
        return;

    m_noTheme = noTheme;
    m_noReload = noReload;
    writeState({QStringLiteral("noTheme"), QStringLiteral("noReload")});

    m_log.clear();
    m_logIsError = false;
    m_lastExit = 0;
    emit logChanged();

    m_replay = new QProcess(this);
    m_replay->setProgram(executablePath());
    QStringList arguments;
    if (noTheme)
        arguments << QStringLiteral("--no-theme");
    if (noReload)
        arguments << QStringLiteral("--no-reload");
    m_replay->setArguments(arguments);
    m_replay->setProcessChannelMode(QProcess::MergedChannels);
    m_replay->setProcessEnvironment(childEnv());

    appendLog(QStringLiteral("$ ") + commandText(noTheme, noReload));

    connect(m_replay, &QProcess::readyReadStandardOutput, this, [this]() {
        if (m_replay)
            appendLog(QString::fromUtf8(m_replay->readAllStandardOutput()));
    });
    connect(m_replay, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) {
                if (!m_replay)
                    return;
                appendLog(QString::fromUtf8(m_replay->readAllStandardOutput()));
                m_lastExit = status == QProcess::NormalExit ? exitCode : -1;
                m_logIsError = m_lastExit != 0;
                m_updatedAt = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
                if (m_lastExit == 0) {
                    m_lastReplayAt = QDateTime::currentDateTime().toString(Qt::ISODate);
                    m_lastReplayImage = m_imageVersion;
                    // A completed replay is acknowledgement of this image,
                    // even from a read-only (--replay CLI) scan.
                    if (!m_imageVersion.isEmpty())
                        m_seenImage = m_imageVersion;
                    // Remembered here, not after refresh(): a rebase that changes
                    // only the version still deserves a fresh "last replayed".
                    writeState({QStringLiteral("lastReplayAt"), QStringLiteral("lastReplayImage"),
                                QStringLiteral("seenImage")});
                }
                m_replay->deleteLater();
                m_replay = nullptr;
                emit logChanged();
                emit changed();
                emit finished(m_lastExit == 0);
                refresh();
            });

    m_replay->start();
    if (!m_replay->waitForStarted(2000)) {
        m_replay->deleteLater();
        m_replay = nullptr;
        appendLog(tr("Could not run %1.").arg(executablePath()));
        m_logIsError = true;
        m_lastExit = -1;
        m_updatedAt = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
        emit logChanged();
        emit changed();
        emit finished(false);
    } else {
        emit changed();
    }
}

QString Status::headline() const
{
    if (m_scanning)
        return tr("Reading the payload…");
    if (m_scanFailed)
        return tr("Could not check the payload");
    if (!m_payloadPresent)
        return tr("No Hurunagus payload here");
    if (needsReplay() && m_imageChanged)
        return tr("New image — configs need a replay");
    if (needsReplay())
        return tr("Configs drifted from the image");
    if (m_staged)
        return tr("A new image is staged");
    if (m_imageChanged)
        return tr("New image — configs already match");
    return tr("In sync with the image");
}

QString Status::detail() const
{
    if (m_scanning)
        return tr("Running the image's own --plan against $HOME…");
    if (m_scanFailed)
        return m_scanError.isEmpty() ? tr("The payload scan produced no verdict.")
                                     : m_scanError;
    if (!m_payloadPresent)
        return tr("Expected the payload at %1. This image is not a hurunagus build, "
                  "or the tree is missing.")
            .arg(m_payloadDir);

    const int changes = m_created + m_backedUp;
    QString prefix;
    if (m_imageChanged && !m_previousImage.isEmpty())
        prefix = tr("You booted %1 (was %2). ").arg(m_imageVersion, m_previousImage);

    if (changes > 0) {
        QString text = prefix
            + tr("%1 of %2 payload files differ in $HOME — %3 missing, %4 would be backed up "
                 "and replaced.")
                  .arg(changes)
                  .arg(totalCount())
                  .arg(m_created)
                  .arg(m_backedUp);
        if (m_staged) {
            text += QLatin1Char(' ')
                + tr("%1 is staged too: reboot and replay again once it is the running image.")
                      .arg(m_stagedVersion.isEmpty() ? tr("A newer image")
                                                     : m_stagedVersion);
        }
        return text;
    }
    if (m_staged) {
        return tr("Reboot into %1 when you are ready. The replay only makes sense once the "
                  "new payload is the running one.")
            .arg(m_stagedVersion.isEmpty() ? tr("the staged deployment") : m_stagedVersion);
    }
    return prefix
        + tr("All %1 payload files in $HOME are byte-identical to the image. Nothing to run.")
              .arg(totalCount());
}

