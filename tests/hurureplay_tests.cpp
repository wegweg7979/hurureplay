// Headless tests for the parsers the window's answer depends on: a wrong count
// here would either nag about a replay that changes nothing or stay quiet when
// $HOME really has drifted.

#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "status.h"
#include "welcome.h"

class HurureplayTests : public QObject
{
    Q_OBJECT

private slots:
    void planCountsAndKeepsOrder();
    void planIgnoresForeignLines();
    void deploymentsFindBootedAndStaged();
    void deploymentsTolerateNoise();
    void themeConfIgnoresComments();
    void shellIdsSkipDisabledPlugins();
    void pluginRiskFindsLocalOnlyPlugins();
    void commandTextCarriesOnlyChosenFlags();

    // Welcome: the flatpak list and the package delta are the only two pieces of
    // the new sections that can be wrong in a way a person cannot see.
    void flatpakListParsesIdsAndComments();
    void flatpakListSkipsBlankAndCommentLines();
    void flatpakListKeepsIdsWithDots();
    void dbDiffSectionsAndUpgrades();
    void dbDiffToleratesNoise();
    void backupScanListsPayloadSiblingsOnly();
};

void HurureplayTests::planCountsAndKeepsOrder()
{
    const QString text =
        "identical\t.config/foot/foot.ini\n"
        "backup\t.config/omarchy/shell.json\n"
        "create\t.config/omarchy/plugins/huru.calendar/manifest.json\n"
        "identical\t.local/bin/omarchy-hurunagus-rebase\n";

    int created = -1;
    int backedUp = -1;
    int identical = -1;
    const QVector<Status::PlanLine> lines = Status::parsePlan(text, &created, &backedUp, &identical);

    QCOMPARE(lines.size(), 4);
    QCOMPARE(created, 1);
    QCOMPARE(backedUp, 1);
    QCOMPARE(identical, 2);
    QCOMPARE(lines.at(1).path, QStringLiteral(".config/omarchy/shell.json"));
    QCOMPARE(lines.at(1).action, QStringLiteral("backup"));
}

void HurureplayTests::planIgnoresForeignLines()
{
    // The summary the command prints goes to stderr, but --plan can also carry a
    // warning line on stdout; neither may be counted as a payload file.
    const QString text =
        "omarchy-hurunagus-configs: refusing suspicious payload path: a..b\n"
        "identical\t.config/foot/foot.ini\n"
        "\n";

    int created = 9;
    int backedUp = 9;
    int identical = 9;
    Status::parsePlan(text, &created, &backedUp, &identical);

    QCOMPARE(created, 0);
    QCOMPARE(backedUp, 0);
    QCOMPARE(identical, 1);
}

void HurureplayTests::deploymentsFindBootedAndStaged()
{
    const QByteArray json = R"({
      "deployments": [
        {
          "version": "latest.20261205-b00b00b",
          "checksum": "aaaa1111bbbb2222cccc",
          "booted": false,
          "staged": true,
          "container-image-reference": "ostree-image-signed:docker://ghcr.io/wegweg7979/hurunagus-hyprland:latest"
        },
        {
          "version": "latest.20261203-c5df2e4",
          "checksum": "ce83b9a77de2f670586d9dbe9e02edaf2ec77f62",
          "timestamp": 1796266111,
          "booted": true,
          "staged": false
        }
      ]
    })";

    const QVector<Status::Deployment> deployments = Status::parseDeployments(json);
    QCOMPARE(deployments.size(), 2);

    QString booted;
    QString staged;
    for (const Status::Deployment &deployment : deployments) {
        if (deployment.booted) {
            booted = deployment.version;
            QVERIFY(!deployment.timestamp.isEmpty());
        }
        if (deployment.staged)
            staged = deployment.version;
    }
    QCOMPARE(booted, QStringLiteral("latest.20261203-c5df2e4"));
    QCOMPARE(staged, QStringLiteral("latest.20261205-b00b00b"));
}

