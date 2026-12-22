#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

// The two things a fresh (or freshly rebased) box is asked, besides the config
// replay Status already covers:
//
//   1. Flatpaks. The image used to install a fixed list at first boot; now it
//      ships the same list as data and this reads it, marks what is already
//      there, and installs only what a person ticks. Installs are --user, so no
//      polkit prompt and nothing lands in the image's /var/lib/flatpak.
//   2. What changed. A baked changelog for the image, plus the real package
//      delta of the booted deployment against the one before it (rpm-ostree db
//      diff), because a hand-written summary that disagrees with the box is
//      worse than none.
//
// Everything here is read-only until install() is called. Paths are injectable
// so the parsers can be tested without an image.
//
// refresh() is asynchronous: the flatpak list and the db diff each run as a
// QProcess (with a timeout) instead of freezing the GUI thread in
// waitForFinished. Until `flatpak list` answers, installedKnown is false and
// no row counts as a candidate -- a missing or hung flatpak must not make the
// whole list look uninstalled. `refreshed()` fires when a refresh completes;
// the autostart headless path waits for it via refreshCandidates(), which
// reads only the list and skips the comparatively slow db diff.
class Welcome : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList flatpaks READ flatpaks NOTIFY changed)
    Q_PROPERTY(int installedCount READ installedCount NOTIFY changed)
    Q_PROPERTY(int candidateCount READ candidateCount NOTIFY changed)
    Q_PROPERTY(bool listPresent READ listPresent NOTIFY changed)
    Q_PROPERTY(bool installedKnown READ installedKnown NOTIFY changed)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString changelog READ changelog NOTIFY changed)
    Q_PROPERTY(QString changelogTitle READ changelogTitle NOTIFY changed)
    Q_PROPERTY(QVariantList changes READ changes NOTIFY changed)
    Q_PROPERTY(QString changeSummary READ changeSummary NOTIFY changed)
    Q_PROPERTY(QString logText READ logText NOTIFY logChanged)
    Q_PROPERTY(bool logIsError READ logIsError NOTIFY logChanged)
    Q_PROPERTY(int lastExit READ lastExit NOTIFY logChanged)

public:
    explicit Welcome(QString payloadRoot = QString(), QObject *parent = nullptr);
    ~Welcome() override;

    QVariantList flatpaks() const { return m_flatpaks; }
    int installedCount() const { return m_installedCount; }
    int candidateCount() const { return m_candidates.size(); }
    bool listPresent() const { return m_listPresent; }
    bool installedKnown() const { return m_installedKnown; }
    bool refreshing() const { return m_refreshing; }
    bool busy() const { return m_busy || m_refreshing; }
    QString changelog() const { return m_changelog; }
    QString changelogTitle() const { return m_changelogTitle; }
    QVariantList changes() const { return m_changes; }
    QString changeSummary() const { return m_changeSummary; }
    QString logText() const { return m_log; }
    bool logIsError() const { return m_logIsError; }
    int lastExit() const { return m_lastExit; }

    // Reads the list, the changelog and the package delta, asynchronously.
    // No-ops while an install or a refresh is already running.
    Q_INVOKABLE void refresh();
    // List only (no delta): the autostart decision needs candidates, not the
    // changelog. Completes with refreshed().
    void refreshCandidates();
    // Installs the given ids in one transaction, logging as it goes.
    Q_INVOKABLE void install(const QStringList &ids);

    // Parsers, public and static so tests can feed them text.
    static QVariantList parseFlatpakList(const QString &text);
    static QVariantList parseDbDiff(const QString &text);

signals:
    void changed();
    void logChanged();
    void finished(bool ok);
    void refreshed();

private:
    void readChangelog();
    void beginListRead(bool afterInstall);
    void applyInstalledList(bool ok);
    void continueAfterList();
    void startDelta();
    void applyDelta(bool ok);
    void appendLog(const QString &text);
    QString payloadPath(const QString &name) const;

    QString m_payloadRoot;
    QVariantList m_flatpaks;
    QVariantList m_pendingFlatpaks;
    QStringList m_candidates;
    int m_installedCount = 0;
    bool m_listPresent = false;
    bool m_installedKnown = false;
    bool m_busy = false;
    QString m_changelog;
    QString m_changelogTitle;
    QVariantList m_changes;
    QString m_changeSummary;
    QString m_log;
    bool m_logIsError = false;
    int m_lastExit = 0;
    QProcess *m_install = nullptr;
    QProcess *m_list = nullptr;
    QProcess *m_delta = nullptr;
    QByteArray m_listOutput;
    QByteArray m_deltaOutput;
    bool m_refreshing = false;
    bool m_refreshWantsDelta = false;
    bool m_afterInstallList = false;
    bool m_pendingInstallOk = false;
    bool m_listSettled = false;
    bool m_deltaSettled = false;
    bool m_listTimedOut = false;
    bool m_deltaTimedOut = false;
    QTimer m_listTimer;
    QTimer m_deltaTimer;
};
