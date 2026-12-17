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

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QAbstractButton>
#include <QApplication>
#include <QCoreApplication>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressDialog>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QVersionNumber>

#include <algorithm>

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
    , m_checksumsPending{false}
    , m_cancelled{false}
    , m_progress{nullptr}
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

    m_interactive    = interactive;
    m_checksumsPending = false;
    m_cancelled      = false;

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
        return;
    }

    const auto document = QJsonDocument::fromJson(reply->readAll());
    if(!document.isObject()) {
        if(interactive) {
            QMessageBox::warning(nullptr, tr("检查更新"), tr("版本信息格式不正确。"));
        }
        return;
    }

    const QJsonObject release = document.object();
    m_tag   = release.value(u"tag_name"_s).toString();
    m_notes = summariseReleaseNotes(release.value(u"body"_s).toString());

    if(m_tag.isEmpty() || !isNewer(m_tag)) {
        if(interactive) {
            QMessageBox::information(nullptr, tr("检查更新"),
                                     tr("当前已是最新版本（%1）。").arg(currentVersion()));
        }
        return;
    }

    const QString arch = QSysInfo::currentCpuArchitecture();
    const QString wantedSuffix = arch == u"arm64"_s ? u"windows-arm64.exe"_s : u"windows-x64.exe"_s;

    m_assetName.clear();
    m_assetUrl.clear();
    m_checksumsUrl.clear();

    const QJsonArray assets = release.value(u"assets"_s).toArray();
    for(const auto& entry : assets) {
        const QJsonObject asset = entry.toObject();
        const QString name      = asset.value(u"name"_s).toString();
        const QString url       = asset.value(u"browser_download_url"_s).toString();

        if(name.endsWith(wantedSuffix)) {
            m_assetName = name;
            m_assetUrl  = url;
        }
        else if(name == u"checksums.txt"_s) {
            m_checksumsUrl = url;
        }
    }

    if(m_assetName.isEmpty() || m_assetUrl.isEmpty()) {
        if(interactive) {
            QMessageBox::warning(nullptr, tr("检查更新"),
                                 tr("发现新版本 %1，但没有找到适用于当前系统的安装包。").arg(m_tag));
        }
        return;
    }

    QMessageBox prompt;
    prompt.setWindowTitle(tr("发现新版本"));
    prompt.setIcon(QMessageBox::Information);
    prompt.setText(tr("发现新版本 %1（当前 %2）。\n\n%3")
                       .arg(m_tag, currentVersion(), m_notes.isEmpty() ? tr("暂无更新说明。") : m_notes));
    prompt.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    prompt.button(QMessageBox::Yes)->setText(tr("下载并安装"));
    prompt.button(QMessageBox::No)->setText(tr("稍后"));

    if(prompt.exec() != QMessageBox::Yes) {
        return;
    }

    if(m_checksumsUrl.isEmpty()) {
        startDownload();
    }
    else {
        requestChecksums();
    }
}

void UpdateChecker::requestChecksums()
{
    m_checksumsPending = true;

    QNetworkRequest request{QUrl{m_checksumsUrl}};
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, u"zhongting-update-checker"_s);
    request.setTransferTimeout(RequestTimeoutMs);

    auto* reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        m_checksumsPending = false;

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

        // A missing or malformed checksum list must not block the update; the installer is still fetched
        // over HTTPS from GitHub, only the extra integrity check is skipped.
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

    m_progress = new QProgressDialog{tr("正在下载 %1…").arg(m_tag), tr("取消"), 0, 0, nullptr};
    m_progress->setWindowTitle(tr("检查更新"));
    m_progress->setWindowModality(Qt::WindowModal);
    m_progress->setMinimumDuration(0);
    m_progress->setAutoClose(false);
    m_progress->setAutoReset(false);

    connect(m_progress, &QProgressDialog::canceled, this, [this, reply]() {
        m_cancelled = true;
        reply->abort();
    });

    connect(reply, &QNetworkReply::downloadProgress, this, &UpdateChecker::handleDownloadProgress);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        finishDownload(reply);
        reply->deleteLater();
    });

    m_progress->show();
}

void UpdateChecker::handleDownloadProgress(qint64 received, qint64 total)
{
    if(!m_progress) {
        return;
    }

    if(total > 0) {
        m_progress->setMaximum(static_cast<int>(total / 1024));
        m_progress->setValue(static_cast<int>(received / 1024));
    }
    else {
        m_progress->setMaximum(0);
    }
}

void UpdateChecker::finishDownload(QNetworkReply* reply)
{
    if(!reply) {
        return;
    }

    if(m_progress) {
        m_progress->close();
        m_progress->deleteLater();
        m_progress = nullptr;
    }

    if(m_cancelled || reply->error() != QNetworkReply::NoError) {
        QFile::remove(m_installerPath);
        if(!m_cancelled) {
            QMessageBox::warning(nullptr, tr("检查更新"),
                                 tr("下载安装包失败：%1").arg(reply->errorString()));
        }
        return;
    }

    QFile file{m_installerPath};
    if(!file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(nullptr, tr("检查更新"), tr("无法保存安装包到 %1。").arg(m_installerPath));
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
            QMessageBox::warning(nullptr, tr("检查更新"),
                                 tr("安装包校验失败，已删除下载的文件。请稍后重试或从官网手动下载。"));
            return;
        }
    }

    launchInstaller();
}

void UpdateChecker::launchInstaller()
{
#ifdef Q_OS_WIN
    const QString installer = QDir::toNativeSeparators(m_installerPath);
    const QString exePath   = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());

    // The installer runs silently and then the player is started again. Quoting single quotes for
    // PowerShell keeps paths with spaces working.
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

    QMessageBox::information(nullptr, tr("检查更新"),
                             tr("安装包已下载，终听将退出并在安装完成后自动重新启动。"));
    QTimer::singleShot(500, qApp, &QCoreApplication::quit);
#else
    QMessageBox::information(nullptr, tr("检查更新"), tr("当前平台不支持自动安装。"));
#endif
}
} // namespace Fooyin
