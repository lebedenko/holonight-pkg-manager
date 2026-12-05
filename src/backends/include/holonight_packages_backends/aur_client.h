#pragma once

#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_application/request_limiter.h"
#include "holonight_packages_backends/aur_rpc_parser.h"
#include "holonight_packages_backends/url_override.h"

#include <QObject>
#include <QUrl>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_backends {
class HardenedHttpGet;
struct HttpResult;
}  // namespace holonight_packages_backends

namespace holonight_packages_aur {

using holonight_packages_application::TransportAdmission;

// external-sources-aur (DESIGN 5.4).
inline constexpr std::string_view kAurRpcBase = "https://aur.archlinux.org/rpc/v5/";  // REQ-F-044
inline constexpr std::string_view kAurHost = "aur.archlinux.org";
inline constexpr std::string_view kAurOverrideVariable = "HOLONIGHT_PACKAGED_AUR_URL";  // OQ-A4, REQ-F-045
inline constexpr std::chrono::milliseconds kAurInfoTimeout{10'000};                     // REQ-F-046
inline constexpr std::chrono::milliseconds kAurSearchTimeout{5'000};
inline constexpr std::size_t kAurInfoMaxBytes = 4'194'304;  // REQ-F-047
inline constexpr std::size_t kAurSearchMaxBytes = 2'097'152;
inline constexpr std::size_t kAurMaxNamesPerRequest = 150;  // REQ-F-023
inline constexpr std::size_t kAurMaxUrlBytes = 8'192;

struct AurBase {
  QUrl url;
  std::string rejection;  // non-empty: the override was rejected and no request may be made
};

// kAurRpcBase, or the test-only override of kAurOverrideVariable (file:// or loopback http:// only).
[[nodiscard]] AurBase resolveAurBase(const holonight_packages_backends::EnvLookup& env);

// The redirect rule of REQ-F-044, also under the override: https to kAurHost only.
[[nodiscard]] bool aurRedirectAllowed(const QUrl& target);

// base + "info?arg[]=<name>&arg[]=<name>..." with every name percent-encoded; for a file:// base, <base>/info.json.
[[nodiscard]] QUrl infoRequestUrl(const QUrl& base, std::span<const std::string> names);
// base + "search/<keyword>?by=name-desc" with the keyword percent-encoded; for a file:// base, <base>/search.json.
[[nodiscard]] QUrl searchRequestUrl(const QUrl& base, std::string_view keyword);

struct AurClientOptions {
  AurBase base;
  std::chrono::milliseconds info_timeout = kAurInfoTimeout;  // injectable for tests
  std::chrono::milliseconds search_timeout = kAurSearchTimeout;
  std::size_t info_max_bytes = kAurInfoMaxBytes;
  std::size_t search_max_bytes = kAurSearchMaxBytes;
  std::shared_ptr<holonight_packages_application::RequestLimiter> limiter;  // required
  std::function<bool()> enabled;
};

struct AurRequestFailure {
  enum class Kind : std::uint8_t {
    Disabled,
    OverrideRejected,  // no request was made
    RateLimited,       // a limiter refusal (no request) or an HTTP 429/503; retry_at is set
    Network,           // timeout, size cap, rejected redirect, transport error or an HTTP status other than 200
    BadResponse,       // the body broke the schema
    Remote,            // the AUR answered type "error"
  };
  Kind kind = Kind::Network;
  std::string text;                      // stored as lastError and shown to the user
  std::optional<std::int64_t> retry_at;  // Unix seconds, RateLimited only
};

using AurResult = std::expected<AurParsed, AurRequestFailure>;

// Each admitted request owns a transfer. The lookup runner submits its batches sequentially.
// Completion is deferred to the event loop and pending work is dropped on destruction.
class AurClient : public QObject {
  Q_OBJECT

 public:
  explicit AurClient(AurClientOptions options, QObject* parent = nullptr);
  ~AurClient() override;
  AurClient(const AurClient&) = delete;
  AurClient& operator=(const AurClient&) = delete;
  AurClient(AurClient&&) = delete;
  AurClient& operator=(AurClient&&) = delete;

  void multiinfo(std::vector<std::string> names, std::function<void(AurResult)> done,
                 TransportAdmission admission = {});
  void info(std::string name, std::function<void(AurResult)> done, TransportAdmission admission = {});
  void search(std::string_view keyword, std::function<void(AurResult)> done, TransportAdmission admission = {});

 private:
  struct Request {
    QUrl url;
    std::chrono::milliseconds timeout{0};
    std::size_t max_bytes = 0;
    AurResponseType type = AurResponseType::MultiInfo;
    std::function<void(AurResult)> done;
  };

  void start(Request request, TransportAdmission admission);
  [[nodiscard]] bool enabled() const;
  void complete(std::function<void(AurResult)> done, AurResult result);
  [[nodiscard]] AurResult evaluate(const holonight_packages_backends::HttpResult& result, const Request& request);

  AurClientOptions options_;
};

}  // namespace holonight_packages_aur
