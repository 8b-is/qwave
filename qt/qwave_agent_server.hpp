#pragma once
// qwave_agent_server.hpp — Embedded Native AI Agent Control Plane for qwave-qt
//
// Exposes a deterministic HTTP/JSON control API on `QWAVE_CONTROL_BIND`
// (default `127.0.0.1:42124`, container `0.0.0.0:42124`) backed directly by
// Qt6 Widgets + Qt6 WebEngine + `qwave_core.h` (Rust sovereign core).
//
// Zero external dependencies beyond Qt6Widgets, Qt6WebEngineWidgets, Qt6Network.

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPageLayout>
#include <QPageSize>
#include <QPixmap>
#include <QPointer>
#include <QScreen>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QWebEngineHistory>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <QWheelEvent>
#include <QWidget>

#include <functional>
#include <memory>
#include <vector>

#include "qwave_core.h"

struct QwaveConsoleEntry {
    qint64 tsMs = 0;
    int level = 0;
    QString message;
    QString sourceId;
    int lineNumber = 0;
};

struct QwaveDownloadEntry {
    int id = 0;
    QString url;
    QString filePath;
    QString state;
    qint64 receivedBytes = 0;
    qint64 totalBytes = 0;
    qint64 startedAtMs = 0;
};

struct QwaveTabRecord {
    int tabId = 0;
    QPointer<QWebEngineView> view;
    bool loading = false;
    int loadProgress = 0;
    std::vector<QwaveConsoleEntry> consoleLogs;
};

struct QwaveAgentCallbacks {
    QMainWindow *window = nullptr;
    QTabWidget *tabs = nullptr;
    QWidget *navBar = nullptr;
    QWidget *bmBar = nullptr;
    QString studioBaseUrl;
    QString gpuMode;
    int cdpPort = 0;
    std::vector<QwaveTabRecord> *tabRecords = nullptr;
    std::vector<QwaveDownloadEntry> *downloads = nullptr;
    std::function<int(const QUrl &, bool)> createTab;
    std::function<bool(int)> closeTabById;
    std::function<QUrl(const QString &)> resolveInput;
    std::function<void()> syncAddressBar;
};

class QwaveAgentServer : public QObject {
public:
    explicit QwaveAgentServer(QwaveAgentCallbacks cb, QObject *parent = nullptr)
        : QObject(parent), m_cb(std::move(cb)) {
        m_token = QString::fromUtf8(qgetenv("QWAVE_CONTROL_TOKEN")).trimmed();
    }

    bool start(const QString &bindSpec) {
        QString hostStr = QStringLiteral("127.0.0.1");
        quint16 port = 42124;
        const int colon = bindSpec.lastIndexOf(QLatin1Char(':'));
        if (colon > 0) {
            hostStr = bindSpec.left(colon).trimmed();
            bool ok = false;
            const int parsed = bindSpec.mid(colon + 1).trimmed().toInt(&ok);
            if (ok && parsed > 0 && parsed <= 65535) {
                port = static_cast<quint16>(parsed);
            }
        }
        QHostAddress addr(hostStr);
        if (hostStr == QStringLiteral("0.0.0.0") || addr.isNull()) {
            addr = (hostStr == QStringLiteral("0.0.0.0")) ? QHostAddress::AnyIPv4 : QHostAddress::LocalHost;
        }

        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, [this]() {
            while (m_server->hasPendingConnections()) {
                QTcpSocket *sock = m_server->nextPendingConnection();
                attachSocket(sock);
            }
        });
        return m_server->listen(addr, port);
    }

    quint16 listeningPort() const {
        return m_server ? m_server->serverPort() : 0;
    }

