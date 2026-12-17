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

#include "updatechecker.h"

#include "internalguisettings.h"

#include <utils/settings/settingsmanager.h>

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QVersionNumber>

using namespace Qt::StringLiterals;

namespace {
constexpr auto ReleaseApi = "https://api.github.com/repos/youshiyouzhong/zhongting/releases/latest";
constexpr int RequestTimeoutMs = 20000;
constexpr int MaxNotesLength = 1600;

QString sha256Of(const QString& path)
{
    QFile file{path};
    if(!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    QCryptographicHash hash{QCryptographicHash::Sha256};
    if(!hash.addData(&file)) {
        return {};
    }

    return QString::fromLatin1(hash.result().toHex());
}
} // namespace

namespace Fooyin {
QString summariseReleaseNotes(const QString& body)
{
    QString notes = body;
    notes.replace(u'\r', u'\n');

    // Keep the release body readable in a plain label: drop images, collapse headings and shorten links.
    notes.remove(QRegularExpression(u"!\\[[^\\]]*\\]\\([^)]*\\)"_s));
    notes.replace(QRegularExpression(u"[#*`>]"_s), QString{});
    notes.replace(QRegularExpression(u"\\[([^\\]]+)\\]\\([^)]*\\)"_s), u"\\1"_s);
    notes.replace(QRegularExpression(u"\\n{3,}"_s), u"\n\n"_s);

    if(notes.size() > MaxNotesLength) {
        notes.truncate(MaxNotesLength);
        notes += u"…"_s;
    }

    return notes.trimmed();
}

UpdateChecker::UpdateChecker(SettingsManager* settings, QObject* parent)
    : QObject{parent}
    , m_settings{settings}
    , m_network{new QNetworkAccessManager{this}}
    , m_interactive{false}
    , m_cancelled{false}
{
}

bool UpdateChecker::isSupported()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

QString UpdateChecker::currentVersion()
{
    const QString version = QCoreApplication::applicationVersion();
    return version.isEmpty() ? u"0.0.0"_s : version;
}

bool UpdateChecker::isNewer(const QString& tag) const
{
    QString version = tag;
    if(version.startsWith(u'v', Qt::CaseInsensitive)) {
        version.remove(0, 1);
    }

    const QVersionNumber latest{QVersionNumber::fromString(version)};
    const QVersionNumber current{QVersionNumber::fromString(currentVersion())};

    if(latest.isNull() || current.isNull()) {
        return !version.isEmpty() && version != currentVersion();
    }

    return latest > current;
}

bool UpdateChecker::hasReadyUpdate() const
{
    return !m_installerPath.isEmpty() && QFileInfo::exists(m_installerPath);
}

QString UpdateChecker::readyVersion() const
{
    return m_tag;
}

void UpdateChecker::check(bool interactive)
{
    if(!isSupported()) {
        if(interactive) {
            QMessageBox::information(nullptr, tr("检查更新"),
                                     tr("自动更新目前只支持 Windows 安装版。"));
        }
        return;
    }

    if(!interactive && m_settings && !m_settings->value<Settings::Gui::Internal::CheckForUpdates>()) {
        return;
    }

    m_interactive = interactive;
    m_cancelled   = false;

    requestLatestRelease(interactive);
}

void UpdateChecker::requestLatestRelease(bool interactive)
{
    QNetworkRequest request{QUrl{QString::fromLatin1(ReleaseApi)}};
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    request.setHeader(QNetworkRequest::UserAgentHeader, u"zhongting-update-checker"_s);
    request.setTransferTimeout(RequestTimeoutMs);

    auto* reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, interactive]() {
        handleLatestRelease(reply, interactive);
    });
}

void UpdateChecker::handleLatestRelease(QNetworkReply* reply, bool interactive)
{
    reply->deleteLater();

    if(reply->error() != QNetworkReply::NoError) {
        if(interactive) {
            QMessageBox::warning(nullptr, tr("检查更新"),
                                 tr("无法连接 GitHub 获取版本信息：%1").arg(reply->errorString()));
        }
        Q_EMIT downloadFailed(tr("无法连接 GitHub：%1").arg(reply->errorString()));
        return;
    }

    const auto document = QJsonDocument::fromJson(reply->readAll());
    if(!document.isObject()) {
        Q_EMIT downloadFailed(tr("版本信息格式不正确。"));
        if(interactive) {
            QMessageBox::warning(nullptr, tr("检查更新"), tr("版本信息格式不正确。"));
        }
        return;
    }

    const QJsonObject release = document.object();
    const QString tag         = release.value(u"tag_name"_s).toString();

    if(tag.isEmpty() || !isNewer(tag)) {
        if(interactive) {
            QMessageBox::information(nullptr, tr("检查更新"),
                                     tr("当前已是最新版本（%1）。").arg(currentVersion()));
        }
        return;
    }

    const QString arch        = QSysInfo::currentCpuArchitecture();
    const QString wantedSuffix = arch == u"arm64"_s ? u"windows-arm64.exe"_s : u"windows-x64.exe"_s;

    QString assetName;
    QString assetUrl;
    QString checksumsUrl;

    const QJsonArray assets = release.value(u"assets"_s).toArray();
    for(const auto& entry : assets) {
        const QJsonObject asset = entry.toObject();
        const QString name      = asset.value(u"name"_s).toString();
        const QString url       = asset.value(u"browser_download_url"_s).toString();

        if(name.endsWith(wantedSuffix)) {
            assetName = name;
            assetUrl  = url;
        }
        else if(name == u"checksums.txt"_s) {
            checksumsUrl = url;
        }
    }

    if(assetName.isEmpty() || assetUrl.isEmpty()) {
        if(interactive) {
            QMessageBox::warning(nullptr, tr("检查更新"),
                                 tr("发现新版本 %1，但没有找到适用于当前系统的安装包。").arg(tag));
        }
        Q_EMIT downloadFailed(tr("新版本 %1 没有适用于当前系统的安装包。").arg(tag));
        return;
    }

    m_tag         = tag;
    m_assetName   = assetName;
    m_assetUrl    = assetUrl;
    m_checksumsUrl = checksumsUrl;
    m_checksum.clear();
    m_installerPath.clear();

    Q_EMIT downloadStarted(m_tag);

    if(m_checksumsUrl.isEmpty()) {
        startDownload();
    }
    else {
        requestChecksums();
    }
}

