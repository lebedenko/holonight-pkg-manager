# Install provider choice — DESIGN (HoloNight Packages)

Status: Draft, 2026-12-25. This design implements `docs/sdd/install-provider-choice/SPEC.md` (27 REQ-F, 8 REQ-NF, 3 REQ-C) and answers its ten open questions (section 12). It amends the helper contract (`docs/sdd/package-helper-transactions/`), and the GUI contract (`docs/sdd/gui-package-transactions/`) at the points that section 11 lists; the system-upgrade append-only rule (REQ-C-002) is kept. The SPEC was revised after the first draft of this design: the totals travel through a new read-only method `GetPlanTotals`, not through the preview, so the wire stays append-only. Section 13 records the issues found and how they were settled.

## 1. Intent in one paragraph

`PreparePlan` for a single install stops refusing a provider question. The GUI shows one radio group for the first unanswered question with the first candidate preselected, and re-sends `PreparePlan` for the same target with the option `providers` (`a{ss}`, subject to chosen package) that holds every answer so far. The helper answers libalpm's `SELECT_PROVIDER` question by index from that map, validates after resolution that no answer was unused or impossible, and stores the answers in the plan's `PlanRequest`, so `Execute` re-resolves with the same answers and compares under the amended `samePlan` rule. Nested questions need further rounds, at most eight. The resolver computes a download total and an installed-size change for every install, remove and local plan and stores them with the plan; the new owner-only method `GetPlanTotals(plan_id)` returns them (protocol version 6). The GUI calls it once after the preview is shown and adds two lines when the reply arrives; the preview, its signature and Confirm are never touched by it. Conflicts and replacements keep their refusal with a message that names the packages.

## 2. Findings that shape the design

Read at commit `89946cf`.

| # | Finding | Consequence |
|---|---------|-------------|
| F-1 | `QuestionPolicy::handle` (`src/transaction/src/question_policy.cpp`) answers `SELECT_PROVIDER` with `use_index = 0` and appends a `NeedsDecisionChoice`. `AlpmSession::questionTrampoline` forwards every question to `session->questions()`. Questions are raised inside `alpm_trans_prepare`, never in `alpm_add_pkg`. | The answer logic lives in `QuestionPolicy`, which gets the answers before `alpm_trans_prepare` (D-1). |
| F-2 | `PlanResolver::resolve(const PlanRequest&, ResolveMode)` is used for preview (`AlpmTransactionEngine::resolve`) and for the re-resolution at `Execute` (`ExecutionDriver::attempt`, `ResolveMode::Execute`, with the `request_` the engine received). `PlanService` keeps the request in `StoredPlan::request` and hands it to `engine.execute(request, approved, ...)`. | Answers placed in `PlanRequest` reach both resolutions with no change to `PlanStore`, `PlanService::execute` or `TransactionEngine` (answer to OQ-1). |
| F-3 | `ExecutionDriver` maps any refusal code except `Busy`, `InternalError`, `ConfigurationError`, `DatabaseUnavailable`, `InsecureSigLevel`, `NeedsDecision` and `DigestMismatch` to `PlanChanged` (`reresolutionCode`), and clears names and choices. | A rule (e) or (f) violation at `Execute` is `InvalidArgument`, hence `PlanChanged`: REQ-F-004 holds with no new code. |
| F-4 | **The install and remove preview carries no per-change download bytes.** `PlanItemWire` is `(sssss)` = name, action, old version, new version, repository. `helper_wire::toChange` in `apps/packages/app/HelperWire.cpp` sets `download_bytes = 0`. `PlannedChange::download_bytes` is filled in the helper (`buildInstallPlan`: `alpm_pkg_download_size`) and dies there. | The GUI cannot compute a download total from the preview. The resolver sums it at prepare time and `GetPlanTotals` returns it (D-4, REQ-F-009). |
| F-5 | `PreviewWire` is the C++ type behind `(sa(sssss)a(sssss)a(sssss)a(sb)x)`, shared by `PreparePlan` and `PrepareLocalPlan`; a refusal replies with an empty `PreviewWire{}`. | It stays exactly as it is: no field, no second shape, no `PreviewWireV5`, no reply-signature decoding (D-6). |
| F-6 | `tests/helper_client/protocol_v1_signatures.txt` says "every line here must still be in the interface XML, unchanged", including the `PreparePlan` preview line; `scripts/check-helper-artifacts.py` pins the method set and the `PrepareLocalPlan` inputs. | An additive method keeps both checks passing; only the expected method set of the script gains `GetPlanTotals`. The signatures file is not edited (REQ-F-009). |
| F-7 | `PlanOption` holds `key` and `optional<string> value`; `HelperService::toPlanOptions` keeps a value only when the variant is a `QString`. `validateRequest` accepts only `install_reason`. | `PlanOption` gets a map member and `validateRequest` a second option (D-3). |
| F-8 | `TransactionFlow` has exactly eleven states, asserted by `TransactionControllerPreview.StateEnumMirrorsTheElevenFlowStates` (11 states, 5 pages). `FlowState::Previewed` has a plan id; a choice page has none. | A twelfth state `ChoosingProvider` and a sixth page `Choice`. Section 13, S-2. |
| F-9 | `request()` (single install or remove, one name) and `requestPlan()` (AUR plans) are separate entry points of `TransactionFlow`. Every flow's refusal ends in `FlowState::Refused` and `TransactionController::message()`. `HelperPlans::requestPlan` (build and batch flows) calls `flow_.requestPlan`. | The choice page is enabled only by `request()` (REQ-C-001) and one message function serves every flow (OQ-9). |
| F-10 | `TransactionController::downloadText()` and `sizeChangeText()` format with `QLocale::system().formattedDataSize` for the upgrade only; the upgrade's strings are "Download: %1" and "Installed size: %1 more/less". | The new lines get their own properties and strings; the upgrade strings stay (REQ-F-023 wording differs). The size function is shared (OQ-7). |
| F-11 | `ExploreModel` holds `std::shared_ptr<const ExploreIndex> index_` (all `SyncPackage`: name, version, repository, description) on the GUI thread. `PackagesApplication` creates `explore_model_` before `transaction_controller_`. | Candidate metadata is a synchronous in-memory lookup, never a helper call (OQ-5, REQ-F-015). |
| F-13 | `PlanService::execute` identifies the caller with `identify(unique_name)`, finds the plan with `PlanStore::find(plan_id, caller)` and answers `PlanNotFound` for an unknown plan, a plan of another owner (the store returns `NotFound` for `owner != caller`) and an unidentified caller, and `PlanExpired` for an expired plan of the caller. `StoredPlan::plan` is the `ResolvedPlan`, so `ResolvedPlan::totals` is stored with the plan with no store change. | `GetPlanTotals` uses `identify` and the const `lookup` shared with `find` and so the same codes and the same indistinguishability (REQ-F-027). |
| F-12 | `alpm_pkg_get_isize` is available for sync packages, for loaded file packages (`.PKGINFO` `size`) and for local packages. `upgrade_resolver.cpp` already computes an installed-size change the same way. `alpm_trans_get_add/remove` give the changed sets. | The installed-size change is computed in the three `build*Plan` functions (D-4). |

