#include "holonight_packages_build/srcinfo.h"

#include "holonight_packages_build/dependency_planning.h"

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <utility>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::DependencyKind;

// Keys that makepkg allows with an architecture suffix.
constexpr std::array<std::string_view, 16> kArchKeys{
    "source",  "depends",  "makedepends", "checkdepends", "optdepends", "provides",   "conflicts", "replaces",
    "md5sums", "sha1sums", "sha224sums",  "sha256sums",   "sha384sums", "sha512sums", "b2sums",    "cksums",
};

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  return text;
}

SrcinfoValue splitKey(std::string_view key, std::string_view value) {
  for (const std::string_view base : kArchKeys) {
    if (key.size() > base.size() + 1 && key.starts_with(base) && key[base.size()] == '_') {
      return SrcinfoValue{
          .key = std::string(base),
          .arch = std::string(key.substr(base.size() + 1)),
          .value = std::string(value),
      };
    }
  }
  return SrcinfoValue{.key = std::string(key), .arch = {}, .value = std::string(value)};
}

}  // namespace

std::vector<std::string> SrcinfoSection::valuesFor(std::string_view key, std::string_view arch) const {
  std::vector<std::string> result;
  for (const SrcinfoValue& value : values) {
    if (value.key == key && (value.arch.empty() || value.arch == arch)) {
      result.push_back(value.value);
    }
  }
  return result;
}

std::vector<std::string> SrcinfoSection::allValues(std::string_view key) const {
  std::vector<std::string> result;
  for (const SrcinfoValue& value : values) {
    if (value.key == key) {
      result.push_back(value.value);
    }
  }
  return result;
}

bool SrcinfoSection::has(std::string_view key) const {
  return std::ranges::any_of(values, [key](const SrcinfoValue& value) { return value.key == key; });
}

std::vector<std::string> Srcinfo::packageValues(const SrcinfoSection& package, std::string_view key,
                                                std::string_view arch) const {
  return package.has(key) ? package.valuesFor(key, arch) : base.valuesFor(key, arch);
}

std::string Srcinfo::fullVersion() const {
  const auto first = [this](std::string_view key) {
    const auto values = base.allValues(key);
    return values.empty() ? std::string() : values.front();
  };
  const std::string epoch = first("epoch");
  std::string version = epoch.empty() || epoch == "0" ? std::string() : epoch + ":";
  version += first("pkgver") + "-" + first("pkgrel");
  return version;
}

std::vector<std::string> Srcinfo::architecturesOf(const SrcinfoSection& package) const {
  return package.has("arch") ? package.allValues("arch") : base.allValues("arch");
}

namespace {

struct SrcinfoLine {
  std::string_view key;
  std::string_view value;
};

// nullopt for an empty line or a comment; BadSrcinfo for a line without "=" or with an empty key or value.
std::expected<std::optional<SrcinfoLine>, BuildReason> readLine(std::string_view raw) {
  const std::string_view line = trim(raw);
  if (line.empty() || line.front() == '#') {
    return std::nullopt;
  }
  const auto equals = line.find('=');
  if (equals == std::string_view::npos) {
    return std::unexpected(BuildReason::BadSrcinfo);
  }
  const SrcinfoLine result{.key = trim(line.substr(0, equals)), .value = trim(line.substr(equals + 1))};
  if (result.key.empty() || result.value.empty()) {
    return std::unexpected(BuildReason::BadSrcinfo);
  }
  return result;
}

struct ParseState {
  Srcinfo srcinfo;
  bool have_base = false;
  SrcinfoSection* current = nullptr;
};

std::expected<void, BuildReason> apply(ParseState& state, const SrcinfoLine& line, std::size_t maxPackages) {
  const bool validName = holonight_packages_domain::isValidBuildPackageName(line.value);
  if (line.key == "pkgbase") {
    if (state.have_base || !validName) {
      return std::unexpected(BuildReason::BadSrcinfo);
    }
    state.have_base = true;
    state.srcinfo.base.name = std::string(line.value);
    state.current = &state.srcinfo.base;
    return {};
  }
  if (!state.have_base) {
    return std::unexpected(BuildReason::BadSrcinfo);
  }
  if (line.key == "pkgname") {
    if (state.srcinfo.packages.size() >= maxPackages || !validName) {
      return std::unexpected(BuildReason::BadSrcinfo);
    }
    state.srcinfo.packages.push_back(SrcinfoSection{.name = std::string(line.value), .values = {}});
    state.current = &state.srcinfo.packages.back();
    return {};
  }
  state.current->values.push_back(splitKey(line.key, line.value));
  return {};
}

}  // namespace

std::expected<Srcinfo, BuildReason> parseSrcinfo(std::string_view text, std::size_t maxPackages) {
  ParseState state;
  while (!text.empty()) {
    const auto end = text.find('\n');
    const auto line = readLine(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    if (!line) {
      return std::unexpected(line.error());
    }
    if (*line) {
      if (auto applied = apply(state, **line, maxPackages); !applied) {
        return std::unexpected(applied.error());
      }
    }
  }
  if (!state.have_base || state.srcinfo.packages.empty()) {
    return std::unexpected(BuildReason::BadSrcinfo);
  }
  return std::move(state.srcinfo);
}

std::vector<DependencyEntry> hostDependencies(const Srcinfo& srcinfo, std::string_view arch) {
  std::vector<DependencyEntry> entries;
  std::set<std::pair<DependencyKind, std::string>> seen;
  const auto add = [&](DependencyKind kind, const std::vector<std::string>& texts) {
    for (const std::string& text : texts) {
      if (seen.emplace(kind, text).second) {
        entries.push_back(DependencyEntry{
            .text = text,
            .name = parseDependency(text).name,
            .kind = kind,
            .klass = holonight_packages_domain::DependencyClass::NotFound,
            .repository = {},
            .target = {},
        });
      }
    }
  };
  add(DependencyKind::Depends, srcinfo.base.valuesFor("depends", arch));
  for (const SrcinfoSection& package : srcinfo.packages) {
    if (package.has("depends")) {
      add(DependencyKind::Depends, package.valuesFor("depends", arch));
    }
  }
  add(DependencyKind::Makedepends, srcinfo.base.valuesFor("makedepends", arch));
  add(DependencyKind::Checkdepends, srcinfo.base.valuesFor("checkdepends", arch));
  return entries;
}

bool supportsArchitecture(const Srcinfo& srcinfo, std::string_view arch) {
  return std::ranges::all_of(srcinfo.packages, [&](const SrcinfoSection& package) {
    const auto architectures = srcinfo.architecturesOf(package);
    return std::ranges::any_of(architectures,
                               [arch](const std::string& item) { return item == arch || item == "any"; });
  });
}

}  // namespace holonight_packages_build
