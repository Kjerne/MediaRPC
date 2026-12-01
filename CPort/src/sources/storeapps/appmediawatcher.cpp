#include "appmediawatcher.h"

#include "app/log.h"

#include <QDateTime>
#include <QTimer>
#include <atomic>
#include <vector>

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <UIAutomation.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>

namespace mrpc {

namespace {

using namespace winrt::Windows::Media::Control;

constexpr int kIdlePollMs = 4000;     // no session for our app: just look for one
constexpr int kActivePollMs = 2000;   // session open
constexpr int kUrlRefreshMs = 10000;  // re-read the URL at least this often while active

qint64 toUnixMs(const winrt::Windows::Foundation::DateTime& t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(winrt::clock::to_sys(t).time_since_epoch()).count();
}

double seconds(const winrt::Windows::Foundation::TimeSpan& s) {
    return std::chrono::duration<double>(s).count();
}

// The app window: an Edge "Chrome_WidgetWin_1" top-level window whose taskbar app id
// (the --ip-aumid Edge got from the Store package) is the session's app id.
struct FindCtx {
    std::wstring aumid;
    std::vector<HWND> found;
};

bool windowAumid(HWND hwnd, std::wstring& out) {
    IPropertyStore* store = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store))) || !store) return false;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    bool ok = false;
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
        out = pv.pwszVal;
        ok = true;
    }
    PropVariantClear(&pv);
    store->Release();
    return ok;
}

BOOL CALLBACK findWindowProc(HWND hwnd, LPARAM lp) {
    auto* fc = reinterpret_cast<FindCtx*>(lp);
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER)) return TRUE;
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return TRUE;
    std::wstring id;
    if (windowAumid(hwnd, id) && _wcsicmp(id.c_str(), fc->aumid.c_str()) == 0) fc->found.push_back(hwnd);
    return TRUE;
}

}  // namespace

class AppMediaWorker : public QObject {
public:
    AppMediaWorker(AppMediaWatcher* owner, QString needle, QString host, QString marker)
        : m_owner(owner), m_needle(std::move(needle)), m_host(std::move(host)), m_marker(std::move(marker)) {}

    ~AppMediaWorker() override {
        // Runs on the worker thread (deleteLater via QThread::finished).
        m_uia = nullptr;
        m_manager = nullptr;
        winrt::uninit_apartment();
    }

    std::atomic_bool background{false};

    void begin() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        m_timer = new QTimer(this);
        m_timer->setSingleShot(true);
        QObject::connect(m_timer, &QTimer::timeout, this, [this] { poll(); });
        poll();
    }

