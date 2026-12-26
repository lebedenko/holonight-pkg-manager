# Install provider choice — SPEC (HoloNight Packages)

Status: Draft, revised 2026-12-25 (totals through GetPlanTotals). Requirements are written in EARS. This SPEC states what the single-package install must do when libalpm finds a choice of provider, and what the install and remove previews must show in totals. It amends the helper transaction contract (`docs/sdd/package-helper-transactions/SPEC.md`) and the GUI transaction contract (`docs/sdd/gui-package-transactions/SPEC.md`). Where this cycle changes one of their requirements, the text says so and cites it as "package-helper-transactions REQ-F-NNN" or "gui-package-transactions REQ-F-NNN". It does not fix class names, file layouts, the way the totals are stored or the message wording table. Those are settled by Design and recorded under "Open questions for design". No open question changes a requirement.

Template labels: **[U]** Ubiquitous, **[E]** Event-driven, **[S]** State-driven, **[O]** Optional feature, **[X]** Unwanted behaviour (the "If…, then…" template). Requirement IDs: `REQ-F` functional, `REQ-NF` non-functional, `REQ-C` constraints.

## Overview

Installing `okular` from Explore fails today with the generic `NeedsDecision` message. Its dependency, the virtual `qt6-multimedia-backend`, has two providers, `qt6-multimedia-ffmpeg` and `qt6-multimedia-gstreamer`. libalpm asks which provider to use. The helper refuses the plan, because it does not make that choice, and the app says only "The change needs a choice (provider, replacement or conflict) that this app does not make. Use pacman for it." pacman would ask and default to the first provider.

The install and remove previews also show no totals, and the preview carries no field from which the GUI could compute them. The user cannot see how much will be downloaded or how much disk space the change adds or frees.

This cycle does two things:

1. A single-package install that needs a provider choice asks the user, with the first provider preselected, instead of refusing. The helper gets the chosen providers as an explicit option, and the plan stays a reviewed preview with the same confirmation as today.
2. The install and remove previews show a download total and an installed-size change, both computed by the helper and returned by the new read-only method `GetPlanTotals`, so that the preview signatures do not change.

Conflicts and replacements are not resolved by this cycle. They keep a refusal, with a better message that names the packages.

Flatpak and AppImage are not part of this feature.

## Scope

In scope:

- The helper's `PreparePlan` option `providers`, its validation and its answers during resolution (protocol version 6).
- The provider choice for a single official-package install started from Explore or Installed.
- The new helper method `GetPlanTotals` (protocol version 6): the download total and the installed-size change of a prepared install, remove or local-install plan. The preview signatures of `PreparePlan` and `PrepareLocalPlan` do not change.
- The refusal text for conflict and replacement decisions, and for any `NeedsDecision` the GUI does not resolve.
- The GUI version-skew rules for helpers older than protocol version 6.
- The acceptance gates, the user documentation and the live gate.

## Non-goals and scope limits

- AUR build plan (a), the batch plan (a), plan (b) (local-package installs) and the cleanup plan do not get the choice page in this cycle. They keep the refusal, with the improved message. A later cycle may reuse the helper option.
- Resolving conflicts or replacements. No removal happens inside an install plan.
- System upgrade. It already has its own preview and replacement handling, and it is not changed.
- Choosing optional dependencies.
- Changes to polkit actions, to the confirmation expiry, or to the preview's download-size equality rule.
- Flatpak and AppImage.
- Remembering a provider choice across sessions.

## Glossary

- **Provider question**: the libalpm question `ALPM_QUESTION_SELECT_PROVIDER`, raised for a dependency that several packages provide.
- **Provider choice**: a `NeedsDecisionChoice` of kind `Provider`: its subject (the dependency name libalpm asks for) and its candidates (the providing package names, in libalpm order).
- **Candidate**: one package name in a provider choice. Its position in the list is its index.
- **Providers option**: the `PreparePlan` option key `providers`. It maps a subject to the chosen candidate name.
- **Round**: one `PreparePlan` request of a single install, made by the GUI for one target.
- **Choice page**: the dialog page that asks the user for the first unanswered provider choice of a round.
- **Download total**: the sum of the remaining download sizes of the packages of a plan, in bytes, as `GetPlanTotals` returns it.
- **Disk-usage change**: the signed sum of installed-size changes of a plan, in bytes, as `GetPlanTotals` returns it.
- **GetPlanTotals**: the owner-only, read-only helper method `GetPlanTotals(plan_id)` that returns the two totals of a prepared plan.
- **Single install**: the GUI's one-package install request from Explore or Installed. It is `PreparePlan` with action `install`, one name and no `install_reason` option.

