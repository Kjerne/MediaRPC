#pragma once
// Small painted building blocks for the Now Playing panel (after F1DockTimers'
// ui/widgets: Text, PillButton, IconButton, Divider) plus the panel's own
// progress bar, status dot and poster.

#include "theme.h"

#include <QLabel>
#include <QPixmap>
#include <QWidget>

namespace mrpc::panel {

// Single-line label that elides instead of clipping.
class Text : public QWidget {
    Q_OBJECT
public:
    Text(const QString& text, double size = 13, bool bold = false, const QString& color = {},
         Qt::Alignment align = Qt::AlignLeft, double tracking = 0.0, QWidget* parent = nullptr);
    void setText(const QString& text);
    QString text() const { return m_text; }
    void setColor(const QString& color);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_text;
    QFont m_font;
    QColor m_color;
    Qt::Alignment m_align;
};

// Word-wrapped label limited to `maxLines`; the last line is elided.
class WrapText : public QLabel {
    Q_OBJECT
public:
    WrapText(double size, bool bold, const QString& color, int maxLines, QWidget* parent = nullptr);
    void setFullText(const QString& text);
    QString fullText() const { return m_full; }

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void refit();
    QString m_full;
    int m_maxLines;
    int m_fitWidth = -1;
};

// Outlined (or accent-filled) rounded button with optional leading glyph.
class PillButton : public QWidget {
    Q_OBJECT
public:
    PillButton(const QString& text, char16_t icon = 0, bool primary = false, QWidget* parent = nullptr);
    void setText(const QString& text, char16_t icon = 0);
Q_SIGNALS:
    void clicked();

protected:
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent*) override;

private:
    void fit();
    QString m_text;
    char16_t m_icon;
    bool m_primary, m_hover = false;
    QFont m_font, m_iconFont;
};

// Tiny glyph button for the header.
class IconButton : public QWidget {
    Q_OBJECT
public:
    IconButton(char16_t icon, const QString& tip, int size = 14, QWidget* parent = nullptr);
    void setIcon(char16_t icon);
    void setActive(bool on);
Q_SIGNALS:
    void clicked();

protected:
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent*) override;

private:
    char16_t m_icon;
    QFont m_font;
    bool m_hover = false, m_active = false;
};

class Divider : public QWidget {
    Q_OBJECT
public:
    explicit Divider(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent*) override;
};

// Thin rounded progress bar (fraction 0..1, < 0 = unknown: empty track).
class ProgressBar : public QWidget {
    Q_OBJECT
public:
    explicit ProgressBar(QWidget* parent = nullptr);
    void setFraction(double f);
    void setDimmed(bool on);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    double m_frac = -1;
    bool m_dim = false;
};

class Dot : public QWidget {
    Q_OBJECT
public:
    explicit Dot(QWidget* parent = nullptr);
    void setColor(const QColor& c);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QColor m_c;
};

// 2:3 poster with rounded corners; cover-cropped. Without an image it shows the app icon.
class Poster : public QWidget {
    Q_OBJECT
public:
    explicit Poster(QWidget* parent = nullptr);
    void setPixmap(const QPixmap& pm);   // null = fallback

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QPixmap m_pm;
};

// Round Discord-style avatar with a status dot bottom-right, ringed in the panel
// background colour. Without a picture it shows the app icon.
class Avatar : public QWidget {
    Q_OBJECT
public:
    explicit Avatar(int size = 36, QWidget* parent = nullptr);
    void setPixmap(const QPixmap& pm);   // null = app icon
    void setDotColor(const QColor& c);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QPixmap m_pm;
    QColor m_dot;
};

}  // namespace mrpc::panel
