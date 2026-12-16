#include "holonight_packages_domain/batch_types.h"

#include <algorithm>
#include <array>
#include <utility>

namespace holonight_packages_domain {
namespace {

template <typename Enum, std::size_t Count>
using NameTable = std::array<std::pair<Enum, std::string_view>, Count>;

constexpr NameTable<BatchState, 8> kBatchStates{
    {
        {BatchState::Created, "created"},
        {BatchState::Planning, "planning"},
        {BatchState::Reviewing, "reviewing"},
        {BatchState::AwaitingDependencies, "awaiting_dependencies"},
        {BatchState::Building, "building"},
        {BatchState::Built, "built"},
        {BatchState::Installing, "installing"},
        {BatchState::Ended, "ended"},
    },
};

constexpr NameTable<MemberState, 13> kMemberStates{
    {
        {MemberState::Queued, "queued"},
        {MemberState::Checking, "checking"},
        {MemberState::Refused, "refused"},
        {MemberState::Pending, "pending"},
        {MemberState::Approved, "approved"},
        {MemberState::Dropped, "dropped"},
        {MemberState::Building, "building"},
        {MemberState::Built, "built"},
        {MemberState::Failed, "failed"},
        {MemberState::Skipped, "skipped"},
        {MemberState::Cancelled, "cancelled"},
        {MemberState::Installing, "installing"},
        {MemberState::Installed, "installed"},
    },
};

template <typename Enum, std::size_t Count>
std::string_view nameIn(const NameTable<Enum, Count>& table, Enum value) noexcept {
  const auto* found = std::ranges::find(table, value, &std::pair<Enum, std::string_view>::first);
  return found != table.end() ? found->second : std::string_view{};
}

template <typename Enum, std::size_t Count>
std::optional<Enum> parseIn(const NameTable<Enum, Count>& table, std::string_view name) noexcept {
  const auto* found = std::ranges::find(table, name, &std::pair<Enum, std::string_view>::second);
  return found != table.end() ? std::optional<Enum>(found->first) : std::nullopt;
}

}  // namespace

std::string_view batchStateName(BatchState state) noexcept { return nameIn(kBatchStates, state); }
std::optional<BatchState> parseBatchState(std::string_view name) noexcept { return parseIn(kBatchStates, name); }
std::string_view memberStateName(MemberState state) noexcept { return nameIn(kMemberStates, state); }
std::optional<MemberState> parseMemberState(std::string_view name) noexcept { return parseIn(kMemberStates, name); }

}  // namespace holonight_packages_domain