## Requirements

### 1. Helper: provider answers

### REQ-F-001: The providers option is recognised for install [E]
**Statement:** When `PreparePlan` receives action `install` and the option key `providers` with a value of D-Bus type `a{ss}`, the helper shall use the entries as provider answers during resolution. The key `providers` may be combined with the option `install_reason`. The key is recognised only in protocol version 6 (REQ-F-011).
**Acceptance:**
- A wire test sends `PreparePlan` with action `install`, options `providers` = `{"qt6-multimedia-backend": "qt6-multimedia-gstreamer"}` and `install_reason` = `dependency`, and receives a plan, not `InvalidArgument`.
- The same test run with action `remove` and the same `providers` option is refused with `InvalidArgument` (REQ-F-006 (a)).

### REQ-F-002: A provider answer selects the candidate by index [E]
**Statement:** When the helper resolves an install and libalpm raises a provider question for a dependency whose subject is a key of `providers`, the helper shall answer the question with the index, among libalpm's candidates for that question, of the package named by the value. A provider question whose subject is not a key of `providers` is handled by REQ-F-003.
**Acceptance:**
- A fixture root under a temporary directory, with a file:// repository in which `qt6-multimedia-ffmpeg` and `qt6-multimedia-gstreamer` both provide `qt6-multimedia-backend`, and `okular` depends on it: `PreparePlan` with no `providers` returns `NeedsDecision` (REQ-F-003), and with `providers` set to `qt6-multimedia-gstreamer` returns a plan whose dependency installs contain `qt6-multimedia-gstreamer` and not `qt6-multimedia-ffmpeg`.
- With the first candidate chosen, the plan contains `qt6-multimedia-ffmpeg`.
- `Execute` of the plan of the previous case installs the chosen provider and leaves the other absent from the local database.

### REQ-F-003: An unanswered provider question is a Provider choice [E]
**Statement:** When a provider question is raised for a subject that is not a key of `providers`, the helper shall record a `NeedsDecision` choice of kind `Provider`, with the subject and the candidates in libalpm order, answer the question with a non-acting answer and fail the request with `NeedsDecision` as today (package-helper-transactions REQ-F-024, REQ-F-053). The helper shall create no plan.
**Acceptance:**
- The two-provider fixture of REQ-F-002 with no `providers` option returns `NeedsDecision` with one `Provider` choice, subject `qt6-multimedia-backend` and candidates `qt6-multimedia-ffmpeg`, `qt6-multimedia-gstreamer` in that order, and no plan id.
- The local database is unchanged after that reply.

### REQ-F-004: Plans keep the provider answers and Execute re-resolves with them [E]
**Statement:** When a plan is created with provider answers, the helper shall store the answers with the plan. When `Execute` is authorized, the helper shall re-resolve the request with the same answers and compare the result, including the set of candidate package names per answered subject, under the amended plan equality and plan-changed rules (package-helper-transactions REQ-F-043, REQ-F-044, REQ-F-045).
**Acceptance:**
- A test prepares a plan with the second candidate chosen, then `Execute` installs the second candidate and the result matches the preview.
- Adding a candidate, removing a selected or unselected candidate, or eliminating the question gives `PlanChanged` before commit and leaves the local database unchanged. Reordering and volatile totals alone preserve equality.

### REQ-F-005: A nested provider question needs another round [S]
**Statement:** While a choice of a round changes the set of questions that libalpm raises, the helper shall report each new provider question as a `NeedsDecision` choice of kind `Provider`, as in REQ-F-003, and shall not treat an earlier answer as a choice for it.
**Acceptance:**
- A fixture in which choosing provider `A` of one virtual dependency makes a second dependency, which has two providers, appear in the resolution: the first `PreparePlan` with no answers returns `NeedsDecision` for the first subject and any speculative follow-up questions; the second, with the first answer, returns `NeedsDecision` for the second subject; the third, with both answers, returns a plan.

