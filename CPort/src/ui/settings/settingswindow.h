#pragma once
// The Settings window, styled like F1DockTimers' settings dialog: pill tabs on
// top, one scrolling page per tab, Cancel / Save / Save & restart below.
//
// Basic mode (default): Discord (live preview, buttons, text templates), Sources
// (one card per source with status and Test), Look, General.
// Advanced mode (switch in the header, remembered in QSettings): adds Metadata,
// Images, Tuning, Panel & pill, Debug, the raw per-source fields inside the
// source cards, and a search box that filters every setting across pages.
//
// Nothing is written until Save; Save writes .env with envfile::write (comments
// and order kept, byte-identical when nothing changed) and "Save & restart" then
// re-launches the app. Each field has a small reset button (back to its default,
// still needs Save) that shows when the value differs from the default.

#include "envfile.h"
#include "ui/uimodule.h"

#include <QList>
#include <QMap>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <utility>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkReply;
class QPushButton;
class QToolButton;
class QVBoxLayout;

namespace mrpc::ui {

class PillButton;
class PillPreview;
class PresencePreview;
class StatusDot;
class Switch;
class Toggle;

class SettingsWindow : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Normal, FirstRun };
    SettingsWindow(const UiContext& ctx, Mode mode, const QString& message = {}, QWidget* parent = nullptr);

    void setMessage(const QString& message, bool error);
    void setPage(int index);
    bool hasChanges() const;
    // Key -> value the form would save (also used by tests / tooling).
    QString formValue(const QString& key) const;
    // What Save would hand to envfile::write (tests / tooling).
    envfile::Updates pendingUpdates() const;
    bool advanced() const { return m_advanced; }
    void setAdvanced(bool on);
    void setSearch(const QString& text);

