#pragma once
// Silo sign-in for the Silage source (source_silage.py _load_auth/_save_auth/
// _refresh/_pair/_ensure_auth). SILAGE_API_KEY wins if set; otherwise a device
// pairing (the user approves a code in the Silo web UI) whose token pair is kept
// in <settingsDir>/silage_auth.json, same format as the Python build:
// {"origin": ..., "access_token": ..., "refresh_token": ...}

#include <QObject>
#include <QTimer>

class QNetworkAccessManager;

namespace mrpc {

class SilageAuth : public QObject {
    Q_OBJECT
public:
    explicit SilageAuth(QObject* parent = nullptr);
    void setNam(QNetworkAccessManager* nam) { m_nam = nam; }

    void load();
    // Bearer token for origin, or empty while a pairing runs (it starts one if needed).
    QString token(const QString& origin);
    bool usingApiKey() const { return !m_apiKey.isEmpty(); }
    QString origin() const { return m_origin; }   // server we paired with
    // 401: swap the refresh token for a new pair. done(true) = retry with token().
    // A network blip keeps the tokens; a rejected refresh forgets them (pair again).
    void refresh(const QString& origin, std::function<void(bool)> done);
    void stop();

Q_SIGNALS:
    void signedIn();

private:
    void save();
    void startPairing(const QString& origin);
    void pollPairing();
    void endPairing(const QString& why);

    QNetworkAccessManager* m_nam = nullptr;
    QString m_apiKey;
    QString m_origin, m_access, m_refresh;

    // pairing
    bool m_pairing = false;
    QString m_pairOrigin, m_deviceCode;
    qint64 m_pairDeadlineMs = 0;
    QTimer m_pairTimer;
    bool m_refreshing = false;
};

}  // namespace mrpc
