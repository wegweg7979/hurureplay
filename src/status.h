#pragma once

#include <QByteArray>
#include <QObject>
#include <QPair>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

// Whether this machine's $HOME still matches the config payload baked into the
// running hurunagus image.
//
// The ground truth is the image's own tool: `omarchy-hurunagus-configs --plan`
// prints one line per payload file (`identical` / `create` / `backup`) and writes
// nothing, so any create/backup line means a replay would change something. That
// makes the answer correct no matter who ran the command last -- the app, a
// terminal, or nobody -- which a "last run" timestamp cannot do.
//
// The booted deployment is tracked alongside it only for context: after a rebase
// the image version changes, and that is worth saying out loud even when the
// payload happens to be identical.
class Status : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool payloadPresent READ payloadPresent NOTIFY changed)
    Q_PROPERTY(bool scanning READ scanning NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool inSync READ inSync NOTIFY changed)
    Q_PROPERTY(bool needsReplay READ needsReplay NOTIFY changed)
    Q_PROPERTY(bool scanFailed READ scanFailed NOTIFY changed)
    Q_PROPERTY(QString scanError READ scanError NOTIFY changed)

    Q_PROPERTY(int createCount READ createCount NOTIFY changed)
    Q_PROPERTY(int backupCount READ backupCount NOTIFY changed)
    Q_PROPERTY(int identicalCount READ identicalCount NOTIFY changed)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY changed)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)

    Q_PROPERTY(QVariantList riskyPlugins READ riskyPlugins NOTIFY changed)
    Q_PROPERTY(QVariantList backups READ backups NOTIFY changed)

    Q_PROPERTY(QString imageVersion READ imageVersion NOTIFY changed)
    Q_PROPERTY(QString imageDigest READ imageDigest NOTIFY changed)
    Q_PROPERTY(QString imageBootedAt READ imageBootedAt NOTIFY changed)
    Q_PROPERTY(bool imageChanged READ imageChanged NOTIFY changed)
    Q_PROPERTY(bool staged READ staged NOTIFY changed)
    Q_PROPERTY(QString stagedVersion READ stagedVersion NOTIFY changed)

    Q_PROPERTY(QString themeName READ themeName NOTIFY changed)
    Q_PROPERTY(QString background READ background NOTIFY changed)
    Q_PROPERTY(QString payloadDir READ payloadDir CONSTANT)

    Q_PROPERTY(bool lastNoTheme READ lastNoTheme NOTIFY changed)
    Q_PROPERTY(bool lastNoReload READ lastNoReload NOTIFY changed)
    Q_PROPERTY(QString lastReplayAt READ lastReplayAt NOTIFY changed)

    Q_PROPERTY(QString headline READ headline NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(QString updatedAt READ updatedAt NOTIFY changed)

    Q_PROPERTY(QString logText READ logText NOTIFY logChanged)
    Q_PROPERTY(bool logIsError READ logIsError NOTIFY logChanged)
    Q_PROPERTY(int lastExit READ lastExit NOTIFY logChanged)

public:
    struct PlanLine {
        QString action;
        QString path;
    };
    struct Deployment {
        QString version;
        QString checksum;
        QString timestamp;
        QString reference;
        bool booted = false;
        bool staged = false;
    };

    // Both directories are injectable so the tests never touch the real desktop.
    // A read-only scan (--check/--json/--autostart) reports the new-image notice
    // but does not persist it as seen: that is the GUI's or a replay's job, so a
    // polling timer cannot consume the notice before anyone sees the window.
    explicit Status(const QString &payloadDir = {}, const QString &home = {},
                    QObject *parent = nullptr, bool readOnlyScan = false);
    ~Status() override;

    bool payloadPresent() const { return m_payloadPresent; }
    bool scanning() const { return m_scanning; }
    bool running() const { return m_replay != nullptr; }
    bool inSync() const
    {
        return m_payloadPresent && !m_scanning && !m_scanFailed && m_changes == 0;
    }
    bool needsReplay() const
    {
        return m_payloadPresent && !m_scanning && !m_scanFailed && m_changes > 0;
    }
    bool scanFailed() const { return m_scanFailed; }
    QString scanError() const { return m_scanError; }

    int createCount() const { return m_created; }
    int backupCount() const { return m_backedUp; }
    int identicalCount() const { return m_identical; }
    int totalCount() const { return m_entries.size(); }
    QVariantList entries() const { return m_entries; }

    QVariantList riskyPlugins() const { return m_riskyPlugins; }
    QVariantList backups() const { return m_backups; }

    QString imageVersion() const { return m_imageVersion; }
    QString imageDigest() const { return m_imageDigest; }
    QString imageBootedAt() const { return m_imageBootedAt; }
    bool imageChanged() const { return m_imageChanged; }
    bool staged() const { return m_staged; }
    QString stagedVersion() const { return m_stagedVersion; }

    QString themeName() const { return m_themeName; }
    QString background() const { return m_background; }
    QString payloadDir() const { return m_payloadDir; }

    bool lastNoTheme() const { return m_noTheme; }
    bool lastNoReload() const { return m_noReload; }
    QString lastReplayAt() const { return m_lastReplayAt; }

    QString headline() const;
    QString detail() const;
    QString updatedAt() const { return m_updatedAt; }

    QString logText() const { return m_log; }
    bool logIsError() const { return m_logIsError; }
    int lastExit() const { return m_lastExit; }

    // Classify a --plan run. Counts are written through the optional pointers.
    static QVector<PlanLine> parsePlan(const QString &text, int *created, int *backedUp,
                                       int *identical);
    static QVector<Deployment> parseDeployments(const QByteArray &json);
    // THEME= / BACKGROUND= from theme.conf; the paths are the second member.
    static QPair<QString, QString> parseThemeConf(const QString &text);
    // Every plugin id a shell.json turns on: any "id" in the bar layout or the
    // top-level plugins[] array, minus anything in disabledPlugins[].
    static QStringList shellIds(const QByteArray &json);
    // Friendly ids that the payload's shell.json does not name but this machine
    // has on disk and currently runs -- a replay would switch them off.
    static QVariantList computePluginRisk(const QByteArray &userShell,
                                          const QByteArray &payloadShell,
                                          const QStringList &localPlugins);
    static QString commandText(bool noTheme, bool noReload);
    // Backup stamps on disk for this payload, newest first, top five.
    static QVariantList scanBackups(const QString &payloadDir, const QString &home);
    // QML's way in: the flags on the switches, as the command line they become.
    Q_INVOKABLE QString commandTextOf(bool noTheme, bool noReload) const
    {
        return commandText(noTheme, noReload);
    }

public slots:
    void refresh();
    void replay(bool noTheme, bool noReload);
    void rememberFlags(bool noTheme, bool noReload);

signals:
    void changed();
    void logChanged();
    void finished(bool ok);

private:
    void startPlan();
    void startDeployments();
    void finishRefresh();
    void failScan(const QString &message);
    void clearDeploymentContext();
    void appendLog(const QString &text);
    void readState();
    // Merge-on-write: only the named fields are overlaid on the state file as
    // it is on disk right now, so another process's newer fields survive.
    void writeState(const QStringList &fields);
    void readThemeConf();
    void collectBackups();
    QString statePath() const;
    QString executablePath() const;
    // The replay command must see the same $HOME and payload this app measures.
    QProcessEnvironment childEnv() const;

    QString m_payloadDir;
    QString m_home;
    QString m_themeConf;
    bool m_readOnlyScan = false;

    bool m_payloadPresent = false;
    bool m_scanning = false;
    bool m_scanFailed = false;
    QString m_scanError;
    QProcess *m_scan = nullptr;
    QProcess *m_replay = nullptr;
    QProcess *m_deployments = nullptr;
    QByteArray m_scanStdout;
    QByteArray m_scanStderr;
    QByteArray m_deploymentOutput;

    int m_created = 0;
    int m_backedUp = 0;
    int m_identical = 0;
    int m_changes = 0;
    QVariantList m_entries;
    QVariantList m_riskyPlugins;
    QVariantList m_backups;

    QString m_imageVersion;
    QString m_imageDigest;
    QString m_imageBootedAt;
    QString m_previousImage;
    bool m_imageChanged = false;
    bool m_staged = false;
    QString m_stagedVersion;

    QString m_themeName;
    QString m_background;

    bool m_noTheme = false;
    bool m_noReload = false;
    QString m_seenImage;
    // seenImage as read at construction: imageChanged is judged against this
    // snapshot, so rescans within one process do not lose the notice midway.
    QString m_seenImageOnOpen;
    QString m_lastReplayAt;
    QString m_lastReplayImage;

    QString m_updatedAt;
    QString m_log;
    bool m_logIsError = false;
    int m_lastExit = 0;
};
