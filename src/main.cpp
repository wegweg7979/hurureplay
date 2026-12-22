// hurureplay — tells you when the config payload baked into the running
// hurunagus image no longer matches $HOME, and runs the replay for you.
//
// The window follows the Omarchy theme like the other huru apps do; all state
// and every process lives in Status, in C++.
//
// Modes:
//   hurureplay                    the window
//   hurureplay --autostart        the window, but only if a replay is needed
//   hurureplay --check            one line, exit 1 when a replay is needed
//   hurureplay --json             the same, as JSON, for scripts and boards
//   hurureplay --replay [--no-theme] [--no-reload]
//                                 run the replay with no window at all

#include <QCoreApplication>
#include <QDateTime>
#include <QEventLoop>
#include <QProcess>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>
#include <QDir>
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>

#include "status.h"
#include "welcome.h"
#include "theme.h"

namespace {

struct Options {
    QString payloadDir;
    QString home;
    QString shotPath;
    int tab = 0;
    QString welcomeDir;
    QString error;
    bool markOffer = false;
    bool check = false;
    bool json = false;
    bool replay = false;
    bool noTheme = false;
    bool noReload = false;
    bool autoStart = false;
    bool help = false;
    bool version = false;
};

Options parseOptions(int argc, char *argv[])
{
    Options options;
    // Strict on purpose: this binary is driven by timers and autostart
    // entries, where a silently ignored typo (--chek) launching a window --
    // or aborting headless for want of a display -- is the worst outcome.
    for (int i = 1; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
        auto takeValue = [&options, &i, argc, argv, &argument]() -> QString {
            if (i + 1 >= argc) {
                options.error = QStringLiteral("%1 needs a value.").arg(argument);
                return QString();
            }
            return QString::fromLocal8Bit(argv[++i]);
        };

        if (argument == QLatin1String("--check"))
            options.check = true;
        else if (argument == QLatin1String("--json"))
            options.json = true;
        else if (argument == QLatin1String("--replay"))
            options.replay = true;
        else if (argument == QLatin1String("--no-theme"))
            options.noTheme = true;
        else if (argument == QLatin1String("--no-reload"))
            options.noReload = true;
        else if (argument == QLatin1String("--autostart"))
            options.autoStart = true;
        else if (argument == QLatin1String("--help") || argument == QLatin1String("-h"))
            options.help = true;
        else if (argument == QLatin1String("--version"))
            options.version = true;
        else if (argument == QLatin1String("--mark-offer-on-exit"))
            options.markOffer = true;
        else if (argument == QLatin1String("--welcome-dir"))
            options.welcomeDir = takeValue();
        else if (argument == QLatin1String("--tab")) {
            const QString value = takeValue();
            if (!options.error.isEmpty())
                continue;
            bool ok = false;
            options.tab = value.toInt(&ok);
            if (!ok || options.tab < 0 || options.tab > 2)
                options.error = QStringLiteral("--tab needs 0, 1 or 2 (got '%1').").arg(value);
        } else if (argument == QLatin1String("--shot"))
            options.shotPath = takeValue();
        else if (argument == QLatin1String("--payload-dir"))
            options.payloadDir = takeValue();
        else if (argument == QLatin1String("--home"))
            options.home = takeValue();
        else {
            options.error = argument.startsWith(QLatin1Char('-'))
                                ? QStringLiteral("unknown option '%1'.").arg(argument)
                                : QStringLiteral("unexpected argument '%1'.").arg(argument);
        }
    }

    if (options.error.isEmpty()) {
        const int modes = (options.check ? 1 : 0) + (options.json ? 1 : 0)
            + (options.replay ? 1 : 0) + (options.autoStart ? 1 : 0)
            + (options.help ? 1 : 0) + (options.version ? 1 : 0);
        if (modes > 1)
            options.error =
                QString("choose only one mode (--check, --json, --replay, "
                        "--autostart, --help, --version).");
        else if ((options.noTheme || options.noReload) && !options.replay)
            options.error = QString("--no-theme/--no-reload belong to --replay; "
                                    "the window has switches for them.");
        else if (options.markOffer && modes != 0)
            options.error = QString("--mark-offer-on-exit is set internally by "
                                    "--autostart for the window it opens.");
    }

    // A GUI application needs a platform plugin, and with no display
    // QGuiApplication aborts before main() can print anything -- which is why
    // every shell mode below builds a QCoreApplication instead.
    return options;
}

void printHelp()
{
    QTextStream out(stdout);
    out << "Usage: hurureplay [options]\n\n"
           "Shows whether omarchy-hurunagus-configs needs to run against the payload of "
           "the\nrunning image, and can run it.\n\n"
           "  (no options)      the window\n"
           "  --autostart       the window, but only when a replay is needed or the\n"
           "                    image's flatpak list has never been offered\n"
           "  --check           one-line verdict; exit 0 in sync, 1 replay needed,\n"
           "                    2 no payload on this image, 3 scan failed\n"
           "  --json            the same verdict as JSON\n"
           "  --replay          run omarchy-hurunagus-configs now, no window\n"
           "  --no-theme        with --replay: do not re-apply theme or wallpaper\n"
           "  --no-reload       with --replay: do not ask the shell/Hyprland to reload\n"
           "  --payload-dir DIR payload instead of /usr/share/hurunagus/config (testing)\n"
           "  --home DIR        $HOME instead of the real one (testing)\n"
           "  --shot FILE       render the window offscreen to FILE and exit (dev aid)\n"
           "  --tab N           open on section N: 0 replay, 1 flatpaks, 2 what's new\n"
           "  --welcome-dir DIR flatpaks.list + changelog.md instead of /usr/share/hurunagus\n"
           "  --mark-offer-on-exit  remember that the flatpak offer was seen (autostart)\n"
           "  --help, --version\n";
    out.flush();
}

// 0 in sync, 1 replay needed, 2 no payload, 3 could not scan. A scan that
// timed out or failed is never reported as in sync -- that false green is
// exactly what a drift checker must not emit.
int verdictExitCode(const Status &status, bool scanComplete)
{
    if (!scanComplete || status.scanFailed())
        return 3;
    if (!status.payloadPresent())
        return 2;
    return status.needsReplay() ? 1 : 0;
}

// One scan, then the verdict. Returns false on timeout (status may still be
// scanning; callers must not act on its counts). Shared by --check, --json,
// --replay and the autostart path.
bool scanOnce(Status &status, int timeoutMs = 15000)
{
    QEventLoop loop;
    QObject::connect(&status, &Status::changed, &loop, [&status, &loop]() {
        if (!status.scanning())
            loop.quit();
    });
    // Never hang a script on a wedged rpm-ostree.
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    status.refresh();
    // A scan that settled synchronously (tool would not start) has already
    // quit the loop before exec() -- honour the result directly.
    if (!status.scanning())
        return true;
    loop.exec();
    return !status.scanning();
}

QString flatpakMarkerPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/flatpak-offer-seen");
}

