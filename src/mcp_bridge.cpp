// myndframe-mcp: a tiny console program for AI apps that start MCP servers as programs and talk to them over stdin/stdout
// (Claude Desktop, for example). It forwards every JSON-RPC line to the MCP server inside the running MyndFrame app
// (Preferences > AI / MCP) and prints the answers. It holds no project data and needs no window.
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTcpSocket>
#include <cstdio>
#include <iostream>
#include <string>

static void out(const QByteArray& line) { std::fwrite(line.constData(), 1, size_t(line.size()), stdout); std::fputc('\n', stdout); std::fflush(stdout); }

static void failure(const QJsonValue& id, const QString& msg) {
    if (id.isUndefined() || id.isNull()) return;                                  // a notification has no answer
    out(QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", -32000}, {"message", msg}}}}).toJson(QJsonDocument::Compact));
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("MyndFrame");
    QCoreApplication::setOrganizationName("MyndFrame");
    QSettings st(QSettings::NativeFormat, QSettings::UserScope, "MyndFrame", "MyndFrame");
    const int port = qEnvironmentVariableIntValue("MYNDFRAME_MCP_PORT") ? qEnvironmentVariableIntValue("MYNDFRAME_MCP_PORT") : st.value("mcp/port", 39281).toInt();
    const QByteArray token = qEnvironmentVariableIsSet("MYNDFRAME_MCP_TOKEN") ? qgetenv("MYNDFRAME_MCP_TOKEN") : st.value("mcp/token").toString().toUtf8();

    std::string line;
    while (std::getline(std::cin, line)) {
        const QByteArray body = QByteArray::fromStdString(line).trimmed();
        if (body.isEmpty()) continue;
        const QJsonObject msg = QJsonDocument::fromJson(body).object();
        const QJsonValue id = msg.contains("id") ? msg.value("id") : QJsonValue(QJsonValue::Undefined);
        QTcpSocket sock;
        sock.connectToHost("127.0.0.1", quint16(port));
        if (!sock.waitForConnected(3000)) { failure(id, "MyndFrame is not running, or its MCP server is switched off (Preferences > AI / MCP)."); continue; }
        QByteArray req = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(port) + "\r\nContent-Type: application/json\r\nAccept: application/json\r\nConnection: close\r\n";
        if (!token.isEmpty()) req += "Authorization: Bearer " + token + "\r\n";
        req += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        sock.write(req);
        QByteArray resp;
        while (sock.state() != QAbstractSocket::UnconnectedState || sock.bytesAvailable()) {
            if (!sock.waitForReadyRead(120000)) break;                          // exports can take a while
            resp += sock.readAll();
        }
        resp += sock.readAll();
        const int he = resp.indexOf("\r\n\r\n");
        const int code = resp.mid(9, 3).toInt();
        if (he < 0) { failure(id, "No answer from MyndFrame."); continue; }
        if (code == 401) { failure(id, "MyndFrame rejected the access token. Open Preferences > AI / MCP in MyndFrame to see the current token."); continue; }
        if (code == 202) continue;
        if (code != 200) { failure(id, QString("MyndFrame answered HTTP %1.").arg(code)); continue; }
        out(resp.mid(he + 4).trimmed());
    }
    return 0;
}
