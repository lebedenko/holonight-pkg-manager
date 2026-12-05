#pragma once

// arch-news-matching (DESIGN 11.1): a scripted HTTP/1.1 server on 127.0.0.1 for the news fetcher tests. Each
// connection serves one request with the next scripted response (the last one repeats) and records the request.
#include <QByteArray>
#include <QDateTime>
#include <QHostAddress>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace holonight_news_testing {

struct ScriptedResponse {
  int status = 200;
  QByteArray reason = "OK";
  std::vector<std::pair<QByteArray, QByteArray>> headers;
  QByteArray body;
  bool chunked = false;              // send the body in 64 KiB chunks without Content-Length
  bool stall = false;                // accept the request and never answer
  bool stall_after_headers = false;  // send the response head and leave the body pending
  bool content_length = true;        // send Content-Length (ignored when chunked)
};

struct RecordedRequest {
  QByteArray method;
  QByteArray target;
  QMap<QByteArray, QByteArray> headers;  // lower-cased names
  qint64 received_at_ms = 0;             // wall time the request head was complete (external-sources-aur F-10)
};

inline ScriptedResponse ok(QByteArray body, std::vector<std::pair<QByteArray, QByteArray>> headers = {}) {
  return {.status = 200, .reason = "OK", .headers = std::move(headers), .body = std::move(body)};
}
inline ScriptedResponse status(int code, QByteArray reason,
                               std::vector<std::pair<QByteArray, QByteArray>> headers = {}) {
  return {.status = code, .reason = std::move(reason), .headers = std::move(headers), .body = {}};
}

class LoopbackFeedServer : public QObject {
 public:
  LoopbackFeedServer() {
    server_.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server_, &QTcpServer::newConnection, this, [this] { accept(); });
  }

  void script(std::vector<ScriptedResponse> responses) { script_.assign(responses.begin(), responses.end()); }
  bool releaseStalled(const ScriptedResponse& response) {
    if (!stalled_) {
      return false;
    }
    auto* socket = stalled_.data();
    stalled_.clear();
    sendResponse(socket, response);
    return true;
  }

  [[nodiscard]] QUrl url(const QString& path = QStringLiteral("/feeds/news/")) const {
    return {QStringLiteral("http://127.0.0.1:%1%2").arg(server_.serverPort()).arg(path)};
  }
  [[nodiscard]] const std::vector<RecordedRequest>& requests() const { return requests_; }
  [[nodiscard]] bool listening() const { return server_.isListening(); }

 private:
  void accept() {
    while (QTcpSocket* socket = server_.nextPendingConnection()) {
      sockets_.append(socket);
      QObject::connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onData(socket); });
    }
  }

  void onData(QTcpSocket* socket) {
    QByteArray& buffer = buffers_[socket];
    buffer.append(socket->readAll());
    const qsizetype end = buffer.indexOf("\r\n\r\n");
    if (end < 0) {
      return;
    }
    RecordedRequest request;
    request.received_at_ms = QDateTime::currentMSecsSinceEpoch();
    const QList<QByteArray> lines = buffer.left(end).split('\n');
    const QList<QByteArray> start = lines.front().trimmed().split(' ');
    request.method = start.value(0);
    request.target = start.value(1);
    for (qsizetype index = 1; index < lines.size(); ++index) {
      const qsizetype colon = lines[index].indexOf(':');
      if (colon > 0) {
        request.headers.insert(lines[index].left(colon).trimmed().toLower(), lines[index].mid(colon + 1).trimmed());
      }
    }
    requests_.push_back(request);
    buffer.clear();
    respond(socket);
  }

  void respond(QTcpSocket* socket) {
    const ScriptedResponse response = script_.empty() ? status(500, "No script") : script_.front();
    if (script_.size() > 1) {
      script_.pop_front();
    }
    if (response.stall) {
      stalled_ = socket;
      return;
    }
    sendResponse(socket, response);
  }

  static void sendResponse(QTcpSocket* socket, const ScriptedResponse& response) {
    QByteArray head = "HTTP/1.1 " + QByteArray::number(response.status) + " " + response.reason + "\r\n";
    for (const auto& [name, value] : response.headers) {
      head += name + ": " + value + "\r\n";
    }
    head += "Connection: close\r\n";
    if (response.stall_after_headers) {
      socket->write(head + "\r\n");
      return;
    }
    if (response.chunked) {
      head += "Transfer-Encoding: chunked\r\n\r\n";
      socket->write(head);
      constexpr qsizetype kChunk = 64 * 1024;
      for (qsizetype offset = 0; offset < response.body.size(); offset += kChunk) {
        const QByteArray piece = response.body.mid(offset, kChunk);
        socket->write(QByteArray::number(piece.size(), 16) + "\r\n" + piece + "\r\n");
      }
      socket->write("0\r\n\r\n");
    } else {
      if (response.content_length) {
        head += "Content-Length: " + QByteArray::number(response.body.size()) + "\r\n";
      }
      socket->write(head + "\r\n" + response.body);
    }
    socket->disconnectFromHost();
  }

  QTcpServer server_;
  QPointer<QTcpSocket> stalled_;
  std::deque<ScriptedResponse> script_;
  std::vector<RecordedRequest> requests_;
  QList<QPointer<QTcpSocket>> sockets_;
  QMap<QTcpSocket*, QByteArray> buffers_;
};

}  // namespace holonight_news_testing
