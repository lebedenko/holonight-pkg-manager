#include "execution_facts_recorder.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_transaction {
namespace {

using holonight_packages_domain::FailedHookFact;
using holonight_packages_domain::FailedScriptletFact;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(ExecutionFactsRecorderTest, AnErrorBetweenAHookStartAndItsDoneRecordsThatHook) {
  ExecutionFactsRecorder recorder;
  recorder.hookRunStarted("20-fails.hook", "/hooks/20-fails.hook");
  recorder.errorLogged();
  recorder.hookRunDone();
  EXPECT_THAT(recorder.facts().failed_hooks,
              ElementsAre(FailedHookFact{.name = "20-fails.hook", .file_path = "/hooks/20-fails.hook"}));
  EXPECT_TRUE(recorder.anyFailure());
}

TEST(ExecutionFactsRecorderTest, AHookWithoutAnErrorRecordsNothing) {
  ExecutionFactsRecorder recorder;
  recorder.hookRunStarted("30-passes.hook", "/hooks/30-passes.hook");
  recorder.hookRunDone();
  EXPECT_THAT(recorder.facts().failed_hooks, IsEmpty());
  EXPECT_FALSE(recorder.anyFailure());
}

TEST(ExecutionFactsRecorderTest, AnErrorOutsideEveryBracketIsNotAttributed) {
  ExecutionFactsRecorder recorder;
  recorder.errorLogged();
  recorder.hookRunStarted("a.hook", "");
  recorder.hookRunDone();
  recorder.errorLogged();
  recorder.packageOperationStarted("app", "install");
  recorder.packageOperationDone();
  recorder.errorLogged();
  EXPECT_THAT(recorder.facts().failed_hooks, IsEmpty());
  EXPECT_THAT(recorder.facts().failed_scriptlets, IsEmpty());
}

TEST(ExecutionFactsRecorderTest, OnlyTheFailingHookOfSeveralIsRecordedOnceForSeveralErrors) {
  ExecutionFactsRecorder recorder;
  recorder.hookRunStarted("10-a.hook", "/h/10-a.hook");
  recorder.hookRunDone();
  recorder.hookRunStarted("20-b.hook", "/h/20-b.hook");
  recorder.errorLogged();
  recorder.errorLogged();
  recorder.hookRunDone();
  recorder.hookRunStarted("30-c.hook", "/h/30-c.hook");
  recorder.hookRunDone();
  EXPECT_THAT(recorder.facts().failed_hooks,
              ElementsAre(FailedHookFact{.name = "20-b.hook", .file_path = "/h/20-b.hook"}));
}

TEST(ExecutionFactsRecorderTest, AnErrorInsideAPackageOperationRecordsAFailedScriptlet) {
  ExecutionFactsRecorder recorder;
  recorder.packageOperationStarted("ok", "upgrade");
  recorder.packageOperationDone();
  recorder.packageOperationStarted("scripted", "install");
  recorder.errorLogged();
  recorder.packageOperationDone();
  EXPECT_THAT(recorder.facts().failed_scriptlets,
              ElementsAre(FailedScriptletFact{.package = "scripted", .operation = "install"}));
  EXPECT_THAT(recorder.facts().failed_hooks, IsEmpty());
}

TEST(ExecutionFactsRecorderTest, AStartWithoutItsDoneClosesThePreviousBracket) {
  ExecutionFactsRecorder recorder;
  recorder.hookRunStarted("a.hook", "");
  recorder.errorLogged();
  recorder.hookRunStarted("b.hook", "");
  recorder.hookRunDone();
  EXPECT_THAT(recorder.facts().failed_hooks, ElementsAre(FailedHookFact{.name = "a.hook", .file_path = ""}));
}

TEST(ExecutionFactsRecorderTest, PacnewAndPacsaveGetTheirSuffix) {
  ExecutionFactsRecorder recorder;
  recorder.pacnewCreated("/etc/conf.conf");
  recorder.pacsaveCreated("/etc/saved.conf");
  EXPECT_THAT(recorder.facts().pacnew, ElementsAre("/etc/conf.conf.pacnew"));
  EXPECT_THAT(recorder.facts().pacsave, ElementsAre("/etc/saved.conf.pacsave"));
  EXPECT_FALSE(recorder.anyFailure());
}

TEST(ExecutionFactsRecorderTest, CommitStartedSetsTheFlag) {
  ExecutionFactsRecorder recorder;
  EXPECT_FALSE(recorder.facts().commit_started);
  recorder.commitStarted();
  EXPECT_TRUE(recorder.facts().commit_started);
  EXPECT_FALSE(recorder.facts().empty());
}

}  // namespace
}  // namespace holonight_packages_transaction