private:
    void poll() {
        int next = kIdlePollMs;
        try {
            next = pollOnce();
        } catch (const winrt::hresult_error& e) {
            mrpcDebug() << "[store-app] media session error:" << QString::fromStdWString(std::wstring(e.message()));
            m_manager = nullptr;   // re-request next time
        } catch (...) {
            m_manager = nullptr;
        }
        m_timer->start(next);
    }

    int pollOnce() {
        if (!m_manager) m_manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();

        GlobalSystemMediaTransportControlsSession session{nullptr};
        for (const auto& s : m_manager.GetSessions()) {
            const QString id = QString::fromStdWString(std::wstring(s.SourceAppUserModelId()));
            if (id.contains(m_needle, Qt::CaseInsensitive)) {
                session = s;
                break;
            }
        }

        AppMediaSnapshot snap;
        if (!session) {
            m_url.clear();
            m_lastKey.clear();
            publish(snap);
            return kIdlePollMs;
        }

        snap.session = true;
        snap.aumid = QString::fromStdWString(std::wstring(session.SourceAppUserModelId()));
        try {
            const auto props = session.TryGetMediaPropertiesAsync().get();
            if (props) snap.smtcTitle = QString::fromStdWString(std::wstring(props.Title()));
        } catch (...) {
            // Properties can be briefly unavailable while the page swaps media.
        }
        const auto info = session.GetPlaybackInfo();
        snap.playing = info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
        if (const auto r = info.PlaybackRate()) snap.rate = r.Value() > 0 ? r.Value() : 1.0;
        const auto tl = session.GetTimelineProperties();
        snap.positionS = seconds(tl.Position() - tl.StartTime());
        snap.durationS = seconds(tl.EndTime() - tl.StartTime());
        snap.snapMs = toUnixMs(tl.LastUpdatedTime());

        // URL: on any change Windows reports (new title, length, play state), else every 10 s.
        const QString key = snap.smtcTitle + QLatin1Char('|') + QString::number(snap.durationS, 'f', 0) + QLatin1Char('|') +
                            QString::number(snap.playing);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!background && (key != m_lastKey || m_url.isEmpty() || now - m_urlAtMs > kUrlRefreshMs)) {
            QElapsedTimerLite t;
            m_url = readUrl(snap.aumid.toStdWString());
            snap.uiaMs = t.ms();
            m_urlAtMs = now;
            m_lastKey = key;
        }
        snap.url = m_url;
        publish(snap);
        return kActivePollMs;
    }

    struct QElapsedTimerLite {
        LARGE_INTEGER f{}, s{};
        QElapsedTimerLite() { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&s); }
        int ms() const {
            LARGE_INTEGER e;
            QueryPerformanceCounter(&e);
            return static_cast<int>((e.QuadPart - s.QuadPart) * 1000 / f.QuadPart);
        }
    };

    // All windows of the app (EnumWindows is cheap); the first on a playback page
    // wins, else the first readable URL.
    QString readUrl(const std::wstring& aumid) {
        FindCtx fc{aumid, {}};
        EnumWindows(findWindowProc, reinterpret_cast<LPARAM>(&fc));
        if (fc.found.empty()) return {};
        if (!m_uia) m_uia = winrt::create_instance<IUIAutomation>(__uuidof(CUIAutomation), CLSCTX_INPROC_SERVER);
        QString fallback;
        for (HWND hwnd : fc.found) {
            const QString url = windowUrl(hwnd);
            if (url.contains(m_marker, Qt::CaseInsensitive)) return url;
            if (fallback.isEmpty()) fallback = url;
        }
        return fallback;
    }

    QString windowUrl(HWND hwnd) {
        winrt::com_ptr<IUIAutomationElement> root;
        if (FAILED(m_uia->ElementFromHandle(hwnd, root.put())) || !root) return {};
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(L"RootWebArea");
        winrt::com_ptr<IUIAutomationCondition> cond;
        const HRESULT hr = m_uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, cond.put());
        VariantClear(&v);
        if (FAILED(hr)) return {};
        winrt::com_ptr<IUIAutomationElementArray> found;
        if (FAILED(root->FindAll(TreeScope_Descendants, cond.get(), found.put())) || !found) return {};
        int n = 0;
        found->get_Length(&n);
        for (int i = 0; i < n; ++i) {
            winrt::com_ptr<IUIAutomationElement> el;
            if (FAILED(found->GetElement(i, el.put())) || !el) continue;
            VARIANT val;
            VariantInit(&val);
            if (SUCCEEDED(el->GetCurrentPropertyValue(UIA_ValueValuePropertyId, &val)) && val.vt == VT_BSTR && val.bstrVal) {
                QString url = QString::fromWCharArray(val.bstrVal, static_cast<int>(SysStringLen(val.bstrVal)));
                VariantClear(&val);
                if (url.contains(m_host, Qt::CaseInsensitive)) {
                    const int q = url.indexOf(QLatin1Char('?'));
                    return q >= 0 ? url.left(q) : url;   // drop trackId / tctx
                }
            } else {
                VariantClear(&val);
            }
        }
        return {};
    }

    void publish(const AppMediaSnapshot& s) { Q_EMIT m_owner->snapshot(s); }

    AppMediaWatcher* m_owner;
    QString m_needle, m_host, m_marker;
    QTimer* m_timer = nullptr;
    GlobalSystemMediaTransportControlsSessionManager m_manager{nullptr};
    winrt::com_ptr<IUIAutomation> m_uia;
    QString m_url, m_lastKey;
    qint64 m_urlAtMs = 0;
};

AppMediaWatcher::AppMediaWatcher(QString aumidNeedle, QString host, QString playMarker, QObject* parent) : QObject(parent) {
    qRegisterMetaType<mrpc::AppMediaSnapshot>();
    m_thread.setObjectName(QStringLiteral("store-app-") + aumidNeedle.toLower());
    m_worker = new AppMediaWorker(this, std::move(aumidNeedle), std::move(host), std::move(playMarker));
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
}

AppMediaWatcher::~AppMediaWatcher() {
    m_thread.quit();
    m_thread.wait(3000);
}

void AppMediaWatcher::start() {
    if (m_thread.isRunning()) return;
    m_thread.start(QThread::LowPriority);
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->begin(); }, Qt::QueuedConnection);
}

void AppMediaWatcher::setBackground(bool bg) { m_worker->background = bg; }

}  // namespace mrpc
