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
    for (int i = 1; i < argc; ++i) {
        const QString argument = QString::fromLocal8Bit(argv[i]);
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
        else if (argument == QLatin1String("--welcome-dir") && i + 1 < argc)
            options.welcomeDir = QString::fromLocal8Bit(argv[++i]);
        else if (argument == QLatin1String("--tab") && i + 1 < argc)
            options.tab = QString::fromLocal8Bit(argv[++i]).toInt();
        else if (argument == QLatin1String("--shot") && i + 1 < argc)
            options.shotPath = QString::fromLocal8Bit(argv[++i]);
        else if (argument == QLatin1String("--payload-dir") && i + 1 < argc)
            options.payloadDir = QString::fromLocal8Bit(argv[++i]);
        else if (argument == QLatin1String("--home") && i + 1 < argc)
            options.home = QString::fromLocal8Bit(argv[++i]);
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
           "  --autostart       the window, but only when a replay is actually needed\n"
           "  --check           one-line verdict; exit 0 in sync, 1 replay needed,\n"
           "                    2 no payload on this image\n"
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

int verdictExitCode(const Status &status)
{
    if (!status.payloadPresent())
        return 2;
    return status.needsReplay() ? 1 : 0;
}

// One scan, then the verdict. Shared by --check, --json and the autostart path.
void scanOnce(Status &status, int timeoutMs = 15000)
{
    QEventLoop loop;
    QObject::connect(&status, &Status::changed, &loop, [&status, &loop]() {
        if (!status.scanning())
            loop.quit();
    });
    // Never hang a script on a wedged rpm-ostree.
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    status.refresh();
    loop.exec();
}

int runCheck(int argc, char *argv[], const Options &options, bool json)
{
    QCoreApplication app(argc, argv);
    Status status(options.payloadDir, options.home);
    scanOnce(status);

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
    } else {
        out << status.headline() << '\n';
        out << status.detail() << '\n';
    }
    out.flush();
    return verdictExitCode(status);
}

// The scriptable replay: no window, the command's own output on stdout.
int runReplayCli(int argc, char *argv[], const Options &options)
{
    QCoreApplication app(argc, argv);
    Status status(options.payloadDir, options.home);
    scanOnce(status, 20000);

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
    // 0 means "in sync", 2 means "no payload on this image".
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
        Status status(options.payloadDir, options.home);
        scanOnce(status, 8000);

        // Two reasons to show up at login, and nothing else: $HOME has drifted
        // from the image, or this box has never been offered the image's flatpak
        // list. The second is remembered with a marker so it is an offer once,
        // not a window every morning.
        Welcome welcome(options.welcomeDir);
        welcome.refresh();
        const QString marker = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                               + QStringLiteral("/flatpak-offer-seen");
        const bool offerFlatpaks = welcome.candidateCount() > 0 && !QFile::exists(marker);
        const bool needsReplay = status.needsReplay();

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
        if (!needsReplay && offerFlatpaks)
            arguments << QStringLiteral("--tab") << QStringLiteral("1");
        arguments << QStringLiteral("--mark-offer-on-exit");
        QProcess::startDetached(QCoreApplication::applicationFilePath(), arguments);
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
        window->setVisible(true);
        // Long enough for the plan (one bash run) and the deployment read.
        QTimer::singleShot(2500, &app, [window, shot = options.shotPath]() {
            const bool saved = window->grabWindow().save(shot);
            QTextStream(stderr) << (saved ? "saved " : "could not save ") << shot << '\n';
            QGuiApplication::quit();
        });
    }

    const int exitCode = app.exec();
    if (options.markOffer) {
        const QDir state(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
        state.mkpath(QStringLiteral("."));
        QFile marker(state.filePath(QStringLiteral("flatpak-offer-seen")));
        if (marker.open(QIODevice::WriteOnly))
            marker.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8());
    }
    return exitCode;
}