protected:
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    enum class Kind { Str, Secret, Bool, Int, Float, Choice, Custom };
    struct Field {
        QString key, label;
        Kind kind = Kind::Str;
        QString def, tip;
        bool indent = false;
        QList<std::pair<QString, QString>> choices;   // Choice: value, label
        int min = 0, max = 9'999'999;
        QWidget* row = nullptr;       // whole row (search / mode visibility)
        QWidget* control = nullptr;   // QLineEdit / QCheckBox / QSpinBox / QDoubleSpinBox / QComboBox
        QToolButton* reset = nullptr;
        // Custom fields (composite controls): read and write the value as text.
        std::function<QString()> get;
        std::function<void(const QString&)> set;
        QString canonStored, canonDef;   // get() right after set(stored) / set(def)
    };
    struct Page {
        QString title;
        bool advanced = false;
        QWidget* w = nullptr;
        QVBoxLayout* lay = nullptr;
        QLabel* heading = nullptr;   // shown while searching
        PillButton* tab = nullptr;
    };
    struct Block {
        QWidget* w = nullptr;
        int page = 0;
        bool advanced = false;
        QString text;   // lower-case search text (title, hints, field labels/keys)
    };
    struct Item {      // a row that search / mode can hide on its own
        QWidget* w = nullptr;
        int block = 0;
        bool advanced = false;
        QString text;
    };
    struct SourceCard {
        QString id, enableKey;
        StatusDot* dot = nullptr;
        QLabel* status = nullptr;
        QLabel* result = nullptr;
        QPushButton* test = nullptr;
    };

    // ── building blocks ──
    QVBoxLayout* page(const QString& title, bool advanced = false);
    QVBoxLayout* block(const QString& title, bool advanced = false, QWidget* frame = nullptr);
    QVBoxLayout* card(const QString& title, const QString& enableKey, const QString& id, const QString& blurb);
    QLabel* hint(QBoxLayout* p, const QString& text, bool indent = false);
    Field& add(Field f, QBoxLayout* into = nullptr);
    Field& addCustom(const QString& key, const QString& label, const QString& def, std::function<QString()> get,
                     std::function<void(const QString&)> set, const QString& searchText = {});
    void item(QWidget* w, const QString& text, bool advanced = false);
    void advancedOnly(const QString& key);
    QToolButton* resetButton(const QString& key);
    QPushButton* smallButton(const QString& text, const QString& tip = {});
    QWidget* testRow(QPushButton* button, QLabel* result);
    void setResult(QLabel* label, bool ok, const QString& text, bool busy = false);
    void dependsOn(const QString& master, QWidget* body);
    void edited(const QString& key);

    // ── pages ──
    void buildDiscord();
    void buildDiscordButtons();
    void buildTemplates();
    void buildSources();
    void buildHide();
    void buildLook();
    void buildGeneral();
    void buildMetadata();
    void buildImages();
    void buildTuning();
    void buildPanelExtras();
    void buildDebug();

    // ── behaviour ──
    void refreshVisibility();
    void refreshStatuses();
    void refreshDiscordStatus();
    void schedulePreview();
    void updatePreview();
    void updatePillPreview();
    void updateButtonsUi();
    void showTemplateSource();
    void updateEmbyAccount();
    void testSource(const QString& id);
    void embySignIn();
    void fetchPoster(const QString& url);
    void insertToken(const QString& token);

    // ── values ──
    void applyValue(Field& f, const QString& v);
    bool isDefault(const Field& f) const;
    bool showReset(const Field& f) const;
    void loadValues(const QMap<QString, QString>& overlay = {});
    QString storedValue(const Field& f) const;   // what .env says now (or the default)
    bool validate(QString* error) const;
    bool save(bool restart);
    void importLegacy(const QString& dir);

    UiContext m_ctx;
    Mode m_mode;
    QMap<QString, QString> m_current;   // active .env values when loaded
    QMap<QString, Field> m_fields;
    QStringList m_order;                // keys in page order
    QList<Page> m_pages;
    QList<Block> m_blocks;
    QList<Item> m_items;
    QSet<QWidget*> m_condHidden;        // rows hidden by their own logic (unticked button URL...)
    QBoxLayout* m_tabRow = nullptr;
    QVBoxLayout* m_stack = nullptr;
    QVBoxLayout* m_blockLay = nullptr;  // where add() puts rows by default
    QLabel* m_banner = nullptr;
    QLineEdit* m_search = nullptr;
    QLabel* m_noResults = nullptr;
    Switch* m_advSwitch = nullptr;
    Toggle* m_autostart = nullptr;
    bool m_autostartInitial = false;
    bool m_advanced = false;
    bool m_loading = false;
    int m_page = 0;
    QString m_query;

    // Discord page.
    StatusDot* m_discordDot = nullptr;
    QLabel* m_discordText = nullptr;
    PresencePreview* m_preview = nullptr;
    QLabel* m_previewCaption = nullptr;
    QString m_previewMode = QStringLiteral("live");   // live | movie | show
    QTimer m_previewTimer;
    QString m_posterUrl;
    QPixmap m_poster;
    QPointer<QNetworkReply> m_posterReply;
    struct ButtonKind {
        QString kind, label, urlKey;
        QCheckBox* box = nullptr;
        QLabel* order = nullptr;
        QWidget* extra = nullptr;   // profile URL row / custom fields
    };
    QList<ButtonKind> m_buttonKinds;
    QStringList m_buttonOrder;          // kinds in RPC_BUTTONS order ("custom" for Label|URL)
    QLineEdit* m_customLabel = nullptr;
    QLineEdit* m_customUrl = nullptr;
    QLabel* m_buttonsNote = nullptr;
    QMap<QString, QString> m_tpl;       // TPL_* key -> value
    QComboBox* m_tplSource = nullptr;
    QLineEdit* m_tplDetails = nullptr;
    QLineEdit* m_tplState = nullptr;
    QLineEdit* m_tplFocus = nullptr;
    QLabel* m_tplNote = nullptr;

    // Sources page.
    QList<SourceCard> m_cards;
    QTimer m_statusTimer;
    QLabel* m_embyAccount = nullptr;
    QMap<QString, QCheckBox*> m_showOn;   // service key -> "Show on Discord"
    QStringList m_hideExtra;              // DISCORD_HIDE entries this build doesn't know

    // Look / panel.
    QString m_accent;                     // PANEL_ACCENT form value ("" = default)
    QList<std::pair<QString, QPushButton*>> m_swatches;
    QPushButton* m_customSwatch = nullptr;
    PillPreview* m_pillPreview = nullptr;

    // Metadata.
    QListWidget* m_ratingList = nullptr;
};

}  // namespace mrpc::ui