void HurureplayTests::deploymentsTolerateNoise()
{
    QVERIFY(Status::parseDeployments("not json").isEmpty());
    QVERIFY(Status::parseDeployments("{}").isEmpty());
    QVERIFY(Status::parseDeployments(R"({"deployments": []})").isEmpty());
}

void HurureplayTests::themeConfIgnoresComments()
{
    const QPair<QString, QString> theme = Status::parseThemeConf(
        "# Read by omarchy-hurunagus-configs.\n"
        "# BACKGROUND is commented out below\n"
        "THEME=\"tokyo-night\"\n"
        "BACKGROUND=\"tokyo-night/henge.png\"\n");

    QCOMPARE(theme.first, QStringLiteral("tokyo-night"));
    QCOMPARE(theme.second, QStringLiteral("tokyo-night/henge.png"));
}

void HurureplayTests::shellIdsSkipDisabledPlugins()
{
    const QByteArray json = R"({
      "bar": { "layout": {
        "left": [ { "id": "omarchy.menu" }, { "id": "huru.workspaces" } ],
        "right": [ { "id": "thord.powerprofile" } ]
      } },
      "plugins": [ { "id": "huru.fleet" }, { "id": "dan.weatherboard" } ],
      "disabledPlugins": [ "omarchy.agents" ]
    })";

    const QStringList ids = Status::shellIds(json);
    QVERIFY(ids.contains(QStringLiteral("huru.workspaces")));
    QVERIFY(ids.contains(QStringLiteral("huru.fleet")));
    QVERIFY(ids.contains(QStringLiteral("dan.weatherboard")));
    QVERIFY(!ids.contains(QStringLiteral("omarchy.agents")));
}

void HurureplayTests::pluginRiskFindsLocalOnlyPlugins()
{
    const QByteArray userShell = R"({
      "bar": { "layout": {
        "right": [ { "id": "huru.omacontrol" }, { "id": "thord.powerprofile" } ]
      } },
      "plugins": [ { "id": "huru.fleet" }, { "id": "akshar.radio-atlas" } ]
    })";
    const QByteArray payloadShell = R"({
      "bar": { "layout": {
        "right": [ { "id": "huru.omacontrol" }, { "id": "thord.powerprofile" } ]
      } },
      "plugins": [ { "id": "huru.fleet" } ]
    })";
    const QStringList local{QStringLiteral("huru.omacontrol"), QStringLiteral("huru.fleet"),
                            QStringLiteral("akshar.radio-atlas")};

    const QVariantList risky = Status::computePluginRisk(userShell, payloadShell, local);
    QCOMPARE(risky.size(), 1);
    QCOMPARE(risky.first().toMap().value(QStringLiteral("id")).toString(),
             QStringLiteral("akshar.radio-atlas"));

    // An id the machine does not have on disk is not a plugin this replay could
    // switch off -- it is just a stale reference, and flagging it would be noise.
    const QVariantList none = Status::computePluginRisk(userShell, payloadShell, {});
    QVERIFY(none.isEmpty());
}

void HurureplayTests::commandTextCarriesOnlyChosenFlags()
{
    QCOMPARE(Status::commandText(false, false), QStringLiteral("omarchy-hurunagus-configs"));
    QCOMPARE(Status::commandText(true, false),
             QStringLiteral("omarchy-hurunagus-configs --no-theme"));
    QCOMPARE(Status::commandText(true, true),
             QStringLiteral("omarchy-hurunagus-configs --no-theme --no-reload"));
}

