#include "Mcp/McpServer.h"

#include <QBuffer>
#include <QJsonDocument>
#include <QTcpSocket>
#include <QUrl>

namespace mynd::mcp {

ToolResult ToolResult::text(const QString& t) { ToolResult r; r.addText(t); return r; }
ToolResult ToolResult::error(const QString& t) { ToolResult r; r.addText(t); r.isError = true; return r; }
ToolResult& ToolResult::addText(const QString& t) { content.append(QJsonObject{{"type", "text"}, {"text", t}}); return *this; }
ToolResult& ToolResult::addImage(const QImage& img) {
    QByteArray png; QBuffer b(&png); b.open(QIODevice::WriteOnly); img.save(&b, "PNG");
    content.append(QJsonObject{{"type", "image"}, {"data", QString::fromLatin1(png.toBase64())}, {"mimeType", "image/png"}});
    return *this;
}

static const QStringList kProtocols = {"2025-06-18", "2025-03-26", "2024-11-05"};
static constexpr qint64 kMaxBody = 8 * 1024 * 1024;

Server::Server(QObject* parent) : QObject(parent) {}
void Server::setServerInfo(const QString& n, const QString& v, const QString& i) { m_name = n; m_version = v; m_instructions = i; }
void Server::addTool(Tool t) { m_tools.append(std::move(t)); }

static QJsonObject rpcError(const QJsonValue& id, int code, const QString& msg) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", msg}}}};
}

QJsonObject Server::callTool(const QJsonObject& p, bool* known) {
    const QString name = p.value("name").toString();
    for (const Tool& t : m_tools) {
        if (t.name != name) continue;
        *known = true;
        ToolResult r;
        try { r = t.handler(p.value("arguments").toObject()); }
        catch (const std::exception& e) { r = ToolResult::error(QString("Tool failed: %1").arg(e.what())); }
        return {{"content", r.content}, {"isError", r.isError}};
    }
    *known = false;
    return {};
}

std::optional<QJsonObject> Server::handleMessage(const QJsonObject& msg) {
    const QJsonValue id = msg.value("id");
    const QString method = msg.value("method").toString();
    if (method.isEmpty()) return std::nullopt;                         // a response or junk from the client: nothing to answer
    if (!msg.contains("id")) return std::nullopt;                      // notification (e.g. notifications/initialized)
    auto ok = [&](const QJsonObject& result) { return std::optional<QJsonObject>(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}); };
    if (method == "initialize") {
        const QString want = msg.value("params").toObject().value("protocolVersion").toString();
        QJsonObject r{{"protocolVersion", kProtocols.contains(want) ? want : kProtocols.first()},
                      {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
                      {"serverInfo", QJsonObject{{"name", m_name}, {"version", m_version}}}};
        if (!m_instructions.isEmpty()) r["instructions"] = m_instructions;
        return ok(r);
    }
    if (method == "ping") return ok({});
    if (method == "tools/list") {
        QJsonArray a;
        for (const Tool& t : m_tools) {
            QJsonObject o{{"name", t.name}, {"description", t.description}, {"inputSchema", t.inputSchema},
                          {"annotations", QJsonObject{{"readOnlyHint", t.readOnly}, {"openWorldHint", false}}}};
            a.append(o);
        }
        return ok({{"tools", a}});
    }
    if (method == "tools/call") {
        bool known = false;
        const QJsonObject r = callTool(msg.value("params").toObject(), &known);
        if (!known) return rpcError(id, -32602, "Unknown tool: " + msg.value("params").toObject().value("name").toString());
        return ok(r);
    }
    return rpcError(id, -32601, "Method not found: " + method);
}

bool Server::listen(quint16 port, const QString& token, QString* error) {
    close();
    m_token = token;
    m_tcp = new QTcpServer(this);
    if (!m_tcp->listen(QHostAddress::LocalHost, port)) {
        if (error) *error = m_tcp->errorString();
        delete m_tcp;
        return false;
    }
    connect(m_tcp, &QTcpServer::newConnection, this, &Server::onConnection);
    return true;
}
void Server::close() { if (m_tcp) { m_tcp->close(); m_tcp->deleteLater(); m_tcp = nullptr; } }