private:
    struct PendingRequest {
        QByteArray buffer;
        bool headersParsed = false;
        int headerEnd = -1;
        int contentLength = 0;
        QString method;
        QString rawTarget;
        QString route;
        QString query;
        QString authHeader;
    };

    static bool constantTimeEq(const QByteArray &a, const QByteArray &b) {
        if (a.size() != b.size()) return false;
        unsigned char diff = 0;
        for (int i = 0; i < a.size(); ++i) {
            diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
        }
        return diff == 0;
    }

    static void sendRaw(QPointer<QTcpSocket> sock,
                        const QByteArray &statusLine,
                        const QByteArray &contentType,
                        const QByteArray &body) {
        if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
        QByteArray hdr;
        hdr.reserve(256);
        hdr.append("HTTP/1.1 ");
        hdr.append(statusLine);
        hdr.append("\r\nContent-Type: ");
        hdr.append(contentType);
        hdr.append("\r\nContent-Length: ");
        hdr.append(QByteArray::number(body.size()));
        hdr.append("\r\nCache-Control: no-store\r\nX-Qwave-Control: 1\r\nConnection: close\r\n\r\n");
        sock->write(hdr);
        if (!body.isEmpty()) {
            sock->write(body);
        }
        sock->flush();
        sock->disconnectFromHost();
    }

    static void sendJson(QPointer<QTcpSocket> sock,
                         const QJsonObject &obj,
                         const QByteArray &status = "200 OK") {
        sendRaw(sock, status, "application/json; charset=utf-8",
                QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    static void sendError(QPointer<QTcpSocket> sock,
                          const QString &msg,
                          const QByteArray &status = "400 Bad Request") {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), false);
        obj.insert(QStringLiteral("error"), msg);
        sendJson(sock, obj, status);
    }

    static QJsonObject parseJsonBody(const QByteArray &body) {
        if (body.trimmed().isEmpty()) return {};
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        return doc.isObject() ? doc.object() : QJsonObject{};
    }

    bool checkAuth(const QString &authHeader) const {
        if (m_token.isEmpty()) return true;
        QString provided;
        if (authHeader.startsWith(QStringLiteral("Bearer "), Qt::CaseInsensitive)) {
            provided = authHeader.mid(7).trimmed();
        } else {
            return false;
        }
        return constantTimeEq(provided.toUtf8(), m_token.toUtf8());
    }

    void attachSocket(QTcpSocket *sock) {
        auto state = std::make_shared<PendingRequest>();
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        connect(sock, &QTcpSocket::readyRead, this, [this, sock = QPointer<QTcpSocket>(sock), state]() {
            if (!sock) return;
            state->buffer.append(sock->readAll());
            if (state->buffer.size() > 8 * 1024 * 1024) {
                sendError(sock, QStringLiteral("request too large"), "413 Payload Too Large");
                return;
            }
            if (!state->headersParsed) {
                const int idx = state->buffer.indexOf("\r\n\r\n");
                if (idx < 0) return;
                state->headersParsed = true;
                state->headerEnd = idx + 4;
                const QByteArray hdrBlock = state->buffer.left(idx);
                const QList<QByteArray> lines = hdrBlock.split('\n');
                if (lines.isEmpty()) {
                    sendError(sock, QStringLiteral("empty request"));
                    return;
                }
                const QList<QByteArray> reqParts = lines[0].trimmed().split(' ');
                if (reqParts.size() < 2) {
                    sendError(sock, QStringLiteral("malformed request line"));
                    return;
                }
                state->method = QString::fromUtf8(reqParts[0]).toUpper();
                state->rawTarget = QString::fromUtf8(reqParts[1]);
                const int qIdx = state->rawTarget.indexOf(QLatin1Char('?'));
                if (qIdx >= 0) {
                    state->route = state->rawTarget.left(qIdx);
                    state->query = state->rawTarget.mid(qIdx + 1);
                } else {
                    state->route = state->rawTarget;
                }
                for (int i = 1; i < lines.size(); ++i) {
                    const QByteArray line = lines[i].trimmed();
                    const int colon = line.indexOf(':');
                    if (colon <= 0) continue;
                    const QByteArray k = line.left(colon).trimmed().toLower();
                    const QByteArray v = line.mid(colon + 1).trimmed();
                    if (k == "content-length") {
                        state->contentLength = v.toInt();
                    } else if (k == "authorization") {
                        state->authHeader = QString::fromUtf8(v);
                    }
                }
            }
            if (state->buffer.size() < state->headerEnd + state->contentLength) {
                return;
            }
            const QByteArray body = state->buffer.mid(state->headerEnd, state->contentLength);
            dispatch(sock, state->method, state->route, state->query, state->authHeader, body);
        });
    }

    QwaveTabRecord *activeTabRecord() const {
        if (!m_cb.tabs || !m_cb.tabRecords) return nullptr;
        QWidget *cur = m_cb.tabs->currentWidget();
        for (auto &rec : *m_cb.tabRecords) {
            if (rec.view == cur) return &rec;
        }
        return m_cb.tabRecords->empty() ? nullptr : &m_cb.tabRecords->front();
    }

    QwaveTabRecord *resolveTabRecord(const QJsonObject &body) const {
        if (!m_cb.tabRecords || m_cb.tabRecords->empty()) return nullptr;
        if (body.contains(QStringLiteral("tab_id"))) {
            const int tid = body.value(QStringLiteral("tab_id")).toInt(-1);
            for (auto &rec : *m_cb.tabRecords) {
                if (rec.tabId == tid && rec.view) return &rec;
            }
        }
        if (body.contains(QStringLiteral("index")) && m_cb.tabs) {
            const int idx = body.value(QStringLiteral("index")).toInt(-1);
            if (idx >= 0 && idx < m_cb.tabs->count()) {
                QWidget *w = m_cb.tabs->widget(idx);
                for (auto &rec : *m_cb.tabRecords) {
                    if (rec.view == w) return &rec;
                }
            }
        }
        return activeTabRecord();
    }

    QJsonArray buildTabsArray() const {
        QJsonArray arr;
        if (!m_cb.tabs || !m_cb.tabRecords) return arr;
        QWidget *cur = m_cb.tabs->currentWidget();
        for (int i = 0; i < m_cb.tabs->count(); ++i) {
            QWidget *w = m_cb.tabs->widget(i);
            for (const auto &rec : *m_cb.tabRecords) {
                if (rec.view != w || !rec.view) continue;
                QJsonObject t;
                t.insert(QStringLiteral("tab_id"), rec.tabId);
                t.insert(QStringLiteral("index"), i);
                t.insert(QStringLiteral("active"), w == cur);
                t.insert(QStringLiteral("title"), rec.view->title());
                t.insert(QStringLiteral("url"), rec.view->url().toString());
                t.insert(QStringLiteral("loading"), rec.loading);
                t.insert(QStringLiteral("progress_pct"), rec.loadProgress);
                t.insert(QStringLiteral("can_go_back"), rec.view->history()->canGoBack());
                t.insert(QStringLiteral("can_go_forward"), rec.view->history()->canGoForward());
                t.insert(QStringLiteral("muted"), rec.view->page()->isAudioMuted());
                t.insert(QStringLiteral("zoom_pct"), static_cast<int>(qRound(rec.view->zoomFactor() * 100)));
                arr.append(t);
                break;
            }
        }
        return arr;
    }

    QJsonObject buildStateObject() const {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("pid"), static_cast<qint64>(QCoreApplication::applicationPid()));
        obj.insert(QStringLiteral("qt_version"), QString::fromLatin1(qVersion()));
        obj.insert(QStringLiteral("gpu_mode"), m_cb.gpuMode);
        obj.insert(QStringLiteral("chromium_flags"), QString::fromUtf8(qgetenv("QTWEBENGINE_CHROMIUM_FLAGS")));
        obj.insert(QStringLiteral("studio_url"), m_cb.studioBaseUrl);
        obj.insert(QStringLiteral("cdp_port"), m_cb.cdpPort);
        if (m_cb.window) {
            obj.insert(QStringLiteral("window_w"), m_cb.window->width());
            obj.insert(QStringLiteral("window_h"), m_cb.window->height());
            obj.insert(QStringLiteral("fullscreen"), m_cb.window->isFullScreen());
            if (QScreen *scr = m_cb.window->screen()) {
                obj.insert(QStringLiteral("screen_w"), scr->geometry().width());
                obj.insert(QStringLiteral("screen_h"), scr->geometry().height());
            }
        }
        if (m_cb.navBar) {
            obj.insert(QStringLiteral("chrome_visible"), m_cb.navBar->isVisible());
        }
        if (auto *active = activeTabRecord(); active && active->view) {
            obj.insert(QStringLiteral("active_tab_id"), active->tabId);
            obj.insert(QStringLiteral("active_url"), active->view->url().toString());
            obj.insert(QStringLiteral("active_title"), active->view->title());
            obj.insert(QStringLiteral("viewport_w"), active->view->width());
            obj.insert(QStringLiteral("viewport_h"), active->view->height());
            obj.insert(QStringLiteral("zoom_pct"), static_cast<int>(qRound(active->view->zoomFactor() * 100)));
            obj.insert(QStringLiteral("loading"), active->loading);
            obj.insert(QStringLiteral("console_count"), static_cast<int>(active->consoleLogs.size()));
        }
        obj.insert(QStringLiteral("tabs"), buildTabsArray());
        obj.insert(QStringLiteral("downloads_count"), m_cb.downloads ? static_cast<int>(m_cb.downloads->size()) : 0);
        return obj;
    }

    static QWidget *inputTargetForView(QWebEngineView *view) {
        if (!view) return nullptr;
        if (QWidget *fp = view->focusProxy()) return fp;
        return view;
    }

    static Qt::Key parseKeyName(const QString &name, QString &textOut) {
        const QString low = name.trimmed().toLower();
        textOut.clear();
        if (low == QStringLiteral("enter") || low == QStringLiteral("return")) { textOut = QStringLiteral("\r"); return Qt::Key_Return; }
        if (low == QStringLiteral("escape") || low == QStringLiteral("esc")) return Qt::Key_Escape;
        if (low == QStringLiteral("tab")) { textOut = QStringLiteral("\t"); return Qt::Key_Tab; }
        if (low == QStringLiteral("backspace")) return Qt::Key_Backspace;
        if (low == QStringLiteral("delete") || low == QStringLiteral("del")) return Qt::Key_Delete;
        if (low == QStringLiteral("space") || low == QStringLiteral(" ")) { textOut = QStringLiteral(" "); return Qt::Key_Space; }
        if (low == QStringLiteral("arrowup") || low == QStringLiteral("up")) return Qt::Key_Up;
        if (low == QStringLiteral("arrowdown") || low == QStringLiteral("down")) return Qt::Key_Down;
        if (low == QStringLiteral("arrowleft") || low == QStringLiteral("left")) return Qt::Key_Left;
        if (low == QStringLiteral("arrowright") || low == QStringLiteral("right")) return Qt::Key_Right;
        if (low == QStringLiteral("pageup") || low == QStringLiteral("pgup")) return Qt::Key_PageUp;
        if (low == QStringLiteral("pagedown") || low == QStringLiteral("pgdn")) return Qt::Key_PageDown;
        if (low == QStringLiteral("home")) return Qt::Key_Home;
        if (low == QStringLiteral("end")) return Qt::Key_End;
        if (low == QStringLiteral("f1")) return Qt::Key_F1;
        if (low == QStringLiteral("f2")) return Qt::Key_F2;
        if (low == QStringLiteral("f3")) return Qt::Key_F3;
        if (low == QStringLiteral("f4")) return Qt::Key_F4;
        if (low == QStringLiteral("f5")) return Qt::Key_F5;
        if (low == QStringLiteral("f6")) return Qt::Key_F6;
        if (low == QStringLiteral("f7")) return Qt::Key_F7;
        if (low == QStringLiteral("f8")) return Qt::Key_F8;
        if (low == QStringLiteral("f9")) return Qt::Key_F9;
        if (low == QStringLiteral("f10")) return Qt::Key_F10;
        if (low == QStringLiteral("f11")) return Qt::Key_F11;
        if (low == QStringLiteral("f12")) return Qt::Key_F12;
        if (name.size() == 1) {
            const QChar ch = name[0];
            textOut = name;
            return static_cast<Qt::Key>(ch.toUpper().unicode());
        }
        return Qt::Key_unknown;
    }

    static void sendNativeMouseClick(QWebEngineView *view, int x, int y, Qt::MouseButton btn, bool dbl) {
        QWidget *target = inputTargetForView(view);
        if (!target) return;
        const QPointF pt(x, y);
        const QPointF globalPt = target->mapToGlobal(QPoint(x, y));
        QMouseEvent moveEv(QEvent::MouseMove, pt, globalPt, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &moveEv);
        QMouseEvent pressEv(QEvent::MouseButtonPress, pt, globalPt, btn, btn, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &pressEv);
        QMouseEvent relEv(QEvent::MouseButtonRelease, pt, globalPt, btn, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(target, &relEv);
        if (dbl) {
            QMouseEvent dblEv(QEvent::MouseButtonDblClick, pt, globalPt, btn, btn, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &dblEv);
            QMouseEvent relEv2(QEvent::MouseButtonRelease, pt, globalPt, btn, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &relEv2);
        }
    }

    static void sendNativeKey(QWidget *target, Qt::Key key, Qt::KeyboardModifiers mods, const QString &text) {
        if (!target) return;
        QKeyEvent press(QEvent::KeyPress, key, mods, text);
        QKeyEvent release(QEvent::KeyRelease, key, mods, text);
        QCoreApplication::sendEvent(target, &press);
        QCoreApplication::sendEvent(target, &release);
    }

    static QString domSnapshotScript(bool includeHtml, int maxTextChars, int maxMarks, bool showOverlay) {
        return QStringLiteral(R"JS(
(function(includeHtml, maxTextChars, maxMarks, showOverlay) {
  const existing = document.getElementById('__qwave_som_overlay');
  if (existing) existing.remove();

  const sel = 'a[href], button, input, textarea, select, [role="button"], [role="link"], [role="tab"], [role="menuitem"], [contenteditable="true"], summary, video, audio, [onclick]';
  const nodes = Array.from(document.querySelectorAll(sel));
  const vw = window.innerWidth || 0;
  const vh = window.innerHeight || 0;
  const marks = [];
  let overlay = null;
  if (showOverlay) {
    overlay = document.createElement('div');
    overlay.id = '__qwave_som_overlay';
    overlay.style.cssText = 'position:fixed;inset:0;pointer-events:none;z-index:2147483647;';
    document.documentElement.appendChild(overlay);
  }

  let nextId = 1;
  for (const el of nodes) {
    if (marks.length >= maxMarks) break;
    const rect = el.getBoundingClientRect();
    if (rect.width < 4 || rect.height < 4) continue;
    if (rect.bottom < 0 || rect.right < 0 || rect.top > vh || rect.left > vw) continue;
    const st = window.getComputedStyle(el);
    if (st.visibility === 'hidden' || st.display === 'none' || st.opacity === '0') continue;
    const id = nextId++;
    el.setAttribute('data-qwave-mark-id', String(id));
    const rx = Math.round(rect.left);
    const ry = Math.round(rect.top);
    const rw = Math.round(rect.width);
    const rh = Math.round(rect.height);
    const label = (el.innerText || el.getAttribute('aria-label') || el.getAttribute('title') || el.placeholder || el.value || '').trim().replace(/\s+/g, ' ').slice(0, 120);
    marks.push({
      id: id,
      tag: el.tagName.toLowerCase(),
      role: el.getAttribute('role') || '',
      type: el.getAttribute('type') || '',
      label: label,
      href: el.getAttribute('href') || '',
      x: rx,
      y: ry,
      w: rw,
      h: rh,
      cx: rx + Math.trunc(rw / 2),
      cy: ry + Math.trunc(rh / 2)
    });
    if (overlay) {
      const box = document.createElement('div');
      box.style.cssText = 'position:fixed;left:' + rx + 'px;top:' + ry + 'px;width:' + rw + 'px;height:' + rh + 'px;border:2px solid #00f0ff;box-sizing:border-box;pointer-events:none;';
      const badge = document.createElement('span');
      badge.textContent = String(id);
      badge.style.cssText = 'position:absolute;left:-2px;top:-16px;background:#02080d;color:#00f0ff;border:1px solid #00f0ff;font:700 11px/13px monospace;padding:0 4px;border-radius:3px;';
      box.appendChild(badge);
      overlay.appendChild(box);
    }
  }

  const headings = Array.from(document.querySelectorAll('h1,h2,h3,h4')).slice(0, 60).map(h => ({
    tag: h.tagName.toLowerCase(),
    text: (h.innerText || '').trim().slice(0, 160)
  }));
  const media = Array.from(document.querySelectorAll('video,audio')).map((m, idx) => ({
    index: idx,
    tag: m.tagName.toLowerCase(),
    src: m.currentSrc || m.getAttribute('src') || '',
    paused: m.paused,
    ended: m.ended,
    muted: m.muted,
    ready_state: m.readyState,
    current_ms: Math.round((m.currentTime || 0) * 1000),
    duration_ms: Number.isFinite(m.duration) ? Math.round(m.duration * 1000) : 0,
    video_w: m.videoWidth || 0,
    video_h: m.videoHeight || 0
  }));

  const bodyText = ((document.body && document.body.innerText) || '').slice(0, maxTextChars);
  const out = {
    ok: true,
    url: window.location.href,
    title: document.title || '',
    viewport_w: vw,
    viewport_h: vh,
    scroll_x: Math.round(window.scrollX || 0),
    scroll_y: Math.round(window.scrollY || 0),
    scroll_h: Math.round((document.documentElement && document.documentElement.scrollHeight) || 0),
    headings: headings,
    media: media,
    marks_count: marks.length,
    marks: marks,
    text: bodyText
  };
  if (includeHtml) {
    out.html = (document.documentElement ? document.documentElement.outerHTML : '').slice(0, 200000);
  }
  return out;
})(%1, %2, %3, %4);
)JS")
            .arg(includeHtml ? QStringLiteral("true") : QStringLiteral("false"))
            .arg(maxTextChars)
            .arg(maxMarks)
            .arg(showOverlay ? QStringLiteral("true") : QStringLiteral("false"));
    }

    void dispatch(QPointer<QTcpSocket> sock,
                  const QString &method,
                  const QString &route,
                  const QString &query,
                  const QString &authHeader,
                  const QByteArray &rawBody) {
        if (route != QStringLiteral("/api/agent/health") && !checkAuth(authHeader)) {
            sendError(sock, QStringLiteral("unauthorized"), "401 Unauthorized");
            return;
        }

        const QJsonObject body = parseJsonBody(rawBody);
        const QUrlQuery uq(query);

        if (method == QStringLiteral("GET") && route == QStringLiteral("/api/agent/health")) {
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("service"), QStringLiteral("qwave-qt-control"));
            out.insert(QStringLiteral("pid"), static_cast<qint64>(QCoreApplication::applicationPid()));
            out.insert(QStringLiteral("qt_version"), QString::fromLatin1(qVersion()));
            out.insert(QStringLiteral("gpu_mode"), m_cb.gpuMode);
            out.insert(QStringLiteral("cdp_port"), m_cb.cdpPort);
            if (m_cb.window) {
                out.insert(QStringLiteral("window_w"), m_cb.window->width());
                out.insert(QStringLiteral("window_h"), m_cb.window->height());
                if (QScreen *scr = m_cb.window->screen()) {
                    out.insert(QStringLiteral("screen_w"), scr->geometry().width());
                    out.insert(QStringLiteral("screen_h"), scr->geometry().height());
                }
            }
            out.insert(QStringLiteral("tab_count"), m_cb.tabs ? m_cb.tabs->count() : 0);
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("GET") && route == QStringLiteral("/api/agent/state")) {
            sendJson(sock, buildStateObject());
            return;
        }

        if (method == QStringLiteral("GET") && route == QStringLiteral("/api/agent/tabs")) {
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("tabs"), buildTabsArray());
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/tabs/new")) {
            const QString rawTarget = body.value(QStringLiteral("path")).toString().isEmpty()
                ? body.value(QStringLiteral("url")).toString()
                : body.value(QStringLiteral("path")).toString();
            const bool activate = body.value(QStringLiteral("activate")).toBool(true);
            const QUrl targetUrl = rawTarget.trimmed().isEmpty()
                ? QUrl(m_cb.studioBaseUrl + QStringLiteral("/view"))
                : m_cb.resolveInput(rawTarget);
            const int newId = m_cb.createTab ? m_cb.createTab(targetUrl, activate) : -1;
            QJsonObject out;
            out.insert(QStringLiteral("ok"), newId > 0);
            out.insert(QStringLiteral("tab_id"), newId);
            out.insert(QStringLiteral("url"), targetUrl.toString());
            out.insert(QStringLiteral("tabs"), buildTabsArray());
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/tabs/select")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view || !m_cb.tabs) {
                sendError(sock, QStringLiteral("tab not found"), "404 Not Found");
                return;
            }
            const int idx = m_cb.tabs->indexOf(rec->view);
            if (idx >= 0) {
                m_cb.tabs->setCurrentIndex(idx);
                if (m_cb.syncAddressBar) m_cb.syncAddressBar();
            }
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("tab_id"), rec->tabId);
            out.insert(QStringLiteral("index"), idx);
            out.insert(QStringLiteral("url"), rec->view->url().toString());
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/tabs/close")) {
            auto *rec = resolveTabRecord(body);
            if (!rec) {
                sendError(sock, QStringLiteral("tab not found"), "404 Not Found");
                return;
            }
            const int tid = rec->tabId;
            const bool closed = m_cb.closeTabById ? m_cb.closeTabById(tid) : false;
            QJsonObject out;
            out.insert(QStringLiteral("ok"), closed);
            out.insert(QStringLiteral("closed_tab_id"), tid);
            out.insert(QStringLiteral("tabs"), buildTabsArray());
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/navigate")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString rawTarget = body.value(QStringLiteral("path")).toString().isEmpty()
                ? body.value(QStringLiteral("url")).toString()
                : body.value(QStringLiteral("path")).toString();
            if (rawTarget.trimmed().isEmpty()) {
                sendError(sock, QStringLiteral("missing url or path"));
                return;
            }
            const QUrl targetUrl = m_cb.resolveInput(rawTarget);
            const int waitMs = qBound(0, body.value(QStringLiteral("wait_ms")).toInt(3500), 30000);
            QPointer<QWebEngineView> view = rec->view;
            const int tabId = rec->tabId;

            if (waitMs == 0) {
                view->setUrl(targetUrl);
                if (m_cb.syncAddressBar) m_cb.syncAddressBar();
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("tab_id"), tabId);
                out.insert(QStringLiteral("url"), targetUrl.toString());
                sendJson(sock, out);
                return;
            }

            auto replied = std::make_shared<bool>(false);
            auto conn = std::make_shared<QMetaObject::Connection>();
            auto finish = [sock, view, tabId, targetUrl, replied, conn, this](bool timedOut, bool loadOk) {
                if (*replied) return;
                *replied = true;
                QObject::disconnect(*conn);
                if (m_cb.syncAddressBar) m_cb.syncAddressBar();
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("tab_id"), tabId);
                out.insert(QStringLiteral("requested_url"), targetUrl.toString());
                out.insert(QStringLiteral("url"), view ? view->url().toString() : targetUrl.toString());
                out.insert(QStringLiteral("title"), view ? view->title() : QString());
                out.insert(QStringLiteral("loaded"), !timedOut && loadOk);
                out.insert(QStringLiteral("timed_out"), timedOut);
                sendJson(sock, out);
            };
            *conn = connect(view, &QWebEngineView::loadFinished, this, [finish](bool ok) {
                QTimer::singleShot(120, [finish, ok]() { finish(false, ok); });
            });
            QTimer::singleShot(waitMs, this, [finish]() { finish(true, false); });
            view->setUrl(targetUrl);
            return;
        }

        if (method == QStringLiteral("POST") &&
            (route == QStringLiteral("/api/agent/back") ||
             route == QStringLiteral("/api/agent/forward") ||
             route == QStringLiteral("/api/agent/reload") ||
             route == QStringLiteral("/api/agent/stop"))) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            if (route.endsWith(QStringLiteral("/back"))) rec->view->back();
            else if (route.endsWith(QStringLiteral("/forward"))) rec->view->forward();
            else if (route.endsWith(QStringLiteral("/reload"))) rec->view->reload();
            else rec->view->stop();
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("tab_id"), rec->tabId);
            out.insert(QStringLiteral("url"), rec->view->url().toString());
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") &&
            (route == QStringLiteral("/api/agent/viewport") || route == QStringLiteral("/api/agent/ui"))) {
            const QString preset = body.value(QStringLiteral("preset")).toString().toLower();
            int w = body.value(QStringLiteral("width")).toInt(0);
            int h = body.value(QStringLiteral("height")).toInt(0);
            if (preset == QStringLiteral("4k")) { w = 3840; h = 2160; }
            else if (preset == QStringLiteral("portrait-4k")) { w = 2160; h = 3840; }
            else if (preset == QStringLiteral("1440p")) { w = 2560; h = 1440; }
            else if (preset == QStringLiteral("1080p")) { w = 1920; h = 1080; }

            if (m_cb.window) {
                if (body.contains(QStringLiteral("fullscreen"))) {
                    if (body.value(QStringLiteral("fullscreen")).toBool()) {
                        m_cb.window->showFullScreen();
                    } else {
                        m_cb.window->showNormal();
                    }
                }
                if (w >= 320 && h >= 240 && w <= 7680 && h <= 4320) {
                    if (m_cb.window->isFullScreen()) m_cb.window->showNormal();
                    m_cb.window->resize(w, h);
                }
            }
            if (body.contains(QStringLiteral("chrome_visible")) && m_cb.navBar) {
                const bool vis = body.value(QStringLiteral("chrome_visible")).toBool(true);
                m_cb.navBar->setVisible(vis);
                if (!vis && m_cb.bmBar) m_cb.bmBar->setVisible(false);
                if (m_cb.tabs) m_cb.tabs->tabBar()->setVisible(vis);
            }
            if (body.contains(QStringLiteral("bookmarks_visible")) && m_cb.bmBar) {
                m_cb.bmBar->setVisible(body.value(QStringLiteral("bookmarks_visible")).toBool(false));
            }
            if (body.contains(QStringLiteral("zoom_pct"))) {
                const int zp = qBound(25, body.value(QStringLiteral("zoom_pct")).toInt(100), 500);
                if (auto *rec = resolveTabRecord(body); rec && rec->view) {
                    rec->view->setZoomFactor(static_cast<qreal>(zp) / static_cast<qreal>(100));
                }
            }
            QTimer::singleShot(120, this, [this, sock]() {
                sendJson(sock, buildStateObject());
            });
            return;
        }

        if (route == QStringLiteral("/api/agent/screenshot")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString scope = !body.value(QStringLiteral("scope")).toString().isEmpty()
                ? body.value(QStringLiteral("scope")).toString().toLower()
                : uq.queryItemValue(QStringLiteral("scope")).toLower();
            const QString format = !body.value(QStringLiteral("format")).toString().isEmpty()
                ? body.value(QStringLiteral("format")).toString().toLower()
                : uq.queryItemValue(QStringLiteral("format")).toLower();
            const bool annotate = body.value(QStringLiteral("annotate_marks")).toBool(false) ||
                uq.queryItemValue(QStringLiteral("annotate_marks")) == QStringLiteral("1") ||
                uq.queryItemValue(QStringLiteral("annotate_marks")) == QStringLiteral("true");
            const QString savePath = !body.value(QStringLiteral("save_path")).toString().isEmpty()
                ? body.value(QStringLiteral("save_path")).toString()
                : uq.queryItemValue(QStringLiteral("save_path"));
            const QString encoding = !body.value(QStringLiteral("encoding")).toString().isEmpty()
                ? body.value(QStringLiteral("encoding")).toString().toLower()
                : uq.queryItemValue(QStringLiteral("encoding")).toLower();

            QPointer<QWebEngineView> view = rec->view;
            auto captureNow = [this, sock, view, scope, format, savePath, encoding, annotate]() {
                if (!view || !sock) return;
                QWidget *target = (scope == QStringLiteral("window") && m_cb.window)
                    ? static_cast<QWidget *>(m_cb.window)
                    : static_cast<QWidget *>(view.data());
                const QPixmap pix = target->grab();
                if (annotate) {
                    view->page()->runJavaScript(QStringLiteral("var o=document.getElementById('__qwave_som_overlay');if(o)o.remove();"));
                }
                const bool useJpeg = (format == QStringLiteral("jpg") || format == QStringLiteral("jpeg"));
                QByteArray imgBytes;
                QBuffer buf(&imgBytes);
                buf.open(QIODevice::WriteOnly);
                pix.save(&buf, useJpeg ? "JPEG" : "PNG", useJpeg ? 92 : -1);

                if (!savePath.isEmpty()) {
                    QFileInfo fi(savePath);
                    QDir().mkpath(fi.absolutePath());
                    QFile f(savePath);
                    if (f.open(QIODevice::WriteOnly)) {
                        f.write(imgBytes);
                    }
                }
                if (encoding == QStringLiteral("base64")) {
                    QJsonObject out;
                    out.insert(QStringLiteral("ok"), true);
                    out.insert(QStringLiteral("width"), pix.width());
                    out.insert(QStringLiteral("height"), pix.height());
                    out.insert(QStringLiteral("bytes"), static_cast<int>(imgBytes.size()));
                    out.insert(QStringLiteral("mime"), useJpeg ? QStringLiteral("image/jpeg") : QStringLiteral("image/png"));
                    out.insert(QStringLiteral("save_path"), savePath);
                    out.insert(QStringLiteral("data_base64"), QString::fromLatin1(imgBytes.toBase64()));
                    sendJson(sock, out);
                } else {
                    sendRaw(sock, "200 OK", useJpeg ? "image/jpeg" : "image/png", imgBytes);
                }
            };

            if (annotate) {
                view->page()->runJavaScript(domSnapshotScript(false, 512, 200, true), [captureNow](const QVariant &) {
                    QTimer::singleShot(220, captureNow);
                });
            } else {
                captureNow();
            }
            return;
        }

        if (route == QStringLiteral("/api/agent/dom")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const bool includeHtml = body.value(QStringLiteral("include_html")).toBool(false) ||
                uq.queryItemValue(QStringLiteral("include_html")) == QStringLiteral("1");
            const int maxText = qBound(256, body.value(QStringLiteral("max_text_chars")).toInt(16000), 200000);
            const int maxMarks = qBound(1, body.value(QStringLiteral("max_marks")).toInt(200), 500);
            rec->view->page()->runJavaScript(
                domSnapshotScript(includeHtml, maxText, maxMarks, false),
                [sock](const QVariant &v) {
                    const QJsonValue jv = QJsonValue::fromVariant(v);
                    if (jv.isObject()) {
                        sendJson(sock, jv.toObject());
                    } else {
                        sendError(sock, QStringLiteral("failed extracting DOM"), "500 Internal Server Error");
                    }
                }
            );
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/click")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString btnStr = body.value(QStringLiteral("button")).toString(QStringLiteral("left")).toLower();
            Qt::MouseButton btn = Qt::LeftButton;
            if (btnStr == QStringLiteral("right")) btn = Qt::RightButton;
            else if (btnStr == QStringLiteral("middle")) btn = Qt::MiddleButton;
            const bool dbl = body.value(QStringLiteral("double_click")).toBool(false);

            if (body.contains(QStringLiteral("x")) && body.contains(QStringLiteral("y"))) {
                const int x = body.value(QStringLiteral("x")).toInt();
                const int y = body.value(QStringLiteral("y")).toInt();
                sendNativeMouseClick(rec->view, x, y, btn, dbl);
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("method"), QStringLiteral("native_coords"));
                out.insert(QStringLiteral("x"), x);
                out.insert(QStringLiteral("y"), y);
                sendJson(sock, out);
                return;
            }

            QJsonObject spec;
            spec.insert(QStringLiteral("mark_id"), body.value(QStringLiteral("mark_id")).toInt(0));
            spec.insert(QStringLiteral("selector"), body.value(QStringLiteral("selector")).toString());
            spec.insert(QStringLiteral("text"), body.value(QStringLiteral("text")).toString());
            const QString specJson = QString::fromUtf8(QJsonDocument(spec).toJson(QJsonDocument::Compact));
            const QString js = QStringLiteral(R"JS(
(function(spec) {
  let el = null;
  if (spec.mark_id > 0) {
    el = document.querySelector('[data-qwave-mark-id="' + spec.mark_id + '"]');
  }
  if (!el && spec.selector) {
    el = document.querySelector(spec.selector);
  }
  if (!el && spec.text) {
    const needle = spec.text.toLowerCase();
    const candidates = Array.from(document.querySelectorAll('a,button,[role="button"],[role="link"],input[type="submit"],summary,label'));
    for (const c of candidates) {
      const txt = (c.innerText || c.value || c.getAttribute('aria-label') || '').trim().toLowerCase();
      if (txt && txt.includes(needle)) { el = c; break; }
    }
  }
  if (!el) return { ok: false, error: 'element not found' };
  el.scrollIntoView({ behavior: 'instant', block: 'center', inline: 'center' });
  const r = el.getBoundingClientRect();
  return {
    ok: true,
    tag: el.tagName.toLowerCase(),
    text: (el.innerText || el.value || el.getAttribute('aria-label') || '').trim().slice(0, 120),
    cx: Math.round(r.left + r.width / 2),
    cy: Math.round(r.top + r.height / 2)
  };
})(%1);
)JS").arg(specJson);
            QPointer<QWebEngineView> view = rec->view;
            view->page()->runJavaScript(js, [sock, view, btn, dbl](const QVariant &v) {
                const QJsonObject res = QJsonValue::fromVariant(v).toObject();
                if (!res.value(QStringLiteral("ok")).toBool() || !view) {
                    sendError(sock, res.value(QStringLiteral("error")).toString(QStringLiteral("click target not found")), "404 Not Found");
                    return;
                }
                const int cx = res.value(QStringLiteral("cx")).toInt();
                const int cy = res.value(QStringLiteral("cy")).toInt();
                sendNativeMouseClick(view, cx, cy, btn, dbl);
                sendJson(sock, res);
            });
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/move")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const int x = body.value(QStringLiteral("x")).toInt();
            const int y = body.value(QStringLiteral("y")).toInt();
            QWidget *target = inputTargetForView(rec->view);
            const QPointF pt(x, y);
            const QPointF gpt = target->mapToGlobal(QPoint(x, y));
            QMouseEvent ev(QEvent::MouseMove, pt, gpt, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &ev);
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("x"), x);
            out.insert(QStringLiteral("y"), y);
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/type")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString text = body.value(QStringLiteral("text")).toString();
            const bool clearFirst = body.value(QStringLiteral("clear")).toBool(false);
            const bool submit = body.value(QStringLiteral("submit")).toBool(false);
            const bool nativeKeys = body.value(QStringLiteral("native_keys")).toBool(false);
            const int markId = body.value(QStringLiteral("mark_id")).toInt(0);
            const QString selector = body.value(QStringLiteral("selector")).toString();

            if (nativeKeys && markId == 0 && selector.isEmpty()) {
                QWidget *target = inputTargetForView(rec->view);
                for (const QChar ch : text) {
                    sendNativeKey(target, static_cast<Qt::Key>(ch.toUpper().unicode()), Qt::NoModifier, QString(ch));
                }
                if (submit) {
                    sendNativeKey(target, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
                }
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("typed_chars"), static_cast<int>(text.size()));
                sendJson(sock, out);
                return;
            }

            QJsonObject spec;
            spec.insert(QStringLiteral("mark_id"), markId);
            spec.insert(QStringLiteral("selector"), selector);
            spec.insert(QStringLiteral("text"), text);
            spec.insert(QStringLiteral("clear"), clearFirst);
            spec.insert(QStringLiteral("submit"), submit);
            const QString specJson = QString::fromUtf8(QJsonDocument(spec).toJson(QJsonDocument::Compact));
            const QString js = QStringLiteral(R"JS(
(function(spec) {
  let el = null;
  if (spec.mark_id > 0) el = document.querySelector('[data-qwave-mark-id="' + spec.mark_id + '"]');
  if (!el && spec.selector) el = document.querySelector(spec.selector);
  if (!el) el = document.activeElement;
  if (!el) return { ok: false, error: 'no target element to type into' };
  el.scrollIntoView({ behavior: 'instant', block: 'center' });
  el.focus();
  const isEditable = el.isContentEditable;
  if (isEditable) {
    if (spec.clear) el.textContent = '';
    el.textContent = (el.textContent || '') + spec.text;
    el.dispatchEvent(new Event('input', { bubbles: true }));
    el.dispatchEvent(new Event('change', { bubbles: true }));
  } else if ('value' in el) {
    const proto = el.tagName === 'TEXTAREA' ? window.HTMLTextAreaElement.prototype : window.HTMLInputElement.prototype;
    const desc = Object.getOwnPropertyDescriptor(proto, 'value');
    const nextVal = spec.clear ? spec.text : ((el.value || '') + spec.text);
    if (desc && desc.set) desc.set.call(el, nextVal);
    else el.value = nextVal;
    el.dispatchEvent(new Event('input', { bubbles: true }));
    el.dispatchEvent(new Event('change', { bubbles: true }));
  }
  if (spec.submit) {
    if (el.form && typeof el.form.requestSubmit === 'function') el.form.requestSubmit();
    else el.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', code: 'Enter', bubbles: true }));
  }
  return { ok: true, tag: el.tagName.toLowerCase(), typed_chars: spec.text.length };
})(%1);
)JS").arg(specJson);
            rec->view->page()->runJavaScript(js, [sock](const QVariant &v) {
                const QJsonObject res = QJsonValue::fromVariant(v).toObject();
                sendJson(sock, res, res.value(QStringLiteral("ok")).toBool() ? "200 OK" : "404 Not Found");
            });
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/key")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            QString keySpec = body.value(QStringLiteral("key")).toString().trimmed();
            Qt::KeyboardModifiers mods = Qt::NoModifier;
            for (const QJsonValue &mv : body.value(QStringLiteral("modifiers")).toArray()) {
                const QString m = mv.toString().toLower();
                if (m == QStringLiteral("ctrl") || m == QStringLiteral("control")) mods |= Qt::ControlModifier;
                else if (m == QStringLiteral("shift")) mods |= Qt::ShiftModifier;
                else if (m == QStringLiteral("alt")) mods |= Qt::AltModifier;
                else if (m == QStringLiteral("meta") || m == QStringLiteral("super")) mods |= Qt::MetaModifier;
            }
            // Also parse "Ctrl+Shift+R" style strings
            if (keySpec.contains(QLatin1Char('+')) && keySpec.size() > 1) {
                const QStringList parts = keySpec.split(QLatin1Char('+'));
                keySpec = parts.last();
                for (int i = 0; i < parts.size() - 1; ++i) {
                    const QString m = parts[i].trimmed().toLower();
                    if (m == QStringLiteral("ctrl") || m == QStringLiteral("control")) mods |= Qt::ControlModifier;
                    else if (m == QStringLiteral("shift")) mods |= Qt::ShiftModifier;
                    else if (m == QStringLiteral("alt")) mods |= Qt::AltModifier;
                    else if (m == QStringLiteral("meta") || m == QStringLiteral("super")) mods |= Qt::MetaModifier;
                }
            }
            QString textOut;
            const Qt::Key qtKey = parseKeyName(keySpec, textOut);
            if (qtKey == Qt::Key_unknown) {
                sendError(sock, QStringLiteral("unknown key: %1").arg(keySpec));
                return;
            }
            if (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
                textOut.clear();
            }
            sendNativeKey(inputTargetForView(rec->view), qtKey, mods, textOut);
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("key"), keySpec);
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/scroll")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString pos = body.value(QStringLiteral("position")).toString().toLower();
            const QString selector = body.value(QStringLiteral("selector")).toString();
            const int dx = body.value(QStringLiteral("dx")).toInt(0);
            const int dy = body.value(QStringLiteral("dy")).toInt(600);
            QString js;
            if (!selector.isEmpty()) {
                QJsonObject s; s.insert(QStringLiteral("s"), selector);
                js = QStringLiteral("(function(d){var e=document.querySelector(d.s);if(e)e.scrollIntoView({behavior:'instant',block:'center'});return {ok:!!e,scroll_x:Math.round(window.scrollX),scroll_y:Math.round(window.scrollY)};})(%1);")
                    .arg(QString::fromUtf8(QJsonDocument(s).toJson(QJsonDocument::Compact)));
            } else if (pos == QStringLiteral("top")) {
                js = QStringLiteral("(function(){window.scrollTo(0,0);return {ok:true,scroll_x:0,scroll_y:0};})();");
            } else if (pos == QStringLiteral("bottom")) {
                js = QStringLiteral("(function(){window.scrollTo(0,document.documentElement.scrollHeight);return {ok:true,scroll_x:Math.round(window.scrollX),scroll_y:Math.round(window.scrollY)};})();");
            } else {
                js = QStringLiteral("(function(){window.scrollBy(%1,%2);return {ok:true,scroll_x:Math.round(window.scrollX),scroll_y:Math.round(window.scrollY)};})();").arg(dx).arg(dy);
            }
            rec->view->page()->runJavaScript(js, [sock](const QVariant &v) {
                sendJson(sock, QJsonValue::fromVariant(v).toObject());
            });
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/eval")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString script = body.value(QStringLiteral("script")).toString();
            if (script.trimmed().isEmpty()) {
                sendError(sock, QStringLiteral("missing script"));
                return;
            }
            rec->view->page()->runJavaScript(script, [sock](const QVariant &v) {
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("result"), QJsonValue::fromVariant(v));
                sendJson(sock, out);
            });
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/wait")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString selector = body.value(QStringLiteral("selector")).toString();
            const QString text = body.value(QStringLiteral("text")).toString();
            const QString urlContains = body.value(QStringLiteral("url_contains")).toString();
            const bool waitLoaded = body.value(QStringLiteral("loaded")).toBool(false);
            const int timeoutMs = qBound(100, body.value(QStringLiteral("timeout_ms")).toInt(5000), 30000);
            const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + timeoutMs;

            QPointer<QWebEngineView> view = rec->view;
            auto timer = new QTimer(this);
            timer->setInterval(120);
            auto inFlight = std::make_shared<bool>(false);
            connect(timer, &QTimer::timeout, this, [sock, view, rec, selector, text, urlContains, waitLoaded, deadline, timer, inFlight]() {
                if (!sock || !view) {
                    timer->stop();
                    timer->deleteLater();
                    return;
                }
                if (QDateTime::currentMSecsSinceEpoch() >= deadline) {
                    timer->stop();
                    timer->deleteLater();
                    QJsonObject out;
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("timed_out"), true);
                    out.insert(QStringLiteral("url"), view->url().toString());
                    sendJson(sock, out, "408 Request Timeout");
                    return;
                }
                if (waitLoaded && rec->loading) return;
                if (!urlContains.isEmpty() && !view->url().toString().contains(urlContains)) return;
                if (selector.isEmpty() && text.isEmpty()) {
                    timer->stop();
                    timer->deleteLater();
                    QJsonObject out;
                    out.insert(QStringLiteral("ok"), true);
                    out.insert(QStringLiteral("url"), view->url().toString());
                    out.insert(QStringLiteral("title"), view->title());
                    sendJson(sock, out);
                    return;
                }
                if (*inFlight) return;
                *inFlight = true;
                QJsonObject s;
                s.insert(QStringLiteral("selector"), selector);
                s.insert(QStringLiteral("text"), text);
                const QString js = QStringLiteral(
                    "(function(s){"
                    "  var okSel = !s.selector || !!document.querySelector(s.selector);"
                    "  var okTxt = !s.text || ((document.body && document.body.innerText) || '').includes(s.text);"
                    "  return okSel && okTxt;"
                    "})(%1);"
                ).arg(QString::fromUtf8(QJsonDocument(s).toJson(QJsonDocument::Compact)));
                view->page()->runJavaScript(js, [sock, view, timer, inFlight](const QVariant &v) {
                    *inFlight = false;
                    if (v.toBool()) {
                        timer->stop();
                        timer->deleteLater();
                        QJsonObject out;
                        out.insert(QStringLiteral("ok"), true);
                        out.insert(QStringLiteral("url"), view ? view->url().toString() : QString());
                        out.insert(QStringLiteral("title"), view ? view->title() : QString());
                        sendJson(sock, out);
                    }
                });
            });
            timer->start();
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/media")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString specJson = QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact));
            const QString js = QStringLiteral(R"JS(
(function(spec) {
  const vids = Array.from(document.querySelectorAll('video'));
  const auds = Array.from(document.querySelectorAll('audio'));
  const els = vids.concat(auds);
  if (els.length === 0) return { ok: false, error: 'no video or audio elements on page', count: 0 };
  const idx = Math.max(0, Math.min((spec.index || 0), els.length - 1));
  const m = els[idx];
  const act = (spec.action || 'status').toLowerCase();
  if (act === 'play') { const p = m.play(); if (p && p.catch) p.catch(() => {}); }
  else if (act === 'pause') { m.pause(); }
  else if (act === 'toggle') { if (m.paused) { const p = m.play(); if (p && p.catch) p.catch(() => {}); } else { m.pause(); } }
  else if (act === 'seek' && typeof spec.seek_ms === 'number') { m.currentTime = Math.max(0, spec.seek_ms) / 1000; }
  else if (act === 'mute') { m.muted = true; }
  else if (act === 'unmute') { m.muted = false; }
  else if (act === 'volume' && typeof spec.volume_pct === 'number') { m.volume = Math.max(0, Math.min(100, spec.volume_pct)) / 100; }
  else if (act === 'rate' && typeof spec.rate_pct === 'number') { m.playbackRate = Math.max(25, Math.min(400, spec.rate_pct)) / 100; }
  else if (act === 'fullscreen' && m.requestFullscreen) { const p = m.requestFullscreen(); if (p && p.catch) p.catch(() => {}); }
  return {
    ok: true,
    count: els.length,
    index: idx,
    tag: m.tagName.toLowerCase(),
    src: m.currentSrc || m.getAttribute('src') || '',
    paused: m.paused,
    ended: m.ended,
    muted: m.muted,
    volume_pct: Math.round((m.volume || 0) * 100),
    rate_pct: Math.round((m.playbackRate || 1) * 100),
    ready_state: m.readyState,
    network_state: m.networkState,
    current_ms: Math.round((m.currentTime || 0) * 1000),
    duration_ms: Number.isFinite(m.duration) ? Math.round(m.duration * 1000) : 0,
    video_w: m.videoWidth || 0,
    video_h: m.videoHeight || 0
  };
})(%1);
)JS").arg(specJson);
            rec->view->page()->runJavaScript(js, [sock](const QVariant &v) {
                sendJson(sock, QJsonValue::fromVariant(v).toObject());
            });
            return;
        }

        if (method == QStringLiteral("POST") && route == QStringLiteral("/api/agent/print-pdf")) {
            auto *rec = resolveTabRecord(body);
            if (!rec || !rec->view) {
                sendError(sock, QStringLiteral("no active tab"));
                return;
            }
            const QString savePath = body.value(QStringLiteral("save_path")).toString(QStringLiteral("/tmp/qwave_export.pdf"));
            const bool landscape = body.value(QStringLiteral("landscape")).toBool(false);
            QPageLayout layout(
                QPageSize(QPageSize::A4),
                landscape ? QPageLayout::Landscape : QPageLayout::Portrait,
                QMarginsF(10, 10, 10, 10),
                QPageLayout::Millimeter
            );
            rec->view->page()->printToPdf([sock, savePath](const QByteArray &pdfBytes) {
                if (pdfBytes.isEmpty()) {
                    sendError(sock, QStringLiteral("printToPdf returned empty output"), "500 Internal Server Error");
                    return;
                }
                if (!savePath.isEmpty()) {
                    QFileInfo fi(savePath);
                    QDir().mkpath(fi.absolutePath());
                    QFile f(savePath);
                    if (f.open(QIODevice::WriteOnly)) {
                        f.write(pdfBytes);
                    }
                }
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("save_path"), savePath);
                out.insert(QStringLiteral("bytes"), static_cast<int>(pdfBytes.size()));
                sendJson(sock, out);
            }, layout);
            return;
        }

        if (route == QStringLiteral("/api/agent/clipboard")) {
            if (method == QStringLiteral("POST")) {
                const QString txt = body.value(QStringLiteral("text")).toString();
                QApplication::clipboard()->setText(txt, QClipboard::Clipboard);
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("chars"), static_cast<int>(txt.size()));
                sendJson(sock, out);
            } else {
                QJsonObject out;
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("text"), QApplication::clipboard()->text(QClipboard::Clipboard));
                sendJson(sock, out);
            }
            return;
        }

        if (method == QStringLiteral("GET") && route == QStringLiteral("/api/agent/console")) {
            auto *rec = activeTabRecord();
            QJsonArray logs;
            if (rec) {
                for (const auto &e : rec->consoleLogs) {
                    QJsonObject row;
                    row.insert(QStringLiteral("ts_ms"), e.tsMs);
                    row.insert(QStringLiteral("level"), e.level);
                    row.insert(QStringLiteral("message"), e.message);
                    row.insert(QStringLiteral("source"), e.sourceId);
                    row.insert(QStringLiteral("line"), e.lineNumber);
                    logs.append(row);
                }
                if (uq.queryItemValue(QStringLiteral("clear")) == QStringLiteral("1")) {
                    rec->consoleLogs.clear();
                }
            }
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("logs"), logs);
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("GET") && route == QStringLiteral("/api/agent/downloads")) {
            QJsonArray arr;
            if (m_cb.downloads) {
                for (const auto &d : *m_cb.downloads) {
                    QJsonObject row;
                    row.insert(QStringLiteral("id"), d.id);
                    row.insert(QStringLiteral("url"), d.url);
                    row.insert(QStringLiteral("file_path"), d.filePath);
                    row.insert(QStringLiteral("state"), d.state);
                    row.insert(QStringLiteral("received_bytes"), d.receivedBytes);
                    row.insert(QStringLiteral("total_bytes"), d.totalBytes);
                    row.insert(QStringLiteral("started_at_ms"), d.startedAtMs);
                    arr.append(row);
                }
            }
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("downloads"), arr);
            sendJson(sock, out);
            return;
        }

        if (method == QStringLiteral("GET") && route == QStringLiteral("/api/agent/egress")) {
            const QString host = uq.queryItemValue(QStringLiteral("host")).trimmed();
            const QByteArray utf8 = host.toUtf8();
            const bool permitted = qw_egress_permits(utf8.constData());
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("host"), host);
            out.insert(QStringLiteral("permitted"), permitted);
            sendJson(sock, out);
            return;
        }

        sendError(sock, QStringLiteral("unknown agent route: %1 %2").arg(method, route), "404 Not Found");
    }

    QwaveAgentCallbacks m_cb;
    QString m_token;
    QTcpServer *m_server = nullptr;
};
