#include <QApplication>
#include <QFile>
#include <QWidget>
#include "ui_form.h"

class Form final : public QWidget
{
    Q_OBJECT
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    Ui::Form ui;
    Form form;
    ui.setupUi(&form);
    QFile resource(":/form.ui");
    if (!resource.open(QIODevice::ReadOnly) || !resource.readAll().contains("<class>Form</class>"))
        return 1;
    if (form.objectName() != "Form" || QByteArray(form.metaObject()->className()) != "Form")
        return 2;
    qInfo("Planux Qt %s", qVersion());
    return 0;
}

#include "main.moc"
