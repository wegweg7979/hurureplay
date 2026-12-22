#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>

namespace {

const QRegularExpression &colorLine()
{
    static const QRegularExpression re(
        QStringLiteral(R"re(^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*"([^"]*)"\s*$)re"));
    return re;
}

QString valueFor(const QHash<QString, QString> &colors, const QString &key,
                 const QString &fallback)
{
    const QString value = colors.value(key);
    return value.isEmpty() ? fallback : value;
}

}  // namespace

Theme::Theme(const QString &currentDirectory, QObject *parent, const QString &hyprctl)
    : QObject(parent),
      m_currentDirectory(currentDirectory),
      m_hyprctl(hyprctl.isEmpty() ? QStringLiteral("hyprctl") : hyprctl)
{
    if (m_currentDirectory.isEmpty())
        m_currentDirectory = qEnvironmentVariable(
            "HURUREPLAY_THEME_DIR",
            QDir::homePath() + QStringLiteral("/.local/state/omarchy/current/theme"));

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(120);
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);
    // The watcher half of live-following: any change under the theme directory
    // (file rewritten, directory re-symlinked) restarts the debounce, and the
    // reload re-arms the watcher on the new paths.
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this,
            [this](const QString &) { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this,
            [this](const QString &) { m_debounce.start(); });

    // Rounding can change at runtime (a theme may set it) and lives behind
    // `hyprctl`, so poll rather than watch a file.
    m_roundingPoll.setInterval(5000);
    connect(&m_roundingPoll, &QTimer::timeout, this, &Theme::refreshRounding);
    m_roundingPoll.start();

    m_pixelFontFamily = pixelFamily(m_fontFamily);

    reload();
    refreshRounding();
}

Theme::~Theme()
{
    if (m_rounding && m_rounding->state() != QProcess::NotRunning) {
        m_rounding->terminate();
        if (!m_rounding->waitForFinished(1000)) {
            m_rounding->kill();
            m_rounding->waitForFinished(1000);
        }
    }
}

QHash<QString, QString> Theme::readColors(const QString &path)
{
    QHash<QString, QString> colors;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return colors;
    QTextStream stream(&file);
    while (!stream.atEnd()) {
        const auto match = colorLine().match(stream.readLine());
        if (match.hasMatch())
            colors.insert(match.captured(1), match.captured(2));
    }
    return colors;
}

QString Theme::pixelFamily(const QString &fallback)
{
    // HuruPixel ships in the image, but this app can also be installed on a
    // machine without it, so ask the font database instead of naming it blindly.
    // A headless run has no GUI application and QFontDatabase would only warn.
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        return fallback;
    const QStringList families = QFontDatabase::families();
    for (const QString &family : families) {
        if (family.compare(QStringLiteral("HuruPixel"), Qt::CaseInsensitive) == 0)
            return family;
    }
    return fallback;
}

void Theme::rearmWatcher()
{
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());

    if (!m_watcher.directories().contains(m_currentDirectory)
        && QFileInfo(m_currentDirectory).isDir())
        m_watcher.addPath(m_currentDirectory);

    const QString colors = m_currentDirectory + QStringLiteral("/colors.toml");
    if (QFileInfo::exists(colors))
        m_watcher.addPath(colors);
}

void Theme::reload()
{
    const QHash<QString, QString> colors =
        readColors(m_currentDirectory + QStringLiteral("/colors.toml"));

    // Fall back to the built-in defaults, not to whatever the previous theme
    // set: a key missing from the new theme must not keep the old colour.
    m_accent = valueFor(colors, QStringLiteral("accent"), QStringLiteral("#7aa2f7"));
    m_background = valueFor(colors, QStringLiteral("background"), QStringLiteral("#1a1b26"));
    m_darkBackground =
        valueFor(colors, QStringLiteral("dark_background"), QStringLiteral("#13141c"));
    m_darkerBackground =
        valueFor(colors, QStringLiteral("darker_background"), QStringLiteral("#0e0e14"));
    m_lighterBackground =
        valueFor(colors, QStringLiteral("lighter_background"), QStringLiteral("#24283b"));
    m_foreground = valueFor(colors, QStringLiteral("foreground"), QStringLiteral("#a9b1d6"));
    m_brightForeground =
        valueFor(colors, QStringLiteral("bright_foreground"), QStringLiteral("#c0caf5"));
    m_muted = valueFor(colors, QStringLiteral("muted"), QStringLiteral("#414868"));
    m_red = valueFor(colors, QStringLiteral("red"), QStringLiteral("#f7768e"));
    m_yellow = valueFor(colors, QStringLiteral("yellow"), QStringLiteral("#e0af68"));
    m_green = valueFor(colors, QStringLiteral("green"), QStringLiteral("#9ece6a"));

    // Omarchy records the theme by name beside the directory it links to.
    const QString themeName =
        QFileInfo(m_currentDirectory).dir().absoluteFilePath(QStringLiteral("theme.name"));
    m_name = QStringLiteral("omarchy");
    QFile nameFile(themeName);
    if (nameFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QString name = QString::fromUtf8(nameFile.readAll()).trimmed();
        if (!name.isEmpty())
            m_name = name;
    }

    // The shell's own font is what the bar is drawn in; a monospace fallback is
    // the honest default when the setting is missing.
    const QString shellToml = qEnvironmentVariable(
        "HURUREPLAY_SHELL_TOML",
        QDir::homePath() + QStringLiteral("/.config/omarchy/shell.toml"));
    m_fontFamily = QStringLiteral("monospace");
    QFile toml(shellToml);
    if (toml.open(QIODevice::ReadOnly | QIODevice::Text)) {
        static const QRegularExpression fontRe(
            QStringLiteral(R"re(^\s*font\s*=\s*"([^"]+)")re"),
            QRegularExpression::MultilineOption);
        const auto match = fontRe.match(QString::fromUtf8(toml.readAll()));
        if (match.hasMatch())
            m_fontFamily = match.captured(1);
    }

    rearmWatcher();
    emit changed();
}

void Theme::refreshRounding()
{
    // Async, unlike the old synchronous version: a hung hyprctl must not stall
    // the GUI thread every poll. One read at a time; the next tick retries.
    if (m_rounding)
        return;
    auto *proc = new QProcess(this);
    m_rounding = proc;
    proc->setProgram(m_hyprctl);
    proc->setArguments({QStringLiteral("-j"), QStringLiteral("getoption"),
                        QStringLiteral("decoration:rounding")});

    connect(proc, &QProcess::finished, this,
            [this, proc](int, QProcess::ExitStatus status) {
                if (m_rounding != proc)
                    return;
                const QString out = QString::fromUtf8(proc->readAllStandardOutput());
                proc->deleteLater();
                m_rounding = nullptr;
                if (status != QProcess::NormalExit)
                    return;
                static const QRegularExpression intRe(
                    QStringLiteral(R"re("int"\s*:\s*(-?\d+))re"));
                const auto match = intRe.match(out);
                if (!match.hasMatch())
                    return;
                const int radius = std::max(0, match.captured(1).toInt());
                if (radius == m_radius)
                    return;
                m_radius = radius;
                emit changed();
            });

    proc->start();
    if (!proc->waitForStarted(1200)) {
        proc->deleteLater();
        if (m_rounding == proc)
            m_rounding = nullptr;
    }
}