bool waitForWelcome(Welcome &welcome, int timeoutMs = 17000)
{
    bool done = false;
    QEventLoop loop;
    QObject::connect(&welcome, &Welcome::refreshed, &loop, [&done, &loop]() {
        done = true;
        loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    welcome.refreshCandidates();
    if (done)
        return true;
    loop.exec();
    return done;
}

int runCheck(int argc, char *argv[], const Options &options, bool json)
{
    QCoreApplication app(argc, argv);
    // Read-only: a polling --check/--json must not consume the new-image notice.
    Status status(options.payloadDir, options.home, nullptr, true);
    const bool complete = scanOnce(status);

    QTextStream out(stdout);
    if (json) {
        QJsonObject object;
        object.insert(QStringLiteral("payloadPresent"), status.payloadPresent());
        object.insert(QStringLiteral("needsReplay"), status.needsReplay());
        object.insert(QStringLiteral("inSync"), status.inSync());
        object.insert(QStringLiteral("create"), status.createCount());
        object.insert(QStringLiteral("backup"), status.backupCount());
        object.insert(QStringLiteral("identical"), status.identicalCount());
        object.insert(QStringLiteral("image"), status.imageVersion());
        object.insert(QStringLiteral("digest"), status.imageDigest());
        object.insert(QStringLiteral("bootedAt"), status.imageBootedAt());
        object.insert(QStringLiteral("imageChanged"), status.imageChanged());
        object.insert(QStringLiteral("staged"), status.staged());
        object.insert(QStringLiteral("stagedVersion"), status.stagedVersion());
        object.insert(QStringLiteral("scanning"), status.scanning());
        object.insert(QStringLiteral("scanFailed"), status.scanFailed());
        object.insert(QStringLiteral("scanError"), status.scanError());
        object.insert(QStringLiteral("complete"), complete);
        object.insert(QStringLiteral("headline"), status.headline());
        object.insert(QStringLiteral("detail"), status.detail());
        object.insert(QStringLiteral("command"),
                      Status::commandText(status.lastNoTheme(), status.lastNoReload()));

        QJsonArray changes;
        const QVariantList entries = status.entries();
        for (const QVariant &entry : entries) {
            const QVariantMap row = entry.toMap();
            if (row.value(QStringLiteral("action")).toString() == QLatin1String("identical"))
                continue;
            QJsonObject change;
            change.insert(QStringLiteral("path"), row.value(QStringLiteral("rel")).toString());
            change.insert(QStringLiteral("action"), row.value(QStringLiteral("action")).toString());
            changes.append(change);
        }
        object.insert(QStringLiteral("changes"), changes);

        QJsonArray risky;
        for (const QVariant &entry : status.riskyPlugins())
            risky.append(entry.toMap().value(QStringLiteral("id")).toString());
        object.insert(QStringLiteral("wouldDisable"), risky);

        out << QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented));
    } else if (!complete) {
        out << "Could not check the payload\n";
        out << "The scan did not finish in time; no verdict.\n";
    } else {
        out << status.headline() << '\n';
        out << status.detail() << '\n';
    }
    out.flush();
    return verdictExitCode(status, complete);
}