### REQ-F-006: Invalid provider options are refused before any change [X]
**Statement:** If `PreparePlan` receives a `providers` option that violates any of the following rules, then the helper shall return `InvalidArgument`, shall create no plan, and shall leave the installed set and the local database unchanged:
(a) the action is `remove`;
(b) the value is not of D-Bus type `a{ss}`;
(c) the map has more than 32 entries;
(d) a key or a value is empty or violates the name grammar of package-helper-transactions REQ-F-013;
(e) after resolution, a value is not among the candidates of libalpm's provider question for its key;
(f) after resolution, a key is one for which libalpm raised no provider question during that resolution.
Rules (a) to (d) are checked before libalpm is initialized; rules (e) and (f) are checked after the resolution of the request.
**Acceptance:**
- One test per rule (a) to (f), each asserting `InvalidArgument` and no plan id. For rule (e), the value is a package in the fixture repository that does not provide the subject, and, in a second case, a name not in any repository. For rule (f), the key is a name no dependency of the request has as a provider question.
- A test with 33 valid entries returns `InvalidArgument`.
- The local database checksum is the same before and after each refused case.

### REQ-F-007: The preview of a provider answer is an ordinary dependency change [E]
**Statement:** When a plan contains a dependency installed because of a provider answer, the helper shall list it in the preview as a dependency install, exactly as any other dependency install. The preview shall carry no provider-specific marker.
**Acceptance:**
- The preview of the two-provider fixture with `qt6-multimedia-gstreamer` chosen lists `qt6-multimedia-gstreamer` among the dependency installs, and its row has the same shape as an ordinary dependency row.

### 2. Helper: plan totals and protocol version 6

### REQ-F-008: GetPlanTotals returns the installed-size change [E]
**Statement:** When `GetPlanTotals` is called with the id of a plan that exists, is not expired and is owned by the caller, the helper shall return an empty status and one signed 64-bit value with the installed-size change in bytes. The change is the sum, over every install and upgrade in the plan, of the installed size of the new package, minus the sum, over every removal, upgrade and replacement, of the installed size of the package it replaces or removes. It is negative for a net removal. The method is `GetPlanTotals(in s plan_id, out (sasa(ssas)) status, out t download_bytes, out x size_change_bytes)`. The values are computed by the resolver at preparation and stored with the plan. The method needs no authorization, changes no state and does not touch the busy flag or the plan's expiry.
**Acceptance:**
- A fixture install of a target with installed size 1000 bytes and one missing dependency with installed size 500 bytes: `GetPlanTotals` returns `size_change_bytes` exactly 1500.
- A fixture removal of a package with installed size 300 bytes returns exactly -300.
- A fixture `PrepareLocalPlan` that upgrades an installed package of installed size 400 to a built file of installed size 700 returns exactly 300. (A single install never upgrades: an install that would upgrade installed packages is refused, package-helper-transactions REQ-F-024 unchanged.)
- A call while another plan is executing is answered at once with the values.

### REQ-F-009: GetPlanTotals returns the download total; the preview signature is unchanged [U]
**Statement:** `GetPlanTotals` shall return `download_bytes` as an unsigned 64-bit value, the sum of the remaining download sizes of the plan (zero for a package already in the cache, for a removal and for a local plan). The preview out type of `PreparePlan` and `PrepareLocalPlan` shall stay `(sa(sssss)a(sssss)a(sssss)a(sb)x)`, so the interface stays append-only (system-upgrade REQ-C-002).
**Acceptance:**
- A fixture install whose packages have remaining download sizes 100 and 250 returns `download_bytes` exactly 350; a fixture with the packages already in the cache returns 0.
- The XML diff of this cycle shows the preview types of `PreparePlan` and `PrepareLocalPlan` unchanged, and the protocol_v1_signatures check passes with its file unchanged.

### REQ-F-010: The totals exist for local plans [E]
**Statement:** When a plan was prepared by `PrepareLocalPlan`, `GetPlanTotals` shall return the totals of REQ-F-008 and REQ-F-009 for it. `PrepareLocalPlan` itself is unchanged.
**Acceptance:**
- A local-install test with one built package of installed size 2048 bytes returns `size_change_bytes` exactly 2048 and `download_bytes` 0 for an install of that package with no dependencies.