void HurureplayTests::backupScanListsPayloadSiblingsOnly()
{
    QTemporaryDir payload;
    QTemporaryDir home;
    QVERIFY(payload.isValid() && home.isValid());

    QDir(payload.path()).mkpath(QStringLiteral("a/b"));
    QFile payloadFile(payload.path() + QStringLiteral("/a/b/file.txt"));
    QVERIFY(payloadFile.open(QIODevice::WriteOnly));
    payloadFile.write("same\n");
    payloadFile.close();

    QDir(home.path()).mkpath(QStringLiteral("a/b"));
    for (const QString &name : {QStringLiteral("file.txt.pre-hurunagus-1700000000"),
                                QStringLiteral("file.txt.pre-hurunagus-1799999999"),
                                QStringLiteral("notabackup.pre-hurunagus-abc")}) {
        QFile file(home.path() + QStringLiteral("/a/b/") + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
    }
    // Outside the payload's directories: not this replay's business, and the
    // reason the scan lists directories instead of walking $HOME.
    QDir(home.path()).mkpath(QStringLiteral("unrelated/deep/down"));
    QFile stray(home.path() + QStringLiteral("/unrelated/deep/down/x.pre-hurunagus-1234"));
    QVERIFY(stray.open(QIODevice::WriteOnly));
    stray.close();

    const QVariantList backups = Status::scanBackups(payload.path(), home.path());
    QCOMPARE(backups.size(), 2);
    QCOMPARE(backups.first().toMap().value(QStringLiteral("stamp")).toString(),
             QStringLiteral("1799999999"));
    QCOMPARE(backups.first().toMap().value(QStringLiteral("count")).toInt(), 1);
}


void HurureplayTests::flatpakListParsesIdsAndComments()
{
    const auto rows = Welcome::parseFlatpakList(
        QStringLiteral("org.gnome.Loupe  # Image viewer\ncom.obsproject.Studio\n"));
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("id")).toString(),
             QStringLiteral("org.gnome.Loupe"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("summary")).toString(),
             QStringLiteral("Image viewer"));
    QCOMPARE(rows.at(1).toMap().value(QStringLiteral("summary")).toString(), QString());
    // Nothing is installed until flatpak says so, whatever the list claims.
    QVERIFY(!rows.at(0).toMap().value(QStringLiteral("installed")).toBool());
}

void HurureplayTests::flatpakListSkipsBlankAndCommentLines()
{
    const auto rows = Welcome::parseFlatpakList(
        QStringLiteral("\n   \n# a whole-line comment\n   # indented comment\n\norg.gnome.Papers\n"));
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("id")).toString(),
             QStringLiteral("org.gnome.Papers"));
}

void HurureplayTests::flatpakListKeepsIdsWithDots()
{
    // section('.',-1) is the display name: it must not eat the id itself.
    const auto rows = Welcome::parseFlatpakList(QStringLiteral("io.github.kolunmi.Bazaar\n"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("id")).toString(),
             QStringLiteral("io.github.kolunmi.Bazaar"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("Bazaar"));
}

void HurureplayTests::dbDiffSectionsAndUpgrades()
{
    const auto rows = Welcome::parseDbDiff(QStringLiteral(
        "Removed:\n  firefox-1:141.0-1.fc45.x86_64\n  firefox-langpacks-141.0-1.fc45.noarch\n"
        "Added:\n  hyprland-guiutils-0.6.0-1.fc45.x86_64\n"
        "Upgraded:\n  kernel-cachyos 7.3.7-1 -> 7.3.8-1\n"));
    QCOMPARE(rows.size(), 4);
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("section")).toString(), QStringLiteral("removed"));
    QCOMPARE(rows.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("firefox"));
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("section")).toString(), QStringLiteral("added"));
    QCOMPARE(rows.at(2).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("hyprland-guiutils"));
    QCOMPARE(rows.at(3).toMap().value(QStringLiteral("section")).toString(), QStringLiteral("upgraded"));
    QCOMPARE(rows.at(3).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("kernel-cachyos"));
    QCOMPARE(rows.at(3).toMap().value(QStringLiteral("detail")).toString(),
             QStringLiteral("7.3.7-1 -> 7.3.8-1"));
}

void HurureplayTests::dbDiffToleratesNoise()
{
    // Empty output (single deployment) and stray text far from any header.
    QCOMPARE(Welcome::parseDbDiff(QString()).size(), 0);
    QCOMPARE(Welcome::parseDbDiff(QStringLiteral("some warning line\n")).size(), 0);
}

QTEST_MAIN(HurureplayTests)
#include "hurureplay_tests.moc"
