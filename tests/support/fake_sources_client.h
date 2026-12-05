#pragma once

// external-sources-aur (DESIGN 11): SourcesClient without a bus. Records every call; replies only when a test
// completes a call, so tests decide the order and the timing of every answer.
#include "SourcesClient.h"

#include <QString>

#include <utility>
#include <vector>

namespace holonight_packages_testing {

class FakeSourcesClient final : public SourcesClient {
 public:
  struct Call {
    quint64 token = 0;
    QString source;
    QString argument;  // the query of a search, the record id of a details call
  };

  using SourcesClient::SourcesClient;

  void setDescriptors(std::vector<holonight_packages_domain::SourceDescriptor> descriptors) {
    descriptors_ = std::move(descriptors);
    emit descriptorsChanged();
  }

  [[nodiscard]] std::vector<holonight_packages_domain::SourceDescriptor> descriptors() const override {
    return descriptors_;
  }
  void activate() override { ++activations_; }
  quint64 search(const QString& source, const QString& query) override {
    searches_.push_back({.token = ++next_token_, .source = source, .argument = query});
    return next_token_;
  }
  quint64 details(const QString& source, const QString& record_id) override {
    details_calls_.push_back({.token = ++next_token_, .source = source, .argument = record_id});
    return next_token_;
  }

  void finishSearch(quint64 token, const holonight_packages_application::SearchOutcome& outcome) {
    emit searchFinished(token, outcome);
  }
  void finishLastSearch(const holonight_packages_application::SearchOutcome& outcome) {
    finishSearch(searches_.back().token, outcome);
  }
  void finishLastDetails(const holonight_packages_application::DetailsOutcome& outcome) {
    emit detailsFinished(details_calls_.back().token, outcome);
  }

  [[nodiscard]] const std::vector<Call>& searches() const { return searches_; }
  [[nodiscard]] const std::vector<Call>& detailsCalls() const { return details_calls_; }
  [[nodiscard]] int activations() const { return activations_; }

 private:
  std::vector<holonight_packages_domain::SourceDescriptor> descriptors_;
  std::vector<Call> searches_;
  std::vector<Call> details_calls_;
  quint64 next_token_ = 0;
  int activations_ = 0;
};

// The descriptors the real service lists with the AUR enabled (DESIGN 5.1 ListSources fixture; the texts of
// holonight_packages_backends/aur_source.h, repeated so the GUI tests do not link the AUR backend).
inline std::vector<holonight_packages_domain::SourceDescriptor> listSourcesFixture() {
  return {
      {
          .id = "repositories",
          .label = "Repositories",
          .available = true,
          .unavailable_reason = {},
          .trust = holonight_packages_domain::SourceTrust::Distribution,
          .remote = false,
          .has_details = false,
          .can_install = true,
          .trust_notice = {},
          .updates_note = {},
          .install_note = {},
      },
      {
          .id = "aur",
          .label = "AUR",
          .available = true,
          .unavailable_reason = {},
          .trust = holonight_packages_domain::SourceTrust::Community,
          .remote = true,
          .has_details = true,
          .can_install = false,
          .trust_notice =
              "AUR packages are user-produced build recipes. They are not reviewed by Arch Linux. Review the "
              "PKGBUILD before building.",
          .updates_note = "Not part of Update system…. Update these with an AUR helper such as yay.",
          .install_note = "Installing from the AUR is not supported yet. Use an AUR helper.",
      },
  };
}

}  // namespace holonight_packages_testing