static bool localHost(const QString& hostHeader) {
    QString h = hostHeader.trimmed().toLower();
    if (h.startsWith('[')) h = h.mid(1, h.indexOf(']') - 1);
    else if (h.contains(':')) h = h.left(h.indexOf(':'));
    return h == "localhost" || h == "127.0.0.1" || h == "::1";
}
static bool sameSecret(const QByteArray& a, const QByteArray& b) {
    if (a.size() != b.size()) return false;
    unsigned char d = 0;
    for (int i = 0; i < a.size(); ++i) d |= static_cast<unsigned char>(a[i] ^ b[i]);
    return d == 0;
}

void Server::onConnection() {
    while (QTcpSocket* sock = m_tcp ? m_tcp->nextPendingConnection() : nullptr) {
        auto* buf = new QByteArray;
        connect(sock, &QObject::destroyed, [buf] { delete buf; });
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        connect(sock, &QTcpSocket::readyRead, this, [this, sock, buf] {
            buf->append(sock->readAll());
            const int hdrEnd = buf->indexOf("\r\n\r\n");
            if (hdrEnd < 0) { if (buf->size() > 64 * 1024) sock->abort(); return; }
            const QList<QByteArray> lines = buf->left(hdrEnd).split('\n');
            const QList<QByteArray> reqLine = lines.value(0).trimmed().split(' ');
            QHash<QString, QByteArray> h;
            for (int i = 1; i < lines.size(); ++i) {
                const int c = lines[i].indexOf(':');
                if (c > 0) h.insert(QString::fromLatin1(lines[i].left(c)).trimmed().toLower(), lines[i].mid(c + 1).trimmed());
            }
            const qint64 len = h.value("content-length").toLongLong();
            if (len > kMaxBody) { sock->write("HTTP/1.1 413 Payload Too Large\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"); sock->disconnectFromHost(); return; }
            if (buf->size() < hdrEnd + 4 + len) return;                // wait for the rest of the body
            const QByteArray body = buf->mid(hdrEnd + 4, int(len));
            buf->clear();
            auto reply = [sock](int code, const char* text, const QByteArray& payload = {}, const QByteArray& extra = {}) {
                QByteArray r = "HTTP/1.1 " + QByteArray::number(code) + " " + text + "\r\nConnection: close\r\n" + extra;
                if (!payload.isEmpty()) r += "Content-Type: application/json\r\n";
                r += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n\r\n" + payload;
                sock->write(r);
                sock->disconnectFromHost();
            };
            if (!localHost(QString::fromLatin1(h.value("host")))) return reply(403, "Forbidden");
            if (h.contains("origin")) { const QUrl o(QString::fromLatin1(h.value("origin"))); if (!localHost(o.host())) return reply(403, "Forbidden"); }
            if (!m_token.isEmpty()) {
                const QByteArray auth = h.value("authorization");
                if (!auth.startsWith("Bearer ") || !sameSecret(auth.mid(7).trimmed(), m_token.toUtf8()))
                    return reply(401, "Unauthorized", {}, "WWW-Authenticate: Bearer\r\n");
            }
            const QString path = QString::fromLatin1(reqLine.value(1)).section('?', 0, 0);
            if (path != "/mcp") return reply(404, "Not Found");
            if (reqLine.value(0) != "POST") return reply(405, "Method Not Allowed", {}, "Allow: POST\r\n");
            QJsonParseError pe;
            const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
            if (pe.error != QJsonParseError::NoError) return reply(400, "Bad Request", QJsonDocument(rpcError(QJsonValue::Null, -32700, "Parse error")).toJson(QJsonDocument::Compact));
            if (doc.isArray()) {
                QJsonArray out;
                for (const QJsonValue& v : doc.array()) if (auto r = handleMessage(v.toObject())) out.append(*r);
                if (out.isEmpty()) return reply(202, "Accepted");
                return reply(200, "OK", QJsonDocument(out).toJson(QJsonDocument::Compact));
            }
            const auto r = handleMessage(doc.object());
            if (!r) return reply(202, "Accepted");
            reply(200, "OK", QJsonDocument(*r).toJson(QJsonDocument::Compact));
        });
    }
}

}  // namespace mynd::mcp