// The scriptable replay: no window, the command's own output on stdout.
int runReplayCli(int argc, char *argv[], const Options &options)
{
    QCoreApplication app(argc, argv);
    Status status(options.payloadDir, options.home, nullptr, true);
    if (!scanOnce(status, 20000)) {
        // Still scanning: replay() would refuse and emit nothing, leaving
        // this loop to wait out the full timeout below. Fail now instead.
        QTextStream(stderr) << "hurureplay: payload scan did not finish; not replaying.\n";
        return 3;
    }
    if (status.scanFailed())
        QTextStream(stderr) << "hurureplay: " << status.scanError() << '\n';

    int code = 1;
    QEventLoop loop;
    QObject::connect(&status, &Status::finished, &loop, [&loop, &code](bool ok) {
        code = ok ? 0 : 1;
        loop.quit();
    });
    QTimer::singleShot(300000, &loop, &QEventLoop::quit);
    status.replay(options.noTheme, options.noReload);
    loop.exec();

    QTextStream(stdout) << status.logText();
    QTextStream(stdout).flush();
    return code;
}

}  // namespace

int main(int argc, char *argv[])
{
    const Options options = parseOptions(argc, argv);

    if (!options.error.isEmpty()) {
        QTextStream(stderr) << "hurureplay: " << options.error << "\nTry 'hurureplay --help'.\n";
        return 2;
    }
    if (options.help) {
        QCoreApplication app(argc, argv);
        printHelp();
        return 0;
    }
    if (options.version) {
        QCoreApplication app(argc, argv);
        QTextStream(stdout) << "hurureplay " << HURUREPLAY_VERSION << "\n";
        return 0;
    }
    // --check and --json are the scriptable pair: exit 1 means "run the replay",
    // 0 means "in sync", 2 means "no payload on this image", 3 "scan failed".
    if (options.check || options.json)
        return runCheck(argc, argv, options, options.json);
    if (options.replay)
        return runReplayCli(argc, argv, options);

    // Autostart never builds a GUI application on the happy path. The check runs
    // exactly as `--check` does -- no display, no xdg-desktop-portal app-id
    // registration, ~0.3 s instead of ~10 s -- and only when a replay is actually
    // due does it re-exec itself as the window. --shot keeps the GUI path for the
    // renders in docs/.
    if (options.autoStart && options.shotPath.isEmpty()) {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QStringLiteral("hurureplay"));
        // Read-only: this preliminary scan must not mark the image as seen --
        // the window it spawns is what announces the new image.
        Status status(options.payloadDir, options.home, nullptr, true);
        if (!scanOnce(status, 8000)) {
            QTextStream(stderr) << "hurureplay: payload scan timed out at login.\n";
            return 3;
        }
        if (status.scanFailed()) {
            QTextStream(stderr) << "hurureplay: " << status.scanError() << '\n';
            return 3;
        }

        // Two reasons to show up at login, and nothing else: $HOME has drifted
        // from the image, or this box has never been offered the image's flatpak
        // list. The second is remembered with a marker so it is an offer once,
        // not a window every morning. Only the candidate list is needed here,
        // so this waits for the list read alone -- no db diff at login; and
        // when drift already decides the window, the list check is skipped.
        const bool needsReplay = status.needsReplay();
        bool offerFlatpaks = false;
        if (!needsReplay) {
            Welcome welcome(options.welcomeDir);
            const bool listChecked = waitForWelcome(welcome);
            offerFlatpaks = listChecked && welcome.installedKnown()
                && welcome.candidateCount() > 0 && !QFile::exists(flatpakMarkerPath());
        }

        if (!needsReplay && !offerFlatpaks)
            return 0;

        QStringList arguments;
        if (!options.payloadDir.isEmpty())
            arguments << QStringLiteral("--payload-dir") << options.payloadDir;
        if (!options.welcomeDir.isEmpty())
            arguments << QStringLiteral("--welcome-dir") << options.welcomeDir;
        if (!options.home.isEmpty())
            arguments << QStringLiteral("--home") << options.home;
        // A drifted $HOME is the thing that must be seen, so it keeps tab 0; the
        // flatpak offer opens on its own tab only when nothing else is due.
        // The seen-marker is written only for that flatpak-first window: a
        // drift window that merely happened to open must not burn the offer
        // the user never saw -- it will be offered once the replay is done.
        if (!needsReplay && offerFlatpaks) {
            arguments << QStringLiteral("--tab") << QStringLiteral("1");
            arguments << QStringLiteral("--mark-offer-on-exit");
        }
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), arguments)) {
            QTextStream(stderr) << "hurureplay: could not start the window.\n";
            return 1;
        }
        return 0;
    }

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("hurureplay"));
    QGuiApplication::setApplicationVersion(QStringLiteral(HURUREPLAY_VERSION));
    // Matches the .desktop file and the icon the launcher looks up.
    app.setDesktopFileName(QStringLiteral("hurureplay"));

    Theme theme;
    Status status(options.payloadDir, options.home);
    // The other two sections: the flatpak pick and what changed.
    Welcome welcome(options.welcomeDir);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("backend"), &status);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("welcome"), &welcome);
    engine.rootContext()->setContextProperty(QStringLiteral("initialTab"), options.tab);
    engine.loadFromModule("hurureplay", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!options.shotPath.isEmpty()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        if (!window)
            return 1;
        window->setVisible(true);
        // Long enough for the plan (one bash run) and the deployment read.
        QTimer::singleShot(2500, &app, [window, shot = options.shotPath]() {
            const bool saved = window->grabWindow().save(shot);
            QTextStream(stderr) << (saved ? "saved " : "could not save ") << shot << '\n';
            QGuiApplication::quit();
        });
    }

    const int exitCode = app.exec();
    if (options.markOffer && exitCode == 0) {
        const QString path = flatpakMarkerPath();
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile marker(path);
        if (marker.open(QIODevice::WriteOnly)) {
            marker.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8());
        } else {
            QTextStream(stderr) << "hurureplay: could not write " << path << '\n';
        }
    }
    return exitCode;
}
