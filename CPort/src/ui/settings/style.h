#pragma once
// Look of the settings window, modelled on F1DockTimers (ui/theme + settings_dialog):
// the Noctalia dark palette on Fusion, pill tabs, wrapping check-box rows,
// muted section headings and hint text.

#include <QCheckBox>
#include <QColor>
#include <QLabel>
#include <QString>
#include <QWidget>

namespace mrpc::ui {

struct Palette {
    static constexpr const char* accent = "#BCC2FF";
    static constexpr const char* onAccent = "#262C67";
    static constexpr const char* surface = "#1B1B29";
    static constexpr const char* field = "#24243A";
    static constexpr const char* button = "#2A2A40";
    static constexpr const char* buttonHover = "#33334C";
    static constexpr const char* onSurface = "#E4E1EC";
    static constexpr const char* muted = "#C6C5D0";
    static constexpr const char* outline = "#46464F";
    static constexpr const char* error = "#FFB4AB";
};

inline QColor color(const char* c) { return QColor::fromString(QLatin1StringView(c)); }

// Fusion + the dark palette for the whole app (F1DockTimers applyDarkPalette).
// Called once from main() before any window exists.
void applyAppStyle();

// Stylesheet for the settings window (inputs, check boxes, buttons, tooltips).
QString settingsStylesheet();

// Dark Windows title bar for a top-level window (no-op where unsupported).
void darkTitleBar(QWidget* window);

// Tab button: outlined, filled with the accent when selected.
class PillButton : public QWidget {
    Q_OBJECT
public:
    explicit PillButton(const QString& text, bool selected = false, QWidget* parent = nullptr);
    void setSelected(bool on);
Q_SIGNALS:
    void clicked();

protected:
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent*) override;

private:
    QString m_text;
    bool m_selected;
    bool m_hover = false;
};

// A check box whose text wraps; a click anywhere on the row flips it.
class Toggle : public QWidget {
    Q_OBJECT
public:
    Toggle(const QString& text, bool checked, QWidget* parent = nullptr);
    QCheckBox* box;
    QLabel* label;

protected:
    void mouseReleaseEvent(QMouseEvent* e) override;
};

// Upper-case muted heading inside a page ("EMBY").
QLabel* sectionLabel(const QString& text);
// Small muted wrapping text under a field.
QLabel* hintLabel(const QString& text);

}  // namespace mrpc::ui
