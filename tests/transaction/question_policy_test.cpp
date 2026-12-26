#include "question_policy.h"

#include "fixture_root.h"
#include "provider_fixtures.h"
#include "repo_builder.h"

#include <array>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <list>
#include <map>
#include <string>

namespace holonight_packages_transaction {
namespace {

using holonight_packages_domain::NeedsDecisionChoice;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// libalpm's question structs, filled by hand. The packages are null: names then come out empty, which is enough to see
// the answers and the recorded kinds.
alpm_question_t question(alpm_question_type_t type) {
  alpm_question_t value{};
  value.any.type = type;
  return value;
}

TEST(QuestionPolicyTest, ImportKeyIsAlwaysRefusedAndRemembered) {
  QuestionPolicy policy;
  alpm_question_t import = question(ALPM_QUESTION_IMPORT_KEY);
  import.import_key.import = 1;
  policy.handle(&import);
  EXPECT_EQ(import.import_key.import, 0);
  EXPECT_TRUE(policy.keyImportRefused());
  EXPECT_THAT(policy.askedTypes(), ElementsAre("import-key"));
  EXPECT_THAT(policy.decisions(), IsEmpty());  // a refused key is not a decision for the caller
}

TEST(QuestionPolicyTest, DecisionQuestionsGetTheNonActingAnswerAndAreRecorded) {
  QuestionPolicy policy;
  alpm_question_t replace = question(ALPM_QUESTION_REPLACE_PKG);
  replace.replace.replace = 1;
  policy.handle(&replace);
  EXPECT_EQ(replace.replace.replace, 0);

  alpm_conflict_t conflict{};
  alpm_question_t conflicting = question(ALPM_QUESTION_CONFLICT_PKG);
  conflicting.conflict.remove = 1;
  conflicting.conflict.conflict = &conflict;
  policy.handle(&conflicting);
  EXPECT_EQ(conflicting.conflict.remove, 0);

  std::array<char, 7> editor{'e', 'd', 'i', 't', 'o', 'r', '\0'};
  alpm_depend_t depend{};
  depend.name = editor.data();
  alpm_question_t provider = question(ALPM_QUESTION_SELECT_PROVIDER);
  provider.select_provider.use_index = 3;
  provider.select_provider.depend = &depend;
  policy.handle(&provider);
  EXPECT_EQ(provider.select_provider.use_index, 0);

  ASSERT_EQ(policy.decisions().size(), 3U);
  EXPECT_EQ(policy.decisions()[0].kind, NeedsDecisionChoice::Kind::Replace);
  EXPECT_EQ(policy.decisions()[1].kind, NeedsDecisionChoice::Kind::Conflict);
  EXPECT_EQ(policy.decisions()[2].kind, NeedsDecisionChoice::Kind::Provider);
  EXPECT_EQ(policy.decisions()[2].subject, "editor");
  EXPECT_THAT(policy.askedTypes(), ElementsAre("replace-package", "conflicting-package", "select-provider"));
}

TEST(QuestionPolicyTest, IgnoredAndUnresolvablePackagesAreRefusedAndRecorded) {
  QuestionPolicy policy;
  alpm_question_t ignored = question(ALPM_QUESTION_INSTALL_IGNOREPKG);
  ignored.install_ignorepkg.install = 1;
  policy.handle(&ignored);
  EXPECT_EQ(ignored.install_ignorepkg.install, 0);
  alpm_question_t skip = question(ALPM_QUESTION_REMOVE_PKGS);
  skip.remove_pkgs.skip = 1;
  policy.handle(&skip);
  EXPECT_EQ(skip.remove_pkgs.skip, 0);
  EXPECT_THAT(policy.askedTypes(), ElementsAre("install-ignored-package", "skip-unresolvable"));
}

TEST(QuestionPolicyTest, ACorruptedPackageIsDeletedOnlyWhenAskedTo) {
  QuestionPolicy policy;
  alpm_question_t corrupted = question(ALPM_QUESTION_CORRUPTED_PKG);
  corrupted.corrupted.filepath = "/cache/app-1.0-1-any.pkg.tar.zst";
  corrupted.corrupted.reason = ALPM_ERR_PKG_INVALID_CHECKSUM;
  policy.handle(&corrupted);
  EXPECT_EQ(corrupted.corrupted.remove, 1);
  EXPECT_THAT(policy.corruptedFiles(), ElementsAre("/cache/app-1.0-1-any.pkg.tar.zst"));
  EXPECT_EQ(policy.lastCorruptedReason(), ALPM_ERR_PKG_INVALID_CHECKSUM);
  policy.setCorruptedAnswer(false);
  policy.handle(&corrupted);
  EXPECT_EQ(corrupted.corrupted.remove, 0);
}

TEST(QuestionPolicyTest, ClearForgetsEverything) {
  QuestionPolicy policy;
  alpm_question_t import = question(ALPM_QUESTION_IMPORT_KEY);
  policy.handle(&import);
  policy.clear();
  EXPECT_FALSE(policy.keyImportRefused());
  EXPECT_THAT(policy.askedTypes(), IsEmpty());
}

// ---- install-provider-choice T-003: provider answers ----

// Real sync packages of the two-provider world, so that the candidate names come out of libalpm.
class ProviderQuestionTest : public ::testing::Test {
 public:
  ProviderQuestionTest() : repo_(world_, "core") {
    holonight_transaction_testing::addTwoProviderWorld(repo_);
    repo_.publish();
    alpm_errno_t error{};
    handle_ = alpm_initialize(world_.installRoot().c_str(), world_.dbPath().c_str(), &error);
    alpm_db_t* sync = alpm_register_syncdb(handle_, "core", 0);
    candidates_ = alpm_list_add(candidates_, alpm_db_get_pkg(sync, holonight_transaction_testing::kFfmpeg));
    candidates_ = alpm_list_add(candidates_, alpm_db_get_pkg(sync, holonight_transaction_testing::kGstreamer));
  }
  ~ProviderQuestionTest() override {
    alpm_list_free(candidates_);
    alpm_release(handle_);
  }
  ProviderQuestionTest(const ProviderQuestionTest&) = delete;
  ProviderQuestionTest& operator=(const ProviderQuestionTest&) = delete;
  ProviderQuestionTest(ProviderQuestionTest&&) = delete;
  ProviderQuestionTest& operator=(ProviderQuestionTest&&) = delete;