void UpdateChecker::requestChecksums()
{
    QNetworkRequest request{QUrl{m_checksumsUrl}};
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, u"zhongting-update-checker"_s);
    request.setTransferTimeout(RequestTimeoutMs);

    auto* reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();

        if(reply->error() == QNetworkReply::NoError) {
            const QStringList lines = QString::fromUtf8(reply->readAll()).split(u'\n', Qt::SkipEmptyParts);
            for(const QString& line : lines) {
                const QStringList parts = line.split(QRegularExpression(u"\\s+"_s), Qt::SkipEmptyParts);
                if(parts.size() >= 2 && parts.at(1).trimmed() == m_assetName) {
                    m_checksum = parts.at(0).trimmed().toLower();
                    break;
                }
            }
        }

        // A missing or malformed checksum list must not block the update; the installer is still
        // fetched over HTTPS from GitHub, only the extra integrity check is skipped.
        startDownload();
    });
}

void UpdateChecker::startDownload()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QDir{}.mkpath(dir);
    m_installerPath = QDir{dir}.filePath(m_assetName);

    QFile::remove(m_installerPath);

    QNetworkRequest request{QUrl{m_assetUrl}};
    request.setHeader(QNetworkRequest::UserAgentHeader, u"zhongting-update-checker"_s);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(RequestTimeoutMs);

    auto* reply = m_network->get(request);

    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        const int percent = total > 0 ? static_cast<int>(received * 100 / total) : -1;
        Q_EMIT downloadProgress(percent);
    });

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        finishDownload(reply);
        reply->deleteLater();
    });
}

void UpdateChecker::finishDownload(QNetworkReply* reply)
{
    if(!reply) {
        return;
    }

    if(reply->error() != QNetworkReply::NoError) {
        QFile::remove(m_installerPath);
        Q_EMIT downloadFailed(tr("下载安装包失败：%1").arg(reply->errorString()));
        return;
    }

    QFile file{m_installerPath};
    if(!file.open(QIODevice::WriteOnly)) {
        Q_EMIT downloadFailed(tr("无法保存安装包到 %1。").arg(m_installerPath));
        return;
    }

    file.write(reply->readAll());
    file.close();

    verifyChecksum();
}

void UpdateChecker::verifyChecksum()
{
    if(!m_checksum.isEmpty()) {
        const QString actual = sha256Of(m_installerPath);
        if(actual.isEmpty() || actual != m_checksum) {
            QFile::remove(m_installerPath);
            Q_EMIT downloadFailed(tr("安装包校验失败，请重试或从官网手动下载。"));
            return;
        }
    }

    Q_EMIT downloadReady(m_tag);
}

void UpdateChecker::installNow()
{
    if(!hasReadyUpdate()) {
        return;
    }

    launchInstaller();
}

void UpdateChecker::launchInstaller()
{
#ifdef Q_OS_WIN
    const QString installer = QDir::toNativeSeparators(m_installerPath);
    const QString exePath   = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());

    // The installer runs silently and then the player is started again. Quotes are escaped for
    // PowerShell so paths containing spaces keep working.
    auto quoted = [](QString path) {
        path.replace(u'\'', u"''"_s);
        return path;
    };

    const QString script = QString(u"Start-Process -FilePath '%1' -ArgumentList '/S' -Wait; "
                                   "Start-Process -FilePath '%2'"_s)
                               .arg(quoted(installer), quoted(exePath));

    const bool started = QProcess::startDetached(u"powershell.exe"_s,
                                                 {u"-NoProfile"_s, u"-WindowStyle"_s, u"Hidden"_s,
                                                  u"-Command"_s, script});

    if(!started) {
        QMessageBox::warning(nullptr, tr("检查更新"),
                             tr("无法启动安装程序，请手动运行：%1").arg(installer));
        return;
    }

    QTimer::singleShot(500, qApp, &QCoreApplication::quit);
#else
    QMessageBox::information(nullptr, tr("检查更新"), tr("当前平台不支持自动安装。"));
#endif
}
} // namespace Fooyin
