#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSocketNotifier>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>

int main(int argc, char **argv)
{
    constexpr int channel = 3;
    ucred peer{};
    socklen_t size = sizeof(peer);
    if (argc != 2 || prctl(PR_SET_DUMPABLE, 0) || !getuid()
        || getsockopt(channel, SOL_SOCKET, SO_PEERCRED, &peer, &size)
        || peer.uid != getuid() || peer.pid != getppid()) return 1;
    const bool create = !strcmp(argv[1], "init");
    QApplication app(argc, argv);
    app.setApplicationName("Planux Keychain");
    QDialog dialog;
    dialog.setWindowTitle(create ? "创建 Planux 钥匙串" : "解锁 Planux 钥匙串");
    QFormLayout form(&dialog);
    form.setContentsMargins(24, 20, 24, 20);
    form.setVerticalSpacing(14);
    QLabel message(create ? "设置独立口令（12–510 字节）。忘记口令将无法恢复已保存的密码。"
                          : "请输入创建时的登录密码或原钥匙串口令，不是远程账户密码。");
    message.setWordWrap(true);
    message.setMinimumWidth(350);
    form.addRow(&message);
    QLineEdit password, confirmation;
    for (auto field : {&password, &confirmation}) {
        field->setEchoMode(QLineEdit::Password);
        field->setMaxLength(511);
        field->setInputMethodHints(Qt::ImhHiddenText | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    }
    form.addRow("钥匙串口令", &password);
    if (create) form.addRow("确认口令", &confirmation);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons.button(QDialogButtonBox::Ok)->setText(create ? "创建" : "解锁");
    buttons.button(QDialogButtonBox::Cancel)->setText("取消");
    form.addRow(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (create && password.text() != confirmation.text()) {
            message.setText("两次输入的口令不一致。");
            return;
        }
        auto bytes = password.text().toUtf8();
        const bool valid = bytes.size() >= (create ? 12 : 1) && bytes.size() <= (create ? 510 : 511) && !bytes.contains('\0')
                           && !bytes.contains('\n') && !bytes.contains('\r');
        const bool sent = valid && send(channel, bytes.constData(), bytes.size(), MSG_NOSIGNAL) == bytes.size();
        explicit_bzero(bytes.data(), bytes.size());
        if (!valid) {
            message.setText(create ? "请使用 12–510 字节的单行口令。" : "请输入有效的原口令。");
            return;
        }
        password.clear();
        confirmation.clear();
        if (!sent) return dialog.reject();
        buttons.setEnabled(false);
        password.setEnabled(false);
        confirmation.setEnabled(false);
    });
    QSocketNotifier reply(channel, QSocketNotifier::Read);
    QObject::connect(&reply, &QSocketNotifier::activated, &dialog, [&] {
        reply.setEnabled(false);
        char status;
        if (recv(channel, &status, 1, MSG_DONTWAIT) == 1 && status == '+') return dialog.accept();
        password.clear();
        confirmation.clear();
        if (buttons.isEnabled()) return dialog.reject();
        message.setText("无法打开钥匙串。请检查口令和存储状态后重试。");
        buttons.setStandardButtons(QDialogButtonBox::Cancel);
        buttons.button(QDialogButtonBox::Cancel)->setText("关闭");
        buttons.setEnabled(true);
    });
    return dialog.exec() == QDialog::Accepted ? 0 : 1;
}
