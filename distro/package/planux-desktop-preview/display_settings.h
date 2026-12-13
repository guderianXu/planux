#pragma once
#include <QObject>
#include <QRect>
#include <QTimer>
#include <QVariant>

class DisplaySettings final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled CONSTANT)
    Q_PROPERTY(bool mirror READ mirror CONSTANT)
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(int seconds READ seconds NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
public:
    explicit DisplaySettings(bool native);
    ~DisplaySettings() override;
    bool enabled() const { return m_enabled; }
    bool mirror() const { return m_mirror; }
    QVariantList outputs() const { return m_draft; }
    bool dirty() const { return m_draft != m_saved; }
    int seconds() const { return m_seconds; }
    bool ready() const { return m_ready; }
    QString message() const { return m_message; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void moveOutput(int index, int x, int y);
    Q_INVOKABLE void transform(int index, double scale, int rotation);
    Q_INVOKABLE void primary(int index);
    Q_INVOKABLE void cycleRate(int index);
    Q_INVOKABLE void toggleVrr(int index);
    Q_INVOKABLE void arrange();
    Q_INVOKABLE void apply();
    Q_INVOKABLE void keep();
    Q_INVOKABLE void reset();
signals:
    void changed();
private:
    bool editable(int i) const;
    void place(int index, QRect target);
    void update(QVariantList next);
    void report(const QString &message);
    void stopPreview();
    bool m_enabled, m_mirror, m_ready = false;
    int m_seconds = 0;
    QTimer m_timer;
    QString m_state, m_preview, m_file, m_message;
    QVariantList m_saved, m_draft;
    QByteArray m_original, m_candidate;
};
