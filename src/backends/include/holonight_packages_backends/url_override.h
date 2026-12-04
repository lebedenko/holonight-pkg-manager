#pragma once

#include <QUrl>

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace holonight_packages_backends {

// external-sources-aur (DESIGN 5.4): the test-only URL override shared by the Arch News fetcher and the AUR client.
using EnvLookup = std::function<std::optional<std::string>(std::string_view name)>;

struct ResolvedUrl {
  QUrl url;               // empty when rejected
  bool rejected = false;  // true: the caller makes no request and reports its own rejection text
};

// Unset or empty gives `default_url`. A set value is accepted only as a file:// URL with a path or as an http:// URL
// whose host is 127.0.0.1 or localhost; any other value is rejected.
[[nodiscard]] ResolvedUrl resolveUrlOverride(const EnvLookup& env, std::string_view variable_name,
                                             std::string_view default_url);

}  // namespace holonight_packages_backends
