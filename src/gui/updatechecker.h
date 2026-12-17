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
class QProgressDialog;

namespace Fooyin {
class SettingsManager;

/*!
 * Checks the GitHub release feed for a newer Windows build, downloads it, verifies its checksum and
 * hands the installer to Windows. Linux and macOS are left alone for now: their packaging is handled
 * by the distribution and by the AppImage updater respectively.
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
     */
    void check(bool interactive);

private:
    void requestLatestRelease(bool interactive);
    void handleLatestRelease(QNetworkReply* reply, bool interactive);
    void requestChecksums();
    void startDownload();
    void handleDownloadProgress(qint64 received, qint64 total);
    void finishDownload(QNetworkReply* reply);
    void verifyChecksum();
    void launchInstaller();

    [[nodiscard]] bool isNewer(const QString& tag) const;
    [[nodiscard]] static QString currentVersion();

    SettingsManager* m_settings;
    QNetworkAccessManager* m_network;

    bool m_interactive;
    bool m_checksumsPending;
    bool m_cancelled;

    QString m_tag;
    QString m_notes;
    QString m_assetName;
    QString m_assetUrl;
    QString m_checksumsUrl;
    QString m_checksum;
    QString m_installerPath;

    QProgressDialog* m_progress;
};

/*! Removes the release body's markdown enough to be readable inside a plain message box. */
QString summariseReleaseNotes(const QString& body);
} // namespace Fooyin