  // Asks one provider question for `subject` and returns the index the policy answered.
  int ask(QuestionPolicy& policy, std::string subject) {
    subjects_.push_back(std::move(subject));
    depends_.push_back(alpm_depend_t{});
    depends_.back().name = subjects_.back().data();
    alpm_question_t provider = question(ALPM_QUESTION_SELECT_PROVIDER);
    provider.select_provider.use_index = 7;
    provider.select_provider.providers = candidates_;
    provider.select_provider.depend = &depends_.back();
    policy.handle(&provider);
    return provider.select_provider.use_index;
  }

 private:
  holonight_transaction_testing::FixtureRoot world_;
  holonight_transaction_testing::RepoBuilder repo_;
  alpm_handle_t* handle_ = nullptr;
  alpm_list_t* candidates_ = nullptr;
  std::list<std::string> subjects_;
  std::list<alpm_depend_t> depends_;
};

TEST_F(ProviderQuestionTest, AnsweredSubjectUsesTheIndexOfTheValue) {
  QuestionPolicy policy;
  policy.setProviderAnswers({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}});
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 1);
  EXPECT_THAT(policy.decisions(), IsEmpty());
  EXPECT_THAT(policy.providerAnswerViolations(), IsEmpty());
  EXPECT_EQ(policy.appliedProviderAnswers(),
            (std::map<std::string, std::string>{{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}}));
}

TEST_F(ProviderQuestionTest, UnansweredSubjectRecordsOneProviderDecisionInLibalpmOrder) {
  QuestionPolicy policy;
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 0);
  ASSERT_EQ(policy.decisions().size(), 1U);
  EXPECT_EQ(policy.decisions()[0].kind, NeedsDecisionChoice::Kind::Provider);
  EXPECT_EQ(policy.decisions()[0].subject, "qt6-multimedia-backend");
  EXPECT_THAT(policy.decisions()[0].candidates, ElementsAre("qt6-multimedia-ffmpeg", "qt6-multimedia-gstreamer"));
}

TEST_F(ProviderQuestionTest, IdenticalDecisionIsRecordedOnce) {
  QuestionPolicy policy;
  ask(policy, "qt6-multimedia-backend");
  ask(policy, "qt6-multimedia-backend");
  EXPECT_EQ(policy.decisions().size(), 1U);
  EXPECT_THAT(policy.askedTypes(), ElementsAre("select-provider", "select-provider"));
}

TEST_F(ProviderQuestionTest, SecondSubjectIsANewDecision) {
  QuestionPolicy policy;
  policy.setProviderAnswers({{"qt6-multimedia-backend", "qt6-multimedia-ffmpeg"}});
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 0);
  ask(policy, "other-backend");
  ASSERT_EQ(policy.decisions().size(), 1U);
  EXPECT_EQ(policy.decisions()[0].subject, "other-backend");
}

TEST_F(ProviderQuestionTest, AnAnswerThatIsNotACandidateOrIsNeverAskedIsAViolation) {
  QuestionPolicy policy;
  policy.setProviderAnswers({{"never-asked", "x"}, {"qt6-multimedia-backend", "okular"}});
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 0);
  EXPECT_EQ(policy.decisions().size(), 1U);
  EXPECT_THAT(policy.providerAnswerViolations(), ElementsAre("never-asked", "qt6-multimedia-backend"));
}

TEST_F(ProviderQuestionTest, ClearForgetsTheAnswers) {
  QuestionPolicy policy;
  policy.setProviderAnswers({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}});
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 1);
  EXPECT_EQ(policy.providerCandidates().size(), 1U);
  policy.setProviderAnswers({{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}});
  EXPECT_TRUE(policy.providerCandidates().empty());
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 1);
  policy.clear();
  EXPECT_TRUE(policy.providerCandidates().empty());
  EXPECT_EQ(ask(policy, "qt6-multimedia-backend"), 0);
  EXPECT_THAT(policy.providerAnswerViolations(), IsEmpty());
}

}  // namespace
}  // namespace holonight_packages_transaction
