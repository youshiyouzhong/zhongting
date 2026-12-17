/*
 * Fooyin
 * Copyright © 2026, zhongting
 *
 * Fooyin is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Fooyin is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Fooyin.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#pragma once

#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

namespace Fooyin {
class SettingsManager;

/*!
 * Checks the GitHub release feed for a newer Windows build and downloads it in the background.
 *
 * Nothing is installed automatically: the UI shows progress, and once the installer has been
 * verified the user decides when to run it through installNow().
 */
class UpdateChecker : public QObject
{
    Q_OBJECT

public:
    explicit UpdateChecker(SettingsManager* settings, QObject* parent = nullptr);

    /*! True when this platform has an installer the checker knows how to run. */
    static bool isSupported();

    /*!
     * Asks GitHub for the latest release. A silent check only reports a newer version when one exists,
     * an interactive check also reports that the current build is up to date and surfaces errors.
     * A newer version is downloaded straight away, with progress reported through downloadProgress().
     */
    void check(bool interactive);

    /*! Runs the downloaded installer silently and restarts the player. */
    void installNow();

    /*! True when a downloaded, checksum-verified installer is waiting to be run. */
    [[nodiscard]] bool hasReadyUpdate() const;
    [[nodiscard]] QString readyVersion() const;

Q_SIGNALS:
    void downloadStarted(const QString& version);
    void downloadProgress(int percent);
    void downloadReady(const QString& version);
    void downloadFailed(const QString& reason);

private:
    void requestLatestRelease(bool interactive);
    void handleLatestRelease(QNetworkReply* reply, bool interactive);
    void requestChecksums();
    void startDownload();
    void finishDownload(QNetworkReply* reply);
    void verifyChecksum();
    void launchInstaller();

    [[nodiscard]] bool isNewer(const QString& tag) const;
    [[nodiscard]] static QString currentVersion();

    SettingsManager* m_settings;
    QNetworkAccessManager* m_network;

    bool m_interactive;
    bool m_cancelled;

    QString m_tag;
    QString m_assetName;
    QString m_assetUrl;
    QString m_checksumsUrl;
    QString m_checksum;
    QString m_installerPath;
};

/*! Removes the release body's markdown enough to be readable inside a plain message box. */
QString summariseReleaseNotes(const QString& body);
} // namespace Fooyin