## 3. Components and changes by layer

Dependency direction is unchanged: `domain` <- `application`, `transaction`, `helper_protocol` <- `apps/helper`, `apps/packages`. `holonight_packages_transaction` stays Qt-free (REQ-NF-005); the GUI adds no libalpm call (REQ-NF-002).

### 3.1 Domain (`src/domain`)

| File | Change | REQ |
|------|--------|-----|
| `transaction_request.h` | `PlanRequest::providers` (`std::map<std::string, std::string>`, subject to chosen name, ordered so that equality and journals are deterministic). `PlanOption::map` (`std::optional<std::map<std::string, std::string>>`, set when the variant held an `a{ss}`). `kProvidersOption = "providers"`, `kMaxProviderAnswers = 32`. | F-001, F-006 |
| `transaction_request.cpp` | `validateRequest` recognises `providers` as the second option (rules (a) to (d), section 5.3). `validateLocalRequest` is unchanged: any option key is refused, so `PrepareLocalPlan` can never carry `providers`. | F-001, F-006 |
| `transaction_plan.h` | `struct PlanTotals { std::uint64_t download_bytes = 0; std::int64_t installed_size_change = 0; }` and `std::optional<PlanTotals> totals` in `ResolvedPlan` (volatile: never part of `samePlan`; comment updated). The helper's resolver sets it for install, remove and local plans. `PlanStore` keeps it inside `StoredPlan::plan`; no store change. | F-008 to F-010 |
| `transaction_error.cpp` | `kStageTwo` gets `InvalidArgument` at its head (rules (e), (f) are found after `alpm_trans_prepare`). `stageTwoRefusalOrder()` test updated. | F-006 |
| `transaction_service.h` | New port method `virtual void planTotals(const std::string& plan_id, TotalsDone done)` with `using TotalsReply = std::expected<PlanTotals, ServiceError>`; the default implementation completes with `ServiceError::Kind::HelperUnavailable` (asynchronously deferred like every other reply is the fakes' job), so existing implementers compile. Comment of `preparePlan`: the adapter sends `providers` from `request.providers`. | F-023, F-026 |

### 3.2 Transaction core (`src/transaction/src`)

- `question_policy.{h,cpp}`: `setProviderAnswers(const std::map<std::string,std::string>&)`, the new answer logic in `handle`, `providerAnswerViolations()`, and de-duplication of identical Provider decisions (section 5.4).
- `plan_resolver.cpp`: `Resolution::run()` calls `session_->questions().setProviderAnswers(request_->providers)` first. `prepare()` runs the (e)/(f) check (section 6). `buildInstallPlan`, `buildLocalPlan` and `buildRemovalPlan` fill `plan.totals` (section 5.5).
- No change to `AlpmSession`, `ExecutionDriver`, `PlanStore` or `PlanService`.

### 3.3 Helper (`apps/helper`, `src/application`)

- `HelperIdentity.h`: `kProtocolVersion = 6`.
- `dbus/org.holonight.PackageHelper1.xml`: version 6 comment; new method `GetPlanTotals` (section 5.1); the `PreparePlan` comment documents `providers`. The `preview` out types are untouched. `src/helper_protocol` (`PreviewWire`, `StatusWire`) needs no change: the reply is three plain out arguments.
- `PlanService`: `[[nodiscard]] std::expected<PlanTotals, TransactionFailure> planTotals(const std::string& unique_name, const PlanId& plan_id)`. It runs on the service thread: `identify` (failure -> `PlanNotFound`), `store_.lookup` (`Expired` -> `PlanExpired`, `NotFound` -> `PlanNotFound`), otherwise `lookup.plan->plan.totals` (an upgrade plan or a plan without totals -> `InvalidArgument`). It does not read or change `slot_`, does not call `setState`, `consume` or `notifyActivity`, and does not touch the plan's `created` time, so expiry is not extended and Busy is not involved.
- `HelperAdaptor.{h,cpp}`: `void GetPlanTotals(const QString& planId, const QDBusMessage& message)`; `HelperService::getPlanTotals(message, planId)` replies at once with `{StatusWire, qulonglong, qlonglong}` (a refusal: the status and two zeros). No polkit call.
- `README.md`: version 6 section (section 11).

### 3.4 GUI wire and client (`apps/packages/app`)

- `HelperWire.{h,cpp}`: `decodeTotalsReply(const QDBusMessage&)` returns `holonight_packages_domain::TotalsReply`: a bus error is `classifyBusError` (an `UnknownMethod` error of a v5 helper is `Rejected`), a reply with a status code is `Refused`, a reply that is not exactly `(status, t, x)` is `NoReply`. `decodePrepareReply` and `toChange` are unchanged.
- `DBusTransactionService.cpp`: `planTotals(plan_id, done)` sends `GetPlanTotals` on the shared connection to the plan's owner, as `execute` addresses `active_owner_`, with `setAutoStartService(false)` so it never starts a fresh helper that holds no plan; it uses the probe timeout. `preparePlan` builds the options map with `providers` when `request.providers` is non-empty (section 5.2); `localPlanMessage` is unchanged.

### 3.5 Application flow (`src/application`)

`transaction_flow.{h,cpp}`: state `ChoosingProvider`, action `FlowAction::Continue`, the round counter, `chooseProviders()`, and the one-shot totals request after `Previewed` with `totals()` (section 7).

### 3.6 Controller, messages, models (`apps/packages/app`)

- `TransactionController.{h,cpp}`: `State::ChoosingProvider`, `Page::Choice`, properties `providerGroups` and `totalsDownloadText`/`totalsDiskText` (read from `flow_.totals()`, which the asynchronous `GetPlanTotals` reply fills); `continueProviders(QStringList)`; `setCandidateLookup(...)`; `message()` uses the decision-aware text.
- `TransactionMessages.{h,cpp}`: decision forms and totals strings (section 8).
- `ExploreModel.{h,cpp}`: `std::optional<holonight_packages_domain::SyncPackage> findPackage(std::string_view name) const`.
- `PackagesApplication.cpp`: wires the lookup after both objects exist.

### 3.7 QML (`qml/transactions`)

New `TransactionProviderChoicePage.qml`; `TransactionDialog.qml` gets a `Choice` case; `TransactionConfirmPage.qml` gets the two lines; `TransactionActionRow.qml` gets a Continue button. The QML module globs `qml/**/*.qml` (`apps/packages/CMakeLists.txt`, `HOLONIGHT_PACKAGES_QML_FILES`), so the new file needs no CMake edit.

## 4. Data flow

Actors: GUI = `TransactionFlow` + `DBusTransactionService`; Helper = `PlanService` + `PlanResolver`.

### 4.1 Single round (okular)

```
GUI                                          Helper
request("okular")  rounds=1
 PreparePlan(install,[okular],{})  --------> resolve: SELECT_PROVIDER(qt6-multimedia-backend: ffmpeg, gstreamer)
                                             -> decision; NeedsDecision{Provider} ; no plan
 <---- status NeedsDecision, empty preview
 queryProtocolVersion(NoAutoStart) -> 6
 state ChoosingProvider, one group, ffmpeg preselected
user presses Continue  rounds=2
 PreparePlan(install,[okular],{providers:{backend: gstreamer}}) -> resolve: answer index 1, validate (e)/(f) ok,
                                             totals computed and stored with the plan
 <---- ok, plan id, preview (unchanged shape)
 state Previewed (rows; Confirm enabled)
 GetPlanTotals(plan id) -------------------> owner check, immediate reply
 <---- ok, download_bytes, size_change_bytes     (generation checked; ignored if the dialog moved on)
 Download and Disk usage lines appear
Confirm -> Execute(plan id) --------------> re-resolve with StoredPlan.request.providers, samePlan, commit
```

The totals call is issued from the same code path for every plan that reaches `Previewed` with action Install, Remove or InstallLocal (single install, remove, the AUR toolchain, dependency, local-install and cleanup plans, and the batch plans). It is never issued for an upgrade.

### 4.2 Nested (two rounds of questions)

Round 1 can report both editor and pager because libalpm continues with its default editor. Show only editor. Continue with `nano` returns the pager question again. Continue with `vi` instead returns a preview immediately. Independent questions also take one round each. The helper still returns every decision and rejects unused answers.

### 4.3 Round limit

The eighth `PreparePlan` of one install that is again a provider-only `NeedsDecision` ends in `Refused` with the mixed/limit form (section 8) instead of a ninth page. No ninth call, no `Execute`.

### 4.4 Cancel

On any choice page, Cancel or close calls `dismiss()`: back to `Idle`, round counter and answers dropped, no helper call. No plan exists because `NeedsDecision` creates none. A new install starts at round 1 with no answers.

### 4.5 Mixed refusal

A reply with a `Conflict` or `Replace` choice, with or without a `Provider` choice, ends in `Refused` with the conflict, replacement or mixed form. No page.

### 4.6 v5 helper

`PreparePlan` is sent without `providers`. A provider-only `NeedsDecision` triggers the probe, which answers 5, so the flow ends in `Refused` with the provider form (REQ-F-021). A successful preview is decoded as always. The `GetPlanTotals` call is answered with an unknown-method error, which the flow ignores: no totals lines, preview and Confirm unaffected.

### 4.7 Totals reply racing a state change

The reply carries the flow generation it was requested under. It is applied only while the flow is still `Previewed` for the same generation; after Confirm, Cancel, a close, a `tryAgain` or a new request it is dropped. A late reply never changes a state or enables a button.

## 5. Interfaces

### 5.1 D-Bus, protocol version 6

```
property ProtocolVersion u = 6

method PreparePlan
  in  action  s
  in  names   as
  in  options a{sv}      key "install_reason": s "dependency" (install only, ProtocolVersion 4)
                         key "providers": a{ss} (install only, ProtocolVersion 6)
  out status  (sasa(ssas))
  out plan_id s
  out preview (sa(sssss)a(sssss)a(sssss)a(sb)x)       // unchanged

method PrepareLocalPlan  (inputs and preview unchanged)

method GetPlanTotals                                   // new in 6
  in  plan_id         s
  out status          (sasa(ssas))                     // empty code on success; PlanNotFound or PlanExpired otherwise
  out download_bytes  t                                // sum of remaining download sizes; 0 for remove and local plans
  out size_change_bytes x                              // installed-size change, negative for a net removal
```

Version 6 comment: "6: version 5 plus the option "providers" of PreparePlan (install only) and the method GetPlanTotals. GetPlanTotals needs no authorization, changes nothing and answers at once; it answers only the owner of an unexpired plan, and gives PlanNotFound for an unknown or foreign plan and PlanExpired for an expired one." (REQ-F-011). `providers` inside `a{sv}` is a variant that holds an `a{ss}`. Because the interface only gains a member, the protocol_v1_signatures check passes unchanged; `scripts/check-helper-artifacts.py` adds `GetPlanTotals` to its expected method set and checks its single input `s`.

### 5.2 GUI side marshalling

`DBusTransactionService::preparePlan` builds `providers` explicitly, because a plain `QVariant(QMap<QString,QString>)` inside `a{sv}` is not guaranteed to marshal as `a{ss}`:

```cpp
QDBusArgument map;
map.beginMap(QMetaType::QString, QMetaType::QString);
for (const auto& [subject, chosen] : request.providers) { map.beginMapEntry(); map << QString::fromStdString(subject) << QString::fromStdString(chosen); map.endMapEntry(); }
map.endMap();
options.insert(QStringLiteral("providers"), QVariant::fromValue(map));
```

The key is sent only for `PlanAction::Install` with a non-empty map. A real-bus test (`dbus_transaction_service_test.cpp`) asserts the signature on the wire.

### 5.3 Domain and validation

```cpp
struct PlanOption { std::string key; std::optional<std::string> value;
                    std::optional<std::map<std::string,std::string>> map; bool operator==(const PlanOption&) const = default; };
struct PlanRequest { /* existing */ std::map<std::string,std::string> providers; /* in operator== */ };
inline constexpr std::string_view kProvidersOption = "providers";
inline constexpr std::size_t kMaxProviderAnswers = 32;
struct PlanTotals { std::uint64_t download_bytes = 0; std::int64_t installed_size_change = 0;
                    bool operator==(const PlanTotals&) const = default; };
// ResolvedPlan: std::optional<PlanTotals> totals;   // volatile, not in samePlan
```

`validateRequest` handling of key `providers`, each violation giving `InvalidArgument` whose names are the sanitized offending keys or values (`sanitizeOffendingValue`):

- (a) action `remove`: refused (the option is accepted only when `request.action == Install`);
- (b) `map` not set (the variant was a string or another type): the key is offending;
- (c) more than `kMaxProviderAnswers` entries;
- (d) an empty key or value, or one for which `isValidPackageName` is false.

A duplicate `providers` key cannot occur in `a{sv}`; a repeated option vector entry is refused like a repeated `install_reason`. The checks run in `PlanService::prepare` before the engine is called, so before libalpm is initialized.

### 5.4 `QuestionPolicy`

```cpp
void setProviderAnswers(const std::map<std::string, std::string>& answers);  // also resets the audit
[[nodiscard]] std::vector<std::string> providerAnswerViolations() const;     // sorted subjects, rules (e) and (f)
```

`handle`, case `ALPM_QUESTION_SELECT_PROVIDER` (computed per question, never cached; OQ-2):

1. Read the subject (`depend->name`) and the candidate names in libalpm order.
2. If the subject is a key of the answers: mark the key *asked*. Find the position of the value in the candidates. Found: `use_index = position`, mark the key *applied*, record no decision. Not found: `use_index = 0` and record the decision (the question stays unanswered).
3. If the subject is not a key: `use_index = 0` and record the decision, as today.
4. A decision identical (kind, subject, candidates) to one already recorded is not added again, because libalpm can ask the same question more than once in one `alpm_trans_prepare` (it re-resolves after removing conflicting targets); the GUI shows only the first outstanding subject.

Violations: a key that is *asked* but not *applied* is rule (e); a key that is not *asked* is rule (f). An answer is applied if it matched at least one question for its subject, so a second question for the same subject with different candidates (a versioned dependency) is a new `Provider` decision, not an error.

### 5.5 Totals in the resolver

```cpp
// plan_resolver.cpp, anonymous namespace
std::int64_t installedSize(alpm_pkg_t* package);   // max(alpm_pkg_get_isize, 0)
```

- All three set `plan.totals`.
- `buildInstallPlan`: `installed_size_change = sum(isize(added)) - sum(isize(local package of the same name, when one is installed))`; `download_bytes = sum(change.download_bytes)`.
- `buildLocalPlan`: the same, using the loaded file package's `isize` and the installed package of the same name. A local plan resolves with no sync database, so downloads are zero.
- `buildRemovalPlan`: `installed_size_change = -sum(isize(package in alpm_trans_get_remove))`, downloads zero.

Accumulation is in `std::int64_t`; package sizes are far below the overflow range.

### 5.6 Flow and controller API

```cpp
// transaction_flow.h
enum class FlowState { /* existing 11 */, ChoosingProvider };           // appended
enum class FlowAction { /* existing */, Continue };                      // appended
inline constexpr int kMaxProviderRounds = 8;
const std::vector<NeedsDecisionChoice>& TransactionFlow::providerChoices() const;   // valid in ChoosingProvider
void TransactionFlow::chooseProviders(const std::vector<std::pair<std::string,std::string>>& picks);
const std::optional<PlanTotals>& TransactionFlow::totals() const;        // empty until the reply, and on any failure

// TransactionController.h
enum class State { /* existing */, ChoosingProvider };  enum class Page { /* existing */, Choice };
Q_PROPERTY(QVariantList providerGroups READ providerGroups NOTIFY changed)   // [{subject, candidates:[{name, detail}]}]
Q_PROPERTY(QString totalsDownloadText READ totalsDownloadText NOTIFY changed)
Q_PROPERTY(QString totalsDiskText READ totalsDiskText NOTIFY changed)
Q_INVOKABLE void continueProviders(const QStringList& chosen);          // chosen[i] belongs to group i
using CandidateLookup = std::function<std::optional<holonight_packages_domain::SyncPackage>(std::string_view)>;
void setCandidateLookup(CandidateLookup lookup);
```

`TransactionMessages`:

```cpp
[[nodiscard]] QString failureText(const holonight_packages_domain::TransactionFailure& failure,
                                  holonight_packages_domain::PlanAction action, bool changed_empty);
[[nodiscard]] QString dataSizeText(qint64 bytes);   // QLocale::system().formattedDataSize
```

## 6. Where answers live, and the (e)/(f) validation point

The stored request carries the confirmed answers. For each applied answer, `QuestionPolicy` collects candidate package names in a set keyed by subject and resets the sets on new answers and execution retries. Successful installs copy them into `ResolvedPlan::provider_candidates`. During Execute, `samePlan` compares membership even if the selected provider survives. Order and volatile totals are ignored. Missing questions and invalid answers still become `PlanChanged` through `reresolutionCode`. The snapshot stays inside the helper.

The check sits in `Resolution::prepare()`, immediately after `alpm_trans_prepare` and its error mapping, before the decision handling:

```cpp
if (!failure || failure->code == TransactionErrorCode::NeedsDecision) {
  if (auto bad = session_->questions().providerAnswerViolations(); !bad.empty())
    failure = refuse(TransactionErrorCode::InvalidArgument, sanitized(bad));
}
```

Rationale: (f) is only meaningful when libalpm ran its dependency resolution to the end. When `prepare` failed for another reason (for example `PackageNotFound`), questions may not have been raised, so that refusal stands and the answers are not judged. When the prepare step succeeded or ended in a decision, every question has been raised, so (e) and (f) are decidable, and `InvalidArgument` takes precedence over `NeedsDecision` (a request with a bad answer is invalid whatever else is open). The failure paths of `prepare()` already release the transaction. For `InstallLocal` and remove the map is empty, so nothing is checked.

Journal: one line per applied answer, subject and chosen name only (`provider answer applied: <subject> -> <name>`), through the existing `LogSink`.

## 7. State machine changes (`TransactionFlow`)

New state `ChoosingProvider` (dialog open, no plan id, `closable()` true, `allowNewRequest()` false, `actions()` = {Continue, Cancel}, `closeRequested()` = `AcceptNow`, `dismiss()` -> Idle without a service call).

Totals: on entering `Previewed` for an Install, Remove or InstallLocal plan, `startTotals()` clears `totals_` and calls `service_.planTotals(plan_id, cb)` once; `cb` is generation-checked and applies the reply only in `Previewed` (section 4.7), then notifies. Any error leaves `totals_` empty. `confirm()` and `dismiss()` need no totals handling beyond the generation bump they already do.

Fields: `bool choice_allowed_` (set only by `request()` for action `Install`, reset by `requestPlan`, `requestUpgrade`), `int provider_rounds_`, `std::vector<NeedsDecisionChoice> provider_choices_`. `request_.providers` is kept across `clearRequestData()`; the counter and the answers are reset only by `request()` (a new install), `requestPlan()`, `requestUpgrade()` and `dismiss()` reaching Idle.

Transitions:

- A new install clears answers and starts at zero. Only `startPrepare()` increments the count immediately before each single-install dispatch, including Continue and Try again.
- `onPrepared`, refusal with code `NeedsDecision`, `choice_allowed_`, every choice of kind `Provider`, at least one choice: if `provider_rounds_ >= kMaxProviderRounds` -> `Refused` with the failure unchanged (mixed/limit form); otherwise stay in `Preparing`, call `service_.queryProtocolVersion(ProbeMode::NoAutoStart, ...)`, and on the reply (generation-checked like every callback) enter `ChoosingProvider` when the version is 6 or more, else `Refused` (provider form). A failed probe is `Refused` as well.
- `chooseProviders(picks)` requires one valid pick for the displayed subject and room for another preparation. Merge it into `request_.providers` and call `startPrepare()`.
- Retry preserves answers. After eight calls, hide Try again and reject direct retries, including Busy and expiry. A successful eighth preview remains confirmable.

`TransactionController::onFlowChanged` computes `providerGroups` once on entering the state (name, and detail "repository version" plus description from the lookup, or only the name when the lookup returns nothing or no lookup is set). `Page::Choice` maps from `ChoosingProvider`. `watchPlan` treats `ChoosingProvider` as not terminal (never reached from `requestPlan`).

## 8. Message table and wording (OQ-6)

Added to `TransactionMessages.cpp` (`QT_TRANSLATE_NOOP`, context `TransactionMessages`; `%1`, `%2` are plain text, REQ-F-049):

| Form (REQ-F-022) | Text |
|---|---|
| Conflict, one choice | `%1 conflicts with installed %2. Use pacman for it. Nothing was changed.` (`%1` = `candidates[0]`, `%2` = `candidates[1]`) |
| Replacement, one choice | `%2 replaces installed %1. Use pacman for it. Nothing was changed.` (`candidates` = {old, new}) |
| Provider, one choice | `%1 can be provided by more than one package: %2. Use pacman for it. Nothing was changed.` (`%1` = subject, `%2` = candidates joined with ", ") |
| Mixed, limit, or several choices | `The change needs several decisions: %1. Use pacman for it. Nothing was changed.` (`%1` = clauses joined with "; ") |
| Clause: conflict | `%1 conflicts with installed %2` |
| Clause: replacement | `%2 replaces installed %1` |
| Clause: provider | `%1 has several providers (%2)` |

The existing generic `NeedsDecision` entry is reworded to "The change needs a decision that this app does not make. Use pacman for it. Nothing was changed." and is used only when the failure has no choices (libalpm's bare `ALPM_ERR_CONFLICTING_DEPS`). `failureText(const TransactionFailure&, ...)` selects: one choice -> its form; several choices -> mixed; none -> generic; the limit case has provider choices only and several or one, so a single-choice limit hit uses the provider form and a multi-choice hit uses the mixed form (the text names every choice either way, REQ-F-018). Controller `message()` calls this overload for `Refused` and `Failed`, so the build, batch and upgrade flows get the same texts (OQ-9).

Totals (context `TransactionController`):

| Line | Text | Rule |
|---|---|---|
| Download | `Download: %1` | `%1` = `dataSizeText(download_bytes)`, shown when `> 0` (from the `GetPlanTotals` reply) |
| Download, install only | `Nothing to download` | `download_bytes == 0` and action `Install` (REQ-F-024) |
| Download, remove and local | none | `download_bytes == 0` for `Remove` and `InstallLocal` |
| Disk usage, grow | `Disk usage: +%1` | change `> 0` |
| Disk usage, shrink | `Disk usage: \u2212%1` | change `< 0`, `%1` formatted from the absolute value |
| Disk usage, zero | `Disk usage: %1` with `dataSizeText(0)` | no sign (REQ-F-025) |

While the `GetPlanTotals` reply is pending, and when it failed or never comes (a v5 helper), `flow_.totals()` is empty, both properties are empty and the page hides both labels; the preview and Confirm do not depend on them.

## 9. QML (REQ-F-014, REQ-NF-006)

`TransactionProviderChoicePage.qml` follows `TransactionConfirmPage.qml`: `required property TransactionController controller`, title (`HnLabel`, role Title), an explanatory `HnLabel` ("This package needs one of several alternatives. Pick the one to install."), a `ListView` over `controller.providerGroups` whose delegate is a `ColumnLayout` with the subject label and a `Controls.ButtonGroup` of `Controls.RadioButton` (qualified `QtQuick.Controls as Controls`, shared Holonight style; the first candidate `checked: true`). A radio's text is the name; a caption `HnLabel` below it shows `detail` (repository, version, description) when present. Colours come from `HoloniightPalette` tokens only (`textPrimary`, `textSecondary`, `textMuted`), selection and focus from the style, no fixed hue (theme-usage rules). The page keeps the pointer-free rule for tests: no automation. `TransactionActionRow.qml` gets `transactionContinueButton` (visible when `actions` contains `"continue"`, `highlighted: true`), next to the existing Cancel button, which calls `dismiss()`. Continue calls `controller.continueProviders(chosen)`, where `chosen` is a list containing the one checked name. `TransactionDialog.qml` adds `case TransactionController.Choice: return choicePage`. `TransactionConfirmPage.qml` adds two `HnLabel`s (`objectName` `transactionDownload` and `transactionDiskUsage`, caption role, `textSecondary`, `visible` when non-empty) between the hook list and the expiry line. The dialog width stays 520.

## 10. Test plan

Fixture: reuse `FixtureRoot` and `RepoBuilder` (`tests/support/fixture_root.h`, `repo_builder.h`) and `PackageSpec` (`provides`, `depends`, `files` whose content lengths define the installed size). New in `tests/support/fixture_root.{h,cpp}`: `std::string localDbDigest() const`, a SHA-256 over the sorted relative paths and contents under `db/local` (OQ-10). New header `tests/transaction/provider_fixtures.h` with two builders on `RepoBuilder`:

- two-provider world: `okular` depends on `qt6-multimedia-backend`; `qt6-multimedia-ffmpeg` and `qt6-multimedia-gstreamer` both `provides = {"qt6-multimedia-backend"}`, in that order in the database;
- In the nested world, `tool` needs an `editor`. The default `nano` needs a `pager` provided by `less` or `most`. The alternative `vi` has no dependencies.

| REQ | Test file and case |
|---|---|
| F-001 | `tests/helper/helper_dbus_test.cpp`: install with `providers` and `install_reason` returns a plan; `remove` with `providers` returns `InvalidArgument`. `tests/domain/transaction_request_test.cpp`: `validateRequest` cases. |
| F-002 | `tests/transaction/plan_resolver_test.cpp`: two-provider world, no answers -> `NeedsDecision`; answer gstreamer -> plan has gstreamer and not ffmpeg; answer ffmpeg -> ffmpeg. `tests/transaction/execution_test.cpp`: `Execute` installs the chosen one only (`world_.isInstalled`). `tests/transaction/question_policy_test.cpp`: index selection, decision de-duplication. |
| F-003 | `plan_resolver_test.cpp`: one `Provider` choice, candidate order, no plan; `localDbDigest()` unchanged. |
| F-004 | `execution_test.cpp`: second candidate prepared and executed; after the repository is rebuilt so that the candidate set changes, `Execute` returns `PlanChanged`, nothing installed. |
| F-005 | `plan_resolver_test.cpp`: nested world, three calls (none, first answer, both). |
| F-006 | `plan_resolver_test.cpp` (e) and (f), the (e) case with a real package that does not provide the subject and with an unknown name; `transaction_request_test.cpp` (b), (c) with 33 entries, (d); `helper_dbus_test.cpp` (a); every case compares `localDbDigest()`. |
| F-007 | `plan_resolver_test.cpp`: the gstreamer row is a `ChangeKind::Dependency` with the usual fields; `wire_types_test.cpp` shows it in `dependencies`. |
| F-008, F-010 | `plan_resolver_test.cpp`: `plan.totals->installed_size_change` of a 1000-byte target with a 500-byte dependency is 1500; of a removal of 300 bytes is -300. `local_install_test.cpp`: local upgrade 400 -> 700 gives 300; one 2048-byte package gives 2048, downloads 0. `plan_service_test.cpp` and `local_plan_service_test.cpp`: `PlanService::planTotals` returns the stored values. `helper_dbus_test.cpp`: `GetPlanTotals` over the bus returns the same values, also while another plan is executing. The worlds use `files` of exact content sizes. |
| F-009 | `plan_resolver_test.cpp`: remaining downloads 100 + 250 give 350, packages already in the cache give 0. `tests/policy/test_helper_artifacts.py` and `helper_contract_test.cpp`: the `PreparePlan` and `PrepareLocalPlan` preview types are unchanged and the unchanged `protocol_v1_signatures.txt` passes. |
| F-011 | `helper_dbus_test.cpp`: `ProtocolVersionIsFive` becomes `ProtocolVersionIsSix`. `tests/policy/test_helper_artifacts.py` and `scripts/check-helper-artifacts.py`: the version comment names `providers` and `GetPlanTotals`, and the method set. |
| F-012 | `helper_dbus_test.cpp`: `providers` map with a 255-character key and value arrives intact; `GetPlanTotals` reply with a negative size change and a download above 2^32 arrives intact. `tests/apps/helper_wire_test.cpp`: `decodeTotalsReply`. |
| F-027 | `plan_service_test.cpp` (fake clock and fake identities): unknown id, another caller's plan and an expired plan return `PlanNotFound`, `PlanNotFound` (equal to the unknown reply) and `PlanExpired`; repeated calls until one second before the expiry leave the expiry unchanged; `planCount()` and `slotBusy()` unchanged. `helper_dbus_test.cpp`: the same over the bus with a second connection. |
| F-013, F-014, F-016 to F-020 | New `tests/application/transaction_flow_provider_test.cpp` with `FakeTransactionService`: all-provider reply with version 6 -> `ChoosingProvider`; mixed -> `Refused`; version 5 -> `Refused`; nested requests carry 0, 1, 2 entries and the same target; eight rounds then the refusal and no ninth `Prepare`; Cancel records no call; `Execute` only after Confirm with the last plan id. `tests/transactions/transaction_controller_test.cpp`: group order and first-candidate preselection data; the state/page counts 11 -> 12 and 5 -> 6. |
| F-015 | `transaction_controller_test.cpp` with a lookup that knows one candidate: metadata for the first, bare name for the second; empty lookup -> names only. `tests/apps/explore_model_test.cpp`: `findPackage`. |
| F-021, F-022 | `tests/apps/transaction_messages_test.cpp`: the four forms and clauses, exact strings of the SPEC examples, placeholders present. `transaction_controller_test.cpp`: the refusals. |
| F-023 to F-025 | `transaction_controller_test.cpp` with `FakeTransactionService` (`planTotals` held until released): Previewed with Confirm enabled and no lines; after the reply 1048576 and 2048, a removal with -2048, zero download, zero change; replies `PlanNotFound`, bus error and `Rejected` leave the lines out; a reply after dismiss, confirm or a new request is dropped. |
| F-026 | `transaction_controller_test.cpp`: version 5 (probe answers 5, `planTotals` answers `Rejected`): refusal for a provider-only decision, preview without lines, no request with `providers`. `tests/helper_client/dbus_transaction_service_test.cpp` with `fake_helper_object.h` extended with a `protocolVersion` and a `GetPlanTotals` handler or none (unknown method): the call is sent without auto start to the plan's owner and the error decodes to `Rejected`. |
| C-001 | `tests/application/build_flow_test.cpp`, `batch_flow_test.cpp` and the plan-request tests: a provider-only `NeedsDecision` in each AUR plan shows the refusal and records no request with `providers` (`FakeTransactionService` call log, `request.providers` empty). |
| NF-001 | `plan_resolver_test.cpp`: the same request twice, equal previews and candidate order. |
| NF-002, NF-003, NF-005 | Existing policy checks (`tests/policy/test_layering_policy.py`, `test_helper_artifacts.py`, the link-list check) must pass unchanged; no polkit file is edited. |
| NF-006 | `tests/runtime/test_transaction_dialogs.cpp`: a new case renders two successive choice pages, and the confirmation with both lines, in both runtime styles; `task qml-lint`. |
| NF-007 | Gates: `task format-check`, `task tidy`, `task qml-lint`, `task test`, `task check`. |

All transaction tests run only on fixture roots with `file://` repositories; none automates pointer or focus input (REQ-NF-004).

## 11. Documentation

- `apps/helper/README.md`: version 6 (option `providers`, `a{ss}`, install only, validation rules (a) to (f), plan-stored answers and `PlanChanged`; the method `GetPlanTotals`, its owner-only rule and codes).
- `apps/packages/README.md`: "How a change runs" gets the choice page, the refusal forms and the totals lines.
- `apps/helper/dbus/org.holonight.PackageHelper1.xml`: comments (REQ-F-011); `scripts/check-helper-artifacts.py` expected method set. `tests/helper_client/protocol_v1_signatures.txt` is not edited.
- Amendment notes (REQ-C-002) in `docs/sdd/package-helper-transactions/SPEC.md` (REQ-F-002, REQ-F-016, REQ-F-024, REQ-F-053), `docs/sdd/gui-package-transactions/SPEC.md` (REQ-F-003, REQ-F-007, REQ-F-048, REQ-C-002). Historical SDDs otherwise stay. system-upgrade REQ-C-002 is not amended.
- `AGENTS.md`: the sentence on "install and remove one package at a time" gains "with the provider choices of a single install passed as the `providers` option".

## 12. Answers to open questions

1. **Storage and comparison.** The answers are `PlanRequest::providers`. The request is stored in `StoredPlan::request` and given to `engine.execute`, so `ExecutionDriver` re-resolves with the same map. The comparison includes candidate sets in `samePlan` (REQ-F-043 to 045); an answer that is no longer possible or no longer asked is rule (e)/(f) `InvalidArgument`, which `reresolutionCode` turns into `PlanChanged` (F-2, F-3, section 6).
2. **Candidate to index.** The index is recomputed at every question, in `QuestionPolicy::handle`, by finding the chosen name in that question's candidate list. Nothing is cached across questions or resolutions; the same subject asked twice with the same candidates gets the same index, and with different candidates is a new decision (section 5.4).
3. **Totals and option handling.** The resolver computes `PlanTotals` (section 5.5) into `ResolvedPlan::totals`; it is stored in `StoredPlan::plan` and read by `PlanService::planTotals` for `GetPlanTotals(s) -> (status, t, x)`. The preview is unchanged. Option handling is `PlanOption::map` plus `validateRequest`, section 5.3.
4. **Version before use.** No decoding depends on the version. The flow uses the existing `queryProtocolVersion(ProbeMode::NoAutoStart)` once, on a provider-only `NeedsDecision`, to decide between the page and the refusal, so `providers` is sent only after a version of 6 or more was seen. `GetPlanTotals` needs no probe: a v5 helper answers it with an unknown-method error, which is treated as "no totals".
5. **Catalog metadata.** `ExploreModel::findPackage(name)` over its in-memory `ExploreIndex`, passed to the controller as `CandidateLookup`. It runs on the GUI thread when the page is built, returns nothing while the index is loading, and never waits. With a name in several repositories the first match in index order is shown (the index order is unspecified, so the detail may differ from the repository libalpm picks; risk R-6).
6. **Wording.** Section 8.
7. **Size formatting.** `transaction_messages::dataSizeText(qint64)` wraps `QLocale::system().formattedDataSize`; the upgrade preview's `downloadText`/`sizeChangeText` are changed to call it, with unchanged output, so both previews share one function.
8. **Round counter.** In `TransactionFlow` (`provider_rounds_`, limit `kMaxProviderRounds = 8`). It is reset by `request()`, `requestPlan()`, `requestUpgrade()` and by `dismiss()` reaching Idle, which is what Cancel and a closed dialog call.
9. **Other flows.** They are not changed: their refusals reach `Refused` and `TransactionController::message()`, which now calls the shared `failureText(const TransactionFailure&, ...)`. The page is gated by `choice_allowed_`, set only by `request()`.
10. **Fixtures and checksum.** Section 10: `provider_fixtures.h` on `RepoBuilder`, and `FixtureRoot::localDbDigest()`.

## 13. Spec issues found

Status after the SPEC revision of 2026-12-25 (the spec owner chose the additive method).

- **S-1. The preview carries no per-change download bytes (old REQ-F-009 premise). Resolved.** The SPEC now has `GetPlanTotals` return both totals (REQ-F-008, REQ-F-009, REQ-F-010).
- **S-2. Twelve flow states (gui-package-transactions REQ-F-007). Accepted into REQ-C-002.** The twelfth state is `ChoosingProvider`; the existing test asserting 11 states and 5 pages is updated to 12 and 6.
- **S-3. Append-only protocol rule (system-upgrade REQ-C-002). Avoided.** Only a method is added; the preview types and `protocol_v1_signatures.txt` are unchanged.
- **S-4. Signature break for older clients. Avoided.** No existing signature changes, so a running v5-shaped GUI keeps working against a v6 helper; it just never sends `providers` or calls `GetPlanTotals`.
- **S-5. Read-only expiry.** Const `PlanStore::lookup` checks ownership before expiry and never discards. An expired plan remains available for normal cleanup by Execute, cancellation, sweep or disconnect. Only the consuming `find` discards on expiry.

## 14. Key decisions

- **D-1. Answers in `PlanRequest`, applied in `QuestionPolicy`.** One place, shared by preview and re-resolution, and it needs no store change. Rejected: a separate "answers" side table keyed by plan id (a second source of truth that `Execute` could forget).
- **D-2. Index by name at the question.** libalpm's index is valid only for that question; the name is stable across databases of different ordering.
- **D-3. A map type in `PlanOption`, not a stringly encoded value.** Keeps the grammar checks on the real names and keeps `a{ss}` on the wire as the SPEC requires.
- **D-4. The helper computes the totals once, at prepare time, and stores them with the plan.** It owns libalpm and sees removals, local files and installed packages. Rejected: GUI-computed sizes from the catalog (it lacks local files and removals, and would drift from the plan); recomputing at `GetPlanTotals` time (a second libalpm session for a read).
- **D-5. Rules (e)/(f) judged only after a complete resolution.** Avoids false `InvalidArgument` when another refusal stopped the resolution first.
- **D-6. The preview is not touched.** The totals come through an additive method, so the protocol stays append-only, no second preview shape or decoder exists, and no reply-signature sniffing is needed.
- **D-7. A twelfth state and a sixth page.** The choice page is a distinct step with its own actions and no plan; folding it into `Refused` would hide actions and break the "Refused has no input" invariant.
- **D-8. `GetPlanTotals` is an additive, owner-only method that reuses `Execute`'s ownership check.** It is read-only, never blocks on the work slot, and does not extend the expiry.
- **D-9. Eight rounds in the GUI.** The helper stays stateless between rounds; a bound in the helper would need state.
- **D-10. The totals call never gates the preview.** It runs after `Previewed`, and every failure means "no lines".

## 15. Alternatives considered

- **Totals in the preview tuple** (append `t` and `x` to `(sa(sssss)a(sssss)a(sssss)a(sb)x)`). Rejected: it changes the out type of `PreparePlan` and `PrepareLocalPlan`, which breaks the append-only rule (system-upgrade REQ-C-002, `protocol_v1_signatures.txt`); a running v5-shaped GUI would get `NoReply` for every preview after a helper upgrade; and the GUI would need a second decoder (`PreviewWireV5`) and a way to choose it from the reply signature.
- **Per-item download size in `(sssss)`.** Rejected: also a signature change, on a structure shared by all rows.
- **Extra target with `install_reason`** (send the chosen provider as a second name): changes the install reason semantics, the plan's targets and the "one name" request shape, and hides which dependency the choice was for. Rejected.
- **Auto default** (answer index 0 as pacman does): the user chose "ask, default preselected"; silent choice is the status quo and the reason for this cycle.
- **GUI-computed `isize`:** see D-4.
- **A separate `SelectProviders` method:** a stateful call between two plans, a second authorization surface and new state in the store. The option keeps the helper stateless and the confirmation unchanged.

## 16. Risks

- **R-1. Totals reply racing a state change.** A late reply could land after Confirm, Cancel or a new request. Mitigation: generation check and the `Previewed`-only rule (section 4.7), with a controller test.
- **R-2. Nested-question loops.** A pathological repository could raise a new question per round. The eight-round bound ends it with a refusal; nothing is changed at any point.
- **R-3. Repeated questions in one resolution.** libalpm may ask the same question more than once; answers are idempotent and decisions de-duplicated (section 5.4).
- **R-4. Candidate order.** The order comes from libalpm and is stable for equal databases (REQ-NF-001). Between rounds a database sync can change it; the GUI keys picks by name, not index, and `Execute` validates against the databases at that time, so the worst case is `PlanChanged`.
- **R-5. Skew during deployment.** New GUI with a v5 helper: no `providers` is sent, the page is never shown, `GetPlanTotals` fails as an unknown method and no totals lines appear (one wasted call per preview). New helper with a v5 GUI: nothing breaks; the GUI shows no totals and never offers the choice page.
- **R-6. Catalog and libalpm can disagree** on which repository's package is meant when the same name exists in two repositories (display only; the install uses libalpm's choice).
- **R-7. Conflict wording.** The conflict form assumes `candidates[0]` is the incoming package and `candidates[1]` the installed one (libalpm's `package1`/`package2`). A conflict between two targets would read "installed" wrongly; the fixture test pins the common case.
- **R-8. Probe after helper idle exit.** The probe uses `NoAutoStart`; if the helper has already exited the flow shows the provider refusal. The helper's idle timeout is far longer than the gap. The totals call also uses no auto start, so a helper that exited loses the plan anyway and the lines are omitted.
- **R-9. Totals can go stale.** They are computed at prepare time; if the databases change before `Execute`, `Execute` ends in `PlanChanged` anyway, so a stale line is never confirmed.

## 17. Implementation order (provider before consumer)

- **A. Domain and core.** `PlanRequest::providers`, `PlanOption::map`, validation, `PlanTotals`, stage-two order; `QuestionPolicy`, `PlanResolver` checks and totals; fixture builders and `localDbDigest()`; transaction and domain tests. Gate: `test_holonight_transaction`, domain tests.
- **B. Helper.** `PlanService::planTotals`, `GetPlanTotals` in the XML, adaptor and `HelperService`, option parsing, `kProtocolVersion = 6`, artifact script method set; plan-service, helper-bus and artifact tests; helper README.
- **C. GUI client.** `TransactionService::planTotals`, `decodeTotalsReply`, `DBusTransactionService` (`planTotals`, `providers` marshalling), `fake_helper_object` handler and version, `FakeTransactionService`; client tests.
- **D. Flow, controller, messages, explore lookup.** State machine, round limit, totals request, texts, properties; flow, controller, messages and explore-model tests.
- **E. QML and runtime acceptance.** Choice page, confirmation lines, Continue button; runtime dialog tests; `task qml-lint`.
- **F. Docs and gates.** App README, amendment notes, `task format-check`, `task tidy`, `task test`, `task check`, `task check:integration`. The live gate (REQ-C-003) runs from the umbrella session.

Commit boundaries follow Conventional Commits per group; no commit is made without a request.
