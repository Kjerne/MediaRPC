#pragma once
// The Now Playing panel (tray popup body), styled like F1DockTimers' F1Panel:
// header (Discord-style avatar + status dot, name, status line, pin, minimize), optional update
// banner, a playing card (poster, title, state, service, progress) or the idle
// view, and a footer with Refresh / Pause presence / Settings.

#include "ui/uimodule.h"
#include "widgets.h"

#include <QHash>
#include <QPointer>
#include <QStackedWidget>
#include <QTimer>
#include <QWidget>

class QNetworkReply;

namespace mrpc::panel {

// "● Emby  ● Plezy  ● Silo  ● Browser": per-source connection dots under the card.
class SourceDots : public QWidget {
    Q_OBJECT
public:
    struct Dot {
        QString label;
        QColor color;
        QString tip;
    };
    using QWidget::QWidget;
    void setDots(const QList<Dot>& dots);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QList<Dot> m_dots;
};

class NowPanel : public QWidget {
    Q_OBJECT
public:
    NowPanel(const UiContext& ctx, QWidget* parent = nullptr);
    void setPinned(bool on);
    bool pinned() const { return m_pinned; }
    void setTicking(bool on);   // 1 s position updates while the popup is visible
    double bgOpacity = 0.97;

Q_SIGNALS:
    void closeRequested();
    void pinToggled(bool on);
    void contentResized();   // height may have changed (popup re-anchors)

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void build();
    void onChanged();
    void onStatus();
    void tick();
    void loadPoster(const QString& url);
    void updateProfile();   // avatar dot, name, status line, tooltip
    void loadAvatar(const QString& url);
    void refreshSources();

    UiContext m_ctx;
    bool m_pinned = false;
    QTimer m_tick;

    Avatar* m_avatar = nullptr;
    Text* m_name = nullptr;
    Text* m_statusLine = nullptr;
    IconButton* m_pinBtn = nullptr;

    QWidget* m_banner = nullptr;
    Text* m_bannerText = nullptr;

    QStackedWidget* m_stack = nullptr;
    // playing
    Poster* m_poster = nullptr;
    Text* m_service = nullptr;
    WrapText* m_title = nullptr;
    WrapText* m_state = nullptr;
    QLabel* m_playGlyph = nullptr;
    Text* m_playText = nullptr;
    ProgressBar* m_bar = nullptr;
    Text* m_elapsed = nullptr;
    Text* m_total = nullptr;
    Text* m_pausedNote = nullptr;
    // idle
    Text* m_idleTitle = nullptr;
    WrapText* m_idleStatus = nullptr;

    PillButton* m_pauseBtn = nullptr;
    SourceDots* m_sources = nullptr;

    QString m_posterUrl;
    QPointer<QNetworkReply> m_posterReply;
    QHash<QString, QPixmap> m_posterCache;
    QStringList m_posterOrder;

    QString m_avatarUrl;
    QPointer<QNetworkReply> m_avatarReply;
    QHash<QString, QPixmap> m_avatarCache;
};

}  // namespace mrpc::panel
