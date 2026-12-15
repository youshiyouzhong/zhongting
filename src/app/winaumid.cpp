#include "winaumid.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QString>

#include <windows.h>

#include <propsys.h>
#include <shlobj_core.h>
#include <wrl/client.h>
#include <propvarutil.h>

#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "shell32.lib")

// Not through shlobj.h: that header drags in the OLE interfaces this translation unit has no other
// use for, and they collide with the Qt headers on the MSVC toolchain.
extern "C" __declspec(dllimport) HRESULT __stdcall SetCurrentProcessExplicitAppUserModelID(const wchar_t* appId);

namespace
{
constexpr const wchar_t* ApplicationUserModelId = L"zhongting.music.player";
constexpr const wchar_t* ApplicationDisplayName = L"终听";

const QString DisplayName = QStringLiteral("终听");

// System.AppUserModel.ID, spelled out here so propkey.h (and its initguid.h dependency) stays out.
const PROPERTYKEY AppUserModelIdKey{
    {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}},
     5
};

/*!
 * RAII around a short-lived single-threaded COM apartment. The shortcut is built before Qt takes
 * over the thread, so the apartment opened here is released again on the way out.
 */
class ScopedComApartment
{
public:
    ScopedComApartment()
        : m_initialised{SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))}
    {
    }

    ~ScopedComApartment()
    {
        if(m_initialised) {
            CoUninitialize();
        }
    }

    ScopedComApartment(const ScopedComApartment&)            = delete;
    ScopedComApartment& operator=(const ScopedComApartment&) = delete;

    [[nodiscard]] bool initialised() const
    {
        return m_initialised;
    }

private:
    bool m_initialised;
};

/*!
 * Writes the registry entry that names the AppUserModelID, so anything resolving the ID by name
 * (toasts, the taskbar flyout) finds "终听" instead of falling back to the ID itself.
 */
void registerDisplayName(const QString& executablePath)
{
    const QString keyPath = QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes\\AppUserModelId\\")
                            + QString::fromWCharArray(ApplicationUserModelId);

    QSettings settings{keyPath, QSettings::NativeFormat};
    settings.setValue(QStringLiteral("DisplayName"), DisplayName);
    settings.setValue(QStringLiteral("IconUri"), QString{executablePath + QStringLiteral(",0")});
    settings.sync();
}

/*!
 * The shell resolves a media session's caption through its Start menu entries, so an unpackaged
 * build is only captioned once a shortcut carrying the same AppUserModelID exists. The shortcut
 * points at the running executable so it survives rebuilds and moves.
 */
bool ensureStartMenuShortcut(const QString& executablePath)
{
    const QString programsDir = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    if(programsDir.isEmpty() || !QDir{}.mkpath(programsDir)) {
        return false;
    }

    const QString shortcutPath = programsDir + QStringLiteral("/") + DisplayName + QStringLiteral(".lnk");

    ScopedComApartment apartment;
    if(!apartment.initialised()) {
        return false;
    }

    const auto exePath  = executablePath.toStdWString();
    const auto lnkPath  = QDir::toNativeSeparators(shortcutPath).toStdWString();
    const auto workDir  = QFileInfo{executablePath}.absolutePath().toStdWString();

    Microsoft::WRL::ComPtr<IShellLinkW> link;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link));
    if(FAILED(hr)) {
        return false;
    }

    link->SetPath(exePath.c_str());
    link->SetWorkingDirectory(workDir.c_str());
    link->SetIconLocation(exePath.c_str(), 0);
    link->SetDescription(ApplicationDisplayName);

    Microsoft::WRL::ComPtr<IPropertyStore> store;
    hr = link.As(&store);
    if(FAILED(hr)) {
        return false;
    }

    PROPVARIANT appId{};
    if(FAILED(InitPropVariantFromString(ApplicationUserModelId, &appId))) {
        return false;
    }

    hr = store->SetValue(AppUserModelIdKey, appId);
    PropVariantClear(&appId);
    if(FAILED(hr) || FAILED(store->Commit())) {
        return false;
    }

    Microsoft::WRL::ComPtr<IPersistFile> file;
    hr = link.As(&file);
    if(FAILED(hr)) {
        return false;
    }

    if(FAILED(file->Save(lnkPath.c_str(), TRUE))) {
        return false;
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    return true;
}
} // namespace

void registerWindowsApplicationIdentity(const QString& executablePath)
{
    SetCurrentProcessExplicitAppUserModelID(ApplicationUserModelId);

    if(executablePath.isEmpty()) {
        return;
    }

    registerDisplayName(executablePath);

    const QString programsDir = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    if(programsDir.isEmpty()) {
        return;
    }

    const QString shortcutPath = programsDir + QStringLiteral("/") + DisplayName + QStringLiteral(".lnk");

    // Cheap check first: an existing shortcut already registered by us is left untouched, so a
    // second launch does not rewrite the Start menu.
    if(QFile::exists(shortcutPath)) {
        return;
    }

    ensureStartMenuShortcut(executablePath);
}


