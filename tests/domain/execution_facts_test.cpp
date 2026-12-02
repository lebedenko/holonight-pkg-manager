#include "holonight_packages_domain/execution_facts.h"

#include "holonight_packages_domain/transaction_result.h"

#include <gtest/gtest.h>

namespace holonight_packages_domain {
namespace {

TEST(ExecutionFactsTest, DefaultFactsAreEmptyAndNotReported) {
  const ExecutionFacts facts;
  EXPECT_TRUE(facts.empty());
  EXPECT_FALSE(facts.reported);
  EXPECT_TRUE(ExecutionResult::succeeded().facts.empty());
}

TEST(ExecutionFactsTest, EveryListAndTheCommitFlagMakeFactsNonEmpty) {
  ExecutionFacts started;
  started.commit_started = true;
  EXPECT_FALSE(started.empty());
  ExecutionFacts pacnew;
  pacnew.pacnew = {"/etc/a.conf.pacnew"};
  EXPECT_FALSE(pacnew.empty());
  ExecutionFacts pacsave;
  pacsave.pacsave = {"/etc/b.conf.pacsave"};
  EXPECT_FALSE(pacsave.empty());
  ExecutionFacts hook;
  hook.failed_hooks = {{.name = "x.hook", .file_path = "/usr/share/libalpm/hooks/x.hook"}};
  EXPECT_FALSE(hook.empty());
  ExecutionFacts scriptlet;
  scriptlet.failed_scriptlets = {{.package = "app", .operation = "install"}};
  EXPECT_FALSE(scriptlet.empty());
}

TEST(ExecutionFactsTest, ReportedAloneStaysEmpty) {
  ExecutionFacts facts;
  facts.reported = true;
  EXPECT_TRUE(facts.empty());
}

TEST(ExecutionFactsTest, EqualityComparesEveryField) {
  ExecutionFacts base;
  base.reported = true;
  base.commit_started = true;
  base.pacnew = {"/etc/a.pacnew"};
  base.pacsave = {"/etc/b.pacsave"};
  base.failed_hooks = {{.name = "h.hook", .file_path = "/etc/pacman.d/hooks/h.hook"}};
  base.failed_scriptlets = {{.package = "p", .operation = "remove"}};
  EXPECT_EQ(base, base);
  auto changed = base;
  changed.reported = false;
  EXPECT_NE(changed, base);
  changed = base;
  changed.commit_started = false;
  EXPECT_NE(changed, base);
  changed = base;
  changed.pacnew.clear();
  EXPECT_NE(changed, base);
  changed = base;
  changed.pacsave.clear();
  EXPECT_NE(changed, base);
  changed = base;
  changed.failed_hooks[0].file_path.clear();
  EXPECT_NE(changed, base);
  changed = base;
  changed.failed_scriptlets[0].operation = "install";
  EXPECT_NE(changed, base);
}

}  // namespace
}  // namespace holonight_packages_domain
