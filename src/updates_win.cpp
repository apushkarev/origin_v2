#include "updates.h"
#include "window.h"
#include <QPointer>
#include <QProcess>
#include <QVersionNumber>
#include <qt_windows.h>
#include <winsparkle.h>
#include <atomic>
#include <future>

namespace origin {
namespace {
// The installer and ZIP share a payload. A portable copy must never update
// a separately installed copy or register itself as an installed application.
bool runningInstalledCopy() {
    QSettings uninstall(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Uninstall\local.origin.v2_is1)",
                        QSettings::NativeFormat);
    const auto location=uninstall.value("InstallLocation").toString();
    return !location.isEmpty() && QFileInfo(location)==QFileInfo(QCoreApplication::applicationDirPath());
}

// Only access the window on Qt's GUI thread. WinSparkle owns a different UI
// thread, which cleanup() joins on exit. Cancel a queued request if the event
// loop is already stopping, including any not-yet-started installer launch.
QPointer<Window> owner;

bool onGuiThread(std::function<bool(Window &)> fn) {
    if(QThread::currentThread()==qApp->thread())return owner && fn(*owner);
    auto reply=std::make_shared<std::promise<bool>>();
    auto done=reply->get_future();
    auto pending=std::make_shared<std::atomic_bool>(true);
    if(!QMetaObject::invokeMethod(qApp,[pending,reply,fn]{
        if(pending->exchange(false))reply->set_value(owner && fn(*owner));
    },Qt::QueuedConnection))return false;
    if(done.wait_for(std::chrono::seconds(3))!=std::future_status::ready && pending->exchange(false))
        return false;
    return done.get();
}

// The installer is signed, the Windows RSS metadata is not. Compare the
// version INSIDE the verified EXE and never forward arguments from the feed.
bool newerInstaller(const wchar_t *path) {
    if(!path || !QString::fromWCharArray(path).endsWith(".exe",Qt::CaseInsensitive))return false;
    const auto size=GetFileVersionInfoSizeW(path,nullptr);
    if(!size)return false;
    QByteArray data(size,Qt::Uninitialized);
    if(!GetFileVersionInfoW(path,0,size,data.data()))return false;
    void *block=nullptr;
    UINT bytes=0;
    if(!VerQueryValueW(data.constData(),L"\\",&block,&bytes) || bytes<sizeof(VS_FIXEDFILEINFO))return false;
    const auto &v=*static_cast<const VS_FIXEDFILEINFO *>(block);
    const QVersionNumber version(HIWORD(v.dwFileVersionMS),LOWORD(v.dwFileVersionMS),HIWORD(v.dwFileVersionLS));
    return v.dwSignature==VS_FFI_SIGNATURE &&
           version.normalized()>QVersionNumber::fromString(QCoreApplication::applicationVersion()).normalized();
}

int __cdecl runInstaller(const wchar_t *path) {
    if(!newerInstaller(path))return WINSPARKLE_RETURN_ERROR;
    const bool launched=onGuiThread([installer=QString::fromWCharArray(path)](Window &w){
        if(!runningInstalledCopy() || !w.prepareForUpdate())return false;
        const auto dir=QCoreApplication::applicationDirPath();
        if(!QProcess::startDetached(installer,{"/SP-","/SILENT","/NORESTART","/ORIGINUPDATE=1",
                                             "/DIR="+QDir::toNativeSeparators(dir)},dir))return false;
        w.setEnabled(false);
        return true;
    });
    return launched?1:WINSPARKLE_RETURN_ERROR;
}
} // namespace

void startUpdates(Window &window) {
    if(!runningInstalledCopy() || QGuiApplication::platformName()!="windows")return;
    win_sparkle_set_app_details(L"Origin",L"Origin 2",qApp->applicationVersion().toStdWString().c_str());
    win_sparkle_set_appcast_url(ORIGIN_UPDATE_FEED);
    if(!win_sparkle_set_eddsa_public_key(ORIGIN_UPDATE_KEY)) {
        qWarning()<<"Could not load the Origin update key";
        return;
    }
    owner=&window;
    win_sparkle_set_update_check_interval(24*60*60);
    win_sparkle_set_can_shutdown_callback([]() -> int {
        return onGuiThread([](Window &w){return w.prepareForUpdate();});
    });
    win_sparkle_set_user_run_installer_callback(runInstaller);
    win_sparkle_set_shutdown_request_callback([]{QCoreApplication::quit();});
    QObject::connect(qApp,&QCoreApplication::aboutToQuit,[]{
        owner.clear();
        win_sparkle_cleanup();
    });
    win_sparkle_init();
    window.enableUpdates({
        []{win_sparkle_check_update_with_ui();},
        []{return win_sparkle_get_automatic_check_for_updates()!=0;},
        [](bool enable){win_sparkle_set_automatic_check_for_updates(enable);}
    });
}
} // namespace origin
