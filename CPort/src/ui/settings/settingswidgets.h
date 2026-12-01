#pragma once
// Small painted widgets for the Settings window: an on/off switch, a status dot,
// the Discord activity preview card and the taskbar pill preview.

#include <QCheckBox>
#include <QColor>
#include <QPixmap>
#include <QStringList>
#include <QWidget>
#include <optional>

namespace mrpc::ui {

// QCheckBox painted as a sliding switch (still a QCheckBox for the field code).
class Switch : public QCheckBox {
    Q_OBJECT
public:
    explicit Switch(QWidget* parent = nullptr);
    QSize sizeHint() const override { return {38, 22}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override;
    bool hitButton(const QPoint& pos) const override { return rect().contains(pos); }
};

// A round coloured dot.
class StatusDot : public QWidget {
    Q_OBJECT
public:
    explicit StatusDot(QWidget* parent = nullptr);
    void setColor(const QColor& c);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QColor m_color;
};

// What the Discord profile card shows.
struct PreviewData {
    QString header;          // "Watching MediaRPC"
    QString name;            // bold first line (Discord app / activity name)
    QString details, state;
    QPixmap large;           // null = app icon placeholder
    bool paused = false;
    bool showSmall = true;
    std::optional<qint64> start, end;   // unix seconds
    QStringList buttons;     // labels, at most 2
    bool hidden = false;     // service hidden from Discord
    bool empty = false;      // "nothing would show"
};

// Mimics an activity on a Discord profile.
class PresencePreview : public QWidget {
    Q_OBJECT
public:
    explicit PresencePreview(QWidget* parent = nullptr);
    void setData(const PreviewData& d);
    QSize sizeHint() const override;
    bool hasHeightForWidth() const override { return false; }

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void timerEvent(QTimerEvent*) override;

private:
    int wantedHeight() const;
    PreviewData m_d;
    int m_timer = 0;
};

// The taskbar pill as it would look (style / accent / font size).
class PillPreview : public QWidget {
    Q_OBJECT
public:
    explicit PillPreview(QWidget* parent = nullptr);
    void setLook(const QString& style, const QColor& accent, double fontPx, bool enabled);
    QSize sizeHint() const override { return {300, 52}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_style = QStringLiteral("full");
    QColor m_accent;
    double m_fontPx = 12;
    bool m_enabled = true;
};

}  // namespace mrpc::ui
