#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QImage>
#include <QPointer>
#include <QTcpServer>
#include <functional>
#include <optional>

namespace mynd::mcp {

// What a tool returns: MCP "content" items (text and/or images) and an error flag.
struct ToolResult {
    QJsonArray content;
    bool isError = false;
    static ToolResult text(const QString& t);
    static ToolResult error(const QString& t);
    ToolResult& addText(const QString& t);
    ToolResult& addImage(const QImage& img);       // PNG, base64
};

struct Tool {
    QString name, description;
    QJsonObject inputSchema;                        // JSON Schema of the arguments (type: object)
    bool readOnly = false;                          // tells the AI client the tool changes nothing
    std::function<ToolResult(const QJsonObject& args)> handler;
};

// Model Context Protocol server (JSON-RPC 2.0). The protocol part works without any socket (handleMessage); the transport is the
// "Streamable HTTP" one, restricted to this computer: it listens on 127.0.0.1 only, checks Host/Origin (DNS-rebinding protection) and
// requires a bearer token. Tool handlers run on the thread of the server (the GUI thread), one request at a time.
class Server : public QObject {
    Q_OBJECT
public:
    explicit Server(QObject* parent = nullptr);
    void setServerInfo(const QString& name, const QString& version, const QString& instructions);
    void addTool(Tool t);
    const QVector<Tool>& tools() const { return m_tools; }

    // Handles one JSON-RPC message (an object; arrays are split by the transport). Returns the response, or nothing for notifications.
    std::optional<QJsonObject> handleMessage(const QJsonObject& msg);

    bool listen(quint16 port, const QString& token, QString* error = nullptr);   // port 0 = pick a free one
    void close();
    bool isListening() const { return m_tcp && m_tcp->isListening(); }
    quint16 port() const { return m_tcp ? m_tcp->serverPort() : 0; }

private:
    void onConnection();
    QJsonObject callTool(const QJsonObject& params, bool* known);
    QString m_name = "mcp", m_version = "0", m_instructions, m_token;
    QVector<Tool> m_tools;
    QPointer<QTcpServer> m_tcp;
};

}  // namespace mynd::mcp