### REQ-F-011: Protocol version 6 [U]
**Statement:** The helper shall report `ProtocolVersion` 6. The interface comment in `apps/helper/dbus/org.holonight.PackageHelper1.xml` shall document version 6 as version 5 plus the option `providers` of `PreparePlan` and the method `GetPlanTotals`.
**Acceptance:**
- A test reads the `ProtocolVersion` property and gets 6.
- The XML comment for version 6 names the `providers` option and `GetPlanTotals`, and the tests of REQ-F-001 and REQ-F-008 use the same XML.

### REQ-F-012: Round trip of the wire types [U]
**Statement:** The wire types of the `providers` option and of the `GetPlanTotals` reply shall encode and decode without loss.
**Acceptance:**
- A wire round-trip test of the `providers` map, including an entry with the maximum name length, returns the same map.
- A wire round-trip test of the `GetPlanTotals` reply with a negative installed-size change and a download total above 2^32 returns the same values.

### REQ-F-027: GetPlanTotals refuses unknown, expired and foreign plans [X]
**Statement:** If `GetPlanTotals` is called with a plan id that is unknown, expired or owned by another caller, then the helper shall reply with the status code that `Execute` gives in the same case (`PlanNotFound` for an unknown plan and for a foreign plan, indistinguishable from each other as in package-helper-transactions REQ-F-007; `PlanExpired` for an expired plan of the caller), with `download_bytes` and `size_change_bytes` 0, shall change no state and shall not extend the plan's expiry.
**Acceptance:**
- One test per case (unknown id, id of another caller's plan, expired id under the fake clock) asserts the code, and that the foreign case's reply equals the unknown case's reply.
- A test calls `GetPlanTotals` repeatedly until one second before the expiry, then asserts that the plan still expires at its original time and that `Execute` after it returns `PlanExpired`.
- Repeated expired queries preserve plan count, busy state and discard and activity observer counts. Until cleanup, the owner's next `Execute` still reports `PlanExpired` and consumes the plan.

### 3. GUI: the provider choice page

### REQ-F-013: The choice page replaces the refusal for provider-only choices [E]
**Statement:** When the GUI's single install receives `NeedsDecision` whose choices are all of kind `Provider`, and the helper reports `ProtocolVersion` 6 or more, the GUI shall show the choice page instead of the refusal. A `NeedsDecision` with any other choice, mixed or not, shall be refused (REQ-F-021).
**Acceptance:**
- A GUI controller test with a fake helper: an all-`Provider` `NeedsDecision` with `ProtocolVersion` 6 shows the choice page; a mixed `NeedsDecision` with a `Conflict` choice shows the refusal; an all-`Provider` `NeedsDecision` with `ProtocolVersion` 5 shows the refusal.

### REQ-F-014: One radio group per page, first candidate preselected [E]
**Statement:** When the choice page is shown, the GUI shall show one radio group for the first unanswered provider choice of the round, labelled with its subject, with the candidates in the helper's order. The first candidate of each group shall be preselected.
**Acceptance:**
- With two independent questions, the controller shows the first and then the second after re-resolution, retaining the first answer.
- Both runtime styles show consecutive pages with the first candidate checked, Continue and Cancel.

### REQ-F-015: Candidate metadata comes from the sync catalog and never blocks the page [E]
**Statement:** When the choice page shows a candidate that the GUI's sync catalog lists, the GUI shall show its repository, version and one-line description. When the catalog does not list a candidate, the GUI shall show the candidate name alone. The page shall not wait for the catalog and shall not call the helper for metadata.
**Acceptance:**
- A catalog fixture that lists `qt6-multimedia-ffmpeg` with a repository, a version and a description, and does not list `qt6-multimedia-gstreamer`, shows the metadata for the first and the bare name for the second.
- A test with an empty catalog shows both candidates by name only.

### REQ-F-016: Continue re-sends the accumulated answers [E]
**Statement:** When the user presses Continue on the choice page, the GUI shall send `PreparePlan` for the same target with the option `providers` that holds every choice made in all rounds so far. The GUI shall send no other request for the choices.
**Acceptance:**
- A fake helper records the requests of a nested case (REQ-F-005 fixture): the second request carries one entry, the third carries two, and every request names the same target and action `install`.

### REQ-F-017: A nested provider question shows a new page [S]
**Statement:** While a round's reply is `NeedsDecision` with only `Provider` choices, the GUI shall show the choice page for the first unanswered choice only, subject to REQ-F-018. When the reply is a plan, the GUI shall show the preview. When the reply is a refusal other than a provider-only `NeedsDecision`, the GUI shall show the refusal of REQ-F-021.
**Acceptance:**
- Selecting the default editor reveals the pager after re-resolution. Selecting the alternative reaches preview without a pager answer even when the helper originally reported both questions.
- A fake reply `PackageNotFound` after one choice shows the refusal for that code and no preview.

### REQ-F-018: At most eight rounds [X]
**Statement:** The GUI shall count the initial single-install preparation, each Continue and each Try again toward eight `PreparePlan` calls. After eight calls it shall suppress further choices and retries, including direct invocations. An eighth provider-only decision shall show the refusal of REQ-F-021. A successful eighth preview shall remain confirmable.
**Acceptance:**
- Interleave Busy, expiry and provider replies. Confirmed answers survive permitted retries. No ninth call occurs. Dismissal and new requests reset answers and count.

### REQ-F-019: Cancel on the choice page sends nothing [E]
**Statement:** When the user presses Cancel or closes the choice page, the GUI shall close the dialog, shall send no request to the helper and shall change nothing. No plan exists at that point, because a `NeedsDecision` creates none (package-helper-transactions REQ-F-024).
**Acceptance:**
- A fake helper records zero requests after a Cancel on the first choice page, and zero `Execute` calls at any time.

### REQ-F-020: Confirmation still goes through the preview [E]
**Statement:** When the reply of a round is a plan, the GUI shall show the preview of that plan with the same Confirm and Cancel of the single install, and shall call `Execute` only after Confirm, with the plan id of that round's plan.
**Acceptance:**
- A controller test shows that no `Execute` call is made before Confirm and that the call after Confirm carries the id of the last round's plan.

### 4. GUI: totals and version skew

### REQ-F-021: Refusal names the kind and the packages [E]
**Statement:** When the GUI refuses a `NeedsDecision`, because its choices include a `Conflict` or `Replace` choice, or because the helper reports `ProtocolVersion` below 6, or because of REQ-F-018, the GUI shall show a message that names the kind and the packages of each choice, followed by "Use pacman for it. Nothing was changed." The message shall use the forms of the message table of REQ-F-022. The names shall be plain text (gui-package-transactions REQ-F-049).
**Acceptance:**
- A controller test with a `Conflict` choice of `pipewire-jack` against installed `jack2` shows "pipewire-jack conflicts with installed jack2. Use pacman for it. Nothing was changed."
- A `Replace` choice of new `pkg-new` for old `pkg-old` shows the replacement form of the table.
- A mixed reply with one `Provider` and one `Conflict` choice shows the conflict form and no page.
- A reply with `ProtocolVersion` 5 and one `Provider` choice shows the provider form of the table, not a choice page.

### REQ-F-022: The refusal message table has one form for each kind [U]
**Statement:** The GUI shall keep one translatable entry for each of the refusal forms: conflict, replacement, provider (the name of the dependency and its candidates), and the mixed or limit case, which names every choice of the reply. Each entry shall be part of the fixed message table of gui-package-transactions REQ-F-048.
**Acceptance:**
- A unit test asserts that the table has a non-empty entry for each form, and that each entry includes the placeholder for the package names.

### REQ-F-023: The previews show a download total and a disk-usage change [E]
**Statement:** When the GUI shows the preview of an install, of a remove or of a local install, the GUI shall call `GetPlanTotals` once for the plan, asynchronously, and shall show the download total ("Download: <size>") and the disk-usage change ("Disk usage: +<size>" for a positive value, "Disk usage: −<size>" for a negative one, with a minus sign U+2212) when the reply arrives. The preview and Confirm shall be shown and enabled without waiting for the reply. While the reply is pending, and when the reply is a refusal or a bus error (including an unknown method of an older helper), the GUI shall omit both lines. The sizes shall be locale-formatted data sizes, as the system upgrade preview formats its sizes. The system upgrade preview is not changed.
**Acceptance:**
- A controller test with a fake helper: the plan reply arrives, the controller is `Previewed` with Confirm enabled and no totals line; after the totals reply (download 1048576, change 2048) it shows "Download: " followed by the test locale's formatting of 1048576 bytes and "Disk usage: +" followed by its formatting of 2048 bytes, using the same formatting function as the upgrade preview; a removal with -2048 shows "Disk usage: −" followed by the formatting of 2048 bytes.
- A fake helper that answers `GetPlanTotals` with `PlanNotFound`, with a bus error and with `UnknownMethod` leaves both lines omitted and the preview unchanged.
- A totals reply that arrives after the dialog was closed or after a new request is ignored.
- A runtime acceptance run shows both lines in both styles.

### REQ-F-024: A zero download total is never shown as a misleading value [X]
**Statement:** If the download total returned for a plan is zero, then the GUI shall not show a size for it: it shall omit the download line or show a line that says that nothing needs downloading. It shall not show an empty size, a placeholder or a size taken from another field.
**Acceptance:**
- A fake totals reply with `download_bytes` 0 shows neither "Download:" followed by a size nor an empty value, and shows the line "nothing to download" or no download line.

### REQ-F-025: A zero disk-usage change has no sign [E]
**Statement:** When the disk-usage change returned for a plan is zero, the GUI shall show it without a sign and shall not show a plus or minus sign for it.
**Acceptance:**
- A fake totals reply with change 0 shows no "+" and no minus sign in the disk-usage line.

### REQ-F-026: Older helpers get the previous behaviour [E]
**Statement:** When the helper reports `ProtocolVersion` below 6, the GUI shall never show the choice page, shall send no `providers` option, shall show neither totals line, and shall show the preview as before without an error.
**Acceptance:**
- A fake helper with `ProtocolVersion` 5: a provider-only `NeedsDecision` shows the refusal, an ordinary install shows the preview with no totals line, no request carries `providers`, and a `GetPlanTotals` call, if made, is answered with an unknown-method error and ignored.
- A fake helper with `ProtocolVersion` 6 answers `GetPlanTotals`, and both lines appear.

### 5. Non-functional requirements

### REQ-NF-001: Determinism [U]
**Statement:** The same `PreparePlan` request, with the same `providers` option, against the same databases, shall return the same preview, including the choices, the candidate order and the installed-size change.
**Acceptance:**
- A test prepares the same request with the same fixture twice and compares the previews for equality, and the candidate order of a provider choice of two runs is identical.

### REQ-NF-002: Production GUI never changes packages [U]
**Statement:** The GUI shall keep requesting every change from the helper through `Execute`, and shall not link a libalpm or pacman path. Package changes stay in `holonight-package-helper`, which authorizes them through the existing polkit install and remove actions.
**Acceptance:**
- A review of the GUI target's link list and of the GUI code shows no libalpm call added by this cycle.
- The polkit action identities of `org.holonight.packages.install` and the remove action are unchanged (REQ-NF-003).

### REQ-NF-003: No polkit change and no expiry change [U]
**Statement:** The cycle shall add no polkit action and shall not change the action identity, the defaults or the confirmation expiry of the install and remove actions.
**Acceptance:**
- A test or review of the polkit policy file shows the same action identifiers and defaults as before the cycle, and the expiry test of package-helper-transactions REQ-F-005 still passes unchanged.

### REQ-NF-004: Tests use only fixture roots and never automate input [U]
**Statement:** Tests of this cycle shall run package transactions only against a fixture root under a temporary directory with file:// fixture repositories, and shall not automate pointer or focus input (package-helper-transactions REQ-C-009, REQ-C-010).
**Acceptance:**
- The helper tests of REQ-F-001 to REQ-F-010 and REQ-F-027 run in a temporary directory, and a grep of the new tests finds no pointer or focus call.

### REQ-NF-005: The transaction library stays Qt-free [U]
**Statement:** The `holonight_packages_transaction` library shall remain Qt-free and shall not link Qt or polkit. The dependency direction of package-helper-transactions REQ-C-001 and REQ-C-002 is unchanged.
**Acceptance:**
- The link list of `holonight_packages_transaction` in the build contains no Qt or polkit library after the change.

### REQ-NF-006: The choice page and totals follow the UI rules [U]
**Statement:** The choice page, the refusal message and the totals lines shall use `QtQuick.Controls as Controls` qualified imports, the theme tokens of `docs/design/theme-usage.md`, and the QML grouping by feature, and shall render in both runtime styles.
**Acceptance:**
- `task qml-lint` passes, and the runtime acceptance run (REQ-F-014 and REQ-F-023) renders the page and lines in both styles.

### REQ-NF-007: Quality gates pass [U]
**Statement:** After the cycle, the existing runtime acceptance (`MockPackageSource`) and QML tests shall still pass, and `task format-check`, `task tidy`, `task qml-lint` and `task check` shall pass.
**Acceptance:**
- Each command exits with status 0 on the cycle's final commit. The runtime acceptance and QML test outputs show no new failure.

### REQ-NF-008: User documentation is updated [U]
**Statement:** The user documentation of the app (`apps/packages/README.md`) shall describe the provider choice page, the refusal forms and the totals lines. The helper README (`apps/helper/README.md`) shall describe protocol version 6 and the `providers` option.
**Acceptance:**
- A review of both READMEs finds a section for each item above, and the REQ-F-011 wording matches the XML comment.

### 6. Constraints and live gate

### REQ-C-001: Scope limits of the GUI [U]
**Statement:** The GUI shall send the `providers` option only for a single install (REQ-F-013). The AUR build plan (a), the batch plan (a), plan (b), the cleanup plan and the system upgrade shall not send it, and shall show the refusal of REQ-F-021 when they receive a provider-only `NeedsDecision`.
**Acceptance:**
- A fake helper test of each flow above with a provider-only `NeedsDecision` shows the refusal, and records no request with a `providers` option.

### REQ-C-002: Amended contracts [U]
**Statement:** This cycle amends the following requirements, and each amended requirement keeps its other text:
- package-helper-transactions REQ-F-002 (the interface gains the method `GetPlanTotals`, REQ-F-008; the preview is unchanged);
- package-helper-transactions REQ-F-016 (the key `providers` is recognised for install only, REQ-F-001);
- package-helper-transactions REQ-F-024 and REQ-F-053 (provider questions of a single install are answered by the caller's choice, REQ-F-002 and REQ-F-003; conflict and replace questions are unchanged);
- package-helper-transactions REQ-F-043 (install candidate membership, REQ-F-004).
- gui-package-transactions REQ-F-023 (single-install retry limit, REQ-F-018).
- gui-package-transactions REQ-F-003 (the preview shows the totals, REQ-F-023);
- gui-package-transactions REQ-F-007 (the flow has twelve states, the twelfth is `ChoosingProvider`; the choice page is the only reason, REQ-F-013);
- gui-package-transactions REQ-F-048 (the message table gains the forms of REQ-F-022);
- gui-package-transactions REQ-C-002 (the helper changes in this cycle are the protocol version 6 of REQ-F-011).
**Acceptance:**
- The amended SPEC files carry a note that cites this SPEC, and the amended requirement IDs above exist in those files.

### REQ-C-003: Live gate is performed from the umbrella session [U]
**Statement:** Before the cycle closes, the live gate shall install `okular` on an installer-deployed package helper with real polkit, and shall show the provider choice page, the choice of the second provider and the installed result. The live gate is verified from the umbrella session, not from this checkout.
**Acceptance:**
- The umbrella session records the live gate outcome: the choice page appears, the chosen provider is installed, and the totals lines match the installed result. This acceptance is not verified inside this repository.

## Open questions for design

1. Where the provider answers are stored in the plan, and how they are compared with the re-resolution at `Execute` (REQ-F-004).
2. How a candidate maps to its index: the helper matches the chosen name against libalpm's candidate list at the question, and the question's candidate order is the order of REQ-F-003. Design settles whether the mapping is kept per resolution or recomputed.
3. How the totals are computed, stored with the plan and read by `GetPlanTotals`, and the name of the new `PreparePlan` option handling (REQ-F-008, REQ-F-009).
4. How the GUI obtains the protocol version before it sends `providers` (REQ-F-013, REQ-F-026), and whether that reuses the existing version probe.
5. How the GUI looks up catalog metadata for a candidate, and from which catalog object (REQ-F-015).
6. The exact wording table of the refusal forms and of the totals lines, including the "nothing to download" text (REQ-F-021 to REQ-F-025).
7. The exact size formatting function, and whether it is shared with the system upgrade preview (REQ-F-023).
8. The round counter and where it lives while the dialog is open, and how it resets after Cancel (REQ-F-018, REQ-F-019).
9. How the GUI reports a provider-only `NeedsDecision` from the other flows that are refused (REQ-C-001), and whether that is a shared function.
10. The test fixture layout for the two-provider and nested-provider repositories, and the checksum helper for REQ-F-006.
