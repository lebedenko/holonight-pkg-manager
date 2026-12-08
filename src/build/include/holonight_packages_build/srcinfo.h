#pragma once

#include "holonight_packages_domain/build_types.h"

#include <expected>
#include <string>
#include <string_view>
#include <vector>

// The .SRCINFO format (aur-build-workflow DESIGN 4.3): a pkgbase section, then one pkgname section per output, with
// "key = value" lines. Architecture-specific keys ("depends_x86_64") keep their architecture.
namespace holonight_packages_build {

struct SrcinfoValue {
  std::string key;   // without the architecture suffix: "depends"
  std::string arch;  // empty for a common key: "x86_64" for "depends_x86_64"
  std::string value;

  bool operator==(const SrcinfoValue&) const = default;
};

struct SrcinfoSection {
  std::string name;  // the pkgbase or the pkgname
  std::vector<SrcinfoValue> values;

  // Every value of `key` that applies on `arch`: the common ones and those of that architecture.
  [[nodiscard]] std::vector<std::string> valuesFor(std::string_view key, std::string_view arch) const;
  // The values of `key` regardless of architecture.
  [[nodiscard]] std::vector<std::string> allValues(std::string_view key) const;
  [[nodiscard]] bool has(std::string_view key) const;
};

struct Srcinfo {
  SrcinfoSection base;
  std::vector<SrcinfoSection> packages;

  // The values of `key` for one output: its own if the output section sets the key at all (in any architecture),
  // else those of the pkgbase section, as makepkg overrides them.
  [[nodiscard]] std::vector<std::string> packageValues(const SrcinfoSection& package, std::string_view key,
                                                       std::string_view arch) const;
  // "epoch:pkgver-pkgrel" (no "epoch:" when the epoch is empty or 0).
  [[nodiscard]] std::string fullVersion() const;
  // The architectures of one output ("arch" of its section, else of the pkgbase).
  [[nodiscard]] std::vector<std::string> architecturesOf(const SrcinfoSection& package) const;
};

// bad_srcinfo on: a line without " = ", a key without a value, no or a second pkgbase, a value before pkgbase, no
// pkgname, more than `maxPackages` pkgname sections, or an invalid pkgbase or pkgname.
[[nodiscard]] std::expected<Srcinfo, holonight_packages_domain::BuildReason> parseSrcinfo(std::string_view text,
                                                                                          std::size_t maxPackages = 64);

// REQ-F-007: the dependency entries of a build for the host architecture: makedepends and checkdepends of the pkgbase,
// and depends of the pkgbase and of every output, common keys plus those of `arch`. The same name in two kinds gives
// two entries; an identical (kind, text) pair is listed once. Only text, name and kind are set.
[[nodiscard]] std::vector<holonight_packages_domain::DependencyEntry> hostDependencies(const Srcinfo& srcinfo,
                                                                                       std::string_view arch);

// True when every output lists `arch` or "any" (arch_unsupported otherwise).
[[nodiscard]] bool supportsArchitecture(const Srcinfo& srcinfo, std::string_view arch);

}  // namespace holonight_packages_build
