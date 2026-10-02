#pragma once

#include <QObject>

// Desktop notifications through org.freedesktop.Notifications (rendered by the
// Omarchy shell on Omarchy).
class Notifier : public QObject
{
    Q_OBJECT
public:
    explicit Notifier(QObject *parent = nullptr);

    Q_INVOKABLE void notify(const QString &summary, const QString &body, bool urgent = false);
    void setEnabled(bool enabled) { m_enabled = enabled; }

private:
    bool m_enabled = true;
    uint m_lastId = 0;
};
