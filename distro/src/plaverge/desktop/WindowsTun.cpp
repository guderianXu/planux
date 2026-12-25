#include "../Controller.h"
#include <qt_windows.h>
#include <shellapi.h>

namespace {
bool adapterUp(const QString &name) {
    for (const auto &nic : QNetworkInterface::allInterfaces())
        if (nic.humanReadableName().compare(name, Qt::CaseInsensitive) == 0 &&
            nic.flags().testFlag(QNetworkInterface::IsUp))
            return true;
    return false;
}
}

bool Controller::tunConflict() const {
    return adapterUp("Meta") || adapterUp("Mihomo") || adapterUp("PlaVerge");
}

void Controller::initializeWindowsTun() {
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        tunAvailable = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)
                       && elevation.TokenIsElevated;
        CloseHandle(token);
    }
    tun = tunAvailable && QSettings().value("tun", false).toBool();
    if (tun && tunConflict()) {
        tun = false;
        status = "已有虚拟网卡运行，本次未开启 TUN";
    }
}

void Controller::restartForTun() {
    if (working() || running() || recovering() || tunAvailable || closing || systemProxy())
        return;
    if (tunConflict())
        return finish("请先关闭其他程序的虚拟网卡模式，再申请管理员权限");
    const auto path = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    const auto directory = QDir::toNativeSeparators(QCoreApplication::applicationDirPath()).toStdWString();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"runas";
    info.lpFile = path.c_str();
    info.lpDirectory = directory.c_str();
    info.lpParameters = L"--tun-settings";
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info))
        return finish(GetLastError() == ERROR_CANCELLED ? "已取消管理员授权" : "无法以管理员身份重新启动");
    quitApplication();
}

// A successful configuration PUT alone does not mean Windows created the adapter.
void Controller::verifyTun(quint64 epoch, int retries) {
    if (epoch != generation || !tun || !running() || stopping || closing)
        return;
    if (adapterUp("PlaVerge"))
        return;
    if (retries > 0) {
        QTimer::singleShot(500, this, [this, epoch, retries] { verifyTun(epoch, retries - 1); });
        return;
    }
    tunFailed = true;
    tun = false;
    QSettings().setValue("tun", false);
    stopping = true;
    core.kill();
}
