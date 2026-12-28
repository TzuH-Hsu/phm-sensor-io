# Template drift

This file lists every place this repository deliberately differs from the
github-project-os template, measured against template v0.6.0 on 2026-09-28 (re-baselined when v0.6.0 was taken).
On a sync, keep everything below; update this file in the same PR as any new
deliberate difference.

The rule that keeps this file current lives in AGENTS.md (Build and validation):
a PR that adds or removes a deliberate difference updates this file.

The comparison ref is not a normal tag. Fetch it once into its own namespace, so
template tags never collide with this repository's version tags:

```bash
git remote add template https://github.com/TzuH-Hsu/github-project-os.git  # once
git config remote.template.tagOpt --no-tags
git fetch template '+refs/tags/v0.6.0:refs/template-tags/v0.6.0'
```

To re-check:

```bash
git ls-tree -r --name-only refs/template-tags/v0.6.0 > /tmp/template-files.txt
git ls-tree -r --name-only HEAD > /tmp/repo-files.txt
diff /tmp/template-files.txt /tmp/repo-files.txt
```

```bash
git diff refs/template-tags/v0.6.0 HEAD -- <file>
```

## Adopter-owned files

Files every adopter owns; they always differ from the template and are never
copied from it.

| File | What is ours |
| --- | --- |
| README.md | Project description, badges, scope table, getting-started |
| CHANGELOG.md | This repository's own release-please history |
| LICENSE | Apache-2.0 text (template ships MIT) |
| NOTICE | Apache-2.0 attribution plus MIT notice for the template-derived scaffolding |
| .release-please-manifest.json | This repository's own version counter |
| AGENTS.md — "Repository policy" section | Public-library content rules (no deployment detail, licence allowlist, SPDX header rule) |
| .github/CODEOWNERS | Repository-specific comment set (no active owner lines) |
| .github/labels.yml — area:\* set | `area:driver`, `area:docs`, `area:ci` instead of the template's starter domains |
| .github/ISSUE_TEMPLATE/\*.yml — Area options | Match this repo's area:\* set above |
| .github/ISSUE_TEMPLATE/feature_request.yml — Interface and Examples fields | Optional `Interface` and `Examples and test data` textareas between `Proposed solution` and `Acceptance criteria`, with writing hints; added in #70 |
| .github/PROJECT_FIELDS.md — Area row | Points at this repo's own `.github/labels.yml` domains |
| docs/adr/README.md — index | Lists only the ADRs this repository has (0001–0003, 0007, 0008) |
| docs/adr/ADR-0008 — Date/Issue | Ported issue number, not the upstream one |
| scripts/dependabot-policy.extra.json | This repository's Dependabot hold rules |

## Template files not taken

| File | Why |
| --- | --- |
| docs/adr/ADR-0004-adopter-licence-choice.md | Not copied; linked by URL from docs/setup/licensing.md |
| docs/adr/ADR-0005-runner-selection-variable.md | Not copied; linked by URL from docs/setup/runners.md |
| docs/adr/ADR-0006-coarse-type-fallback.md | Not copied; personal-account decision is described in .github/PROJECT_FIELDS.md instead |
| docs/template/README.starter.md | Removed at de-template (bootstrap phase 8 here) |
| docs/template/architecture.md | Removed at de-template |
| docs/template/design-principles.md | Removed at de-template |
| docs/template/upgrading.md | Removed at de-template |
| scripts/check-license-marker.sh | Not taken; superseded by this repo's own `scripts/check-licenses.py` |

## Kit files with local changes

| File | Difference from the template | Why | Since |
| --- | --- | --- | --- |
| .github/workflows/ci.yml, issue-labeler.yml, maintenance.yml, release-please.yml | `runs-on` reads one repository variable per workflow (`CI_RUNNER_LABELS`, `AUTOMATION_RUNNER_LABELS`, `MAINTENANCE_RUNNER_LABELS`, `RELEASE_RUNNER_LABELS`) instead of the template's single `RUNNER_LABELS` | A lint job and a release job can be pointed at different runners; documented in docs/setup/runners.md | bootstrap |
| .github/workflows/ci.yml | `runs-on` default kept at `ubuntu-latest` with a note that a smaller runner measured 1.5–6x slower on this job | Measured, not assumed — keep the full runner | 76cacb2 (#15) |
| .github/labels.yml | `type:bug` / `type:feature` labels shipped active (not commented out) | This repository is a personal account, where native issue types cannot be applied (see .github/PROJECT_FIELDS.md, "Personal accounts") | bootstrap |
| .github/PROJECT_FIELDS.md | "Personal accounts" section states the verified GraphQL result directly instead of describing two resolutions to pick from | The `null` case was already confirmed for this repository (2026-09-15) | bb37223 (#18) |
| docs/adr/ADR-0003-metadata-single-home.md (status line, 2026-09-02) | Marked partially superseded: the coarse type is carried by the `type:bug` / `type:feature` labels | Native issue types are not available on a personal account | bootstrap |
| docs/adr/ADR-0003-metadata-single-home.md (status line, 2026-10-08) | Marked partially superseded: the Project field set is defined in `.github/PROJECT_FIELDS.md` | The board's fields changed after the ADR was accepted | #62 |
| .github/PROJECT_FIELDS.md (authority map, rule 1, "Where things are defined"), docs/setup/project-views.md | Effort row replaced by Estimate (number); Schedule (`Start`/`Target`) and Checkpoint rows added; Priority row notes that views filter by label; rule 1 keeps the planning fields on the Project board only. project-views.md lists `Status`, `Estimate`, `Start`, `Target`, `Checkpoint` and the Now / Roadmap / Checkpoint / Milestone / By area / Blocked views. Both say `Status` is set automatically (a status-sync workflow outside this repository, and PR and issue events) and that issues reach the board through its built-in Auto-add workflow (`is:issue is:open`), so this repository holds no board workflow or secret. PROJECT_FIELDS.md also says a parent issue's `Estimate` is cleared once it is split into sub-issues, and that the status sync runs before 00:00 and 12:00 Taipei time every day; project-views.md says pull requests are not on the board and that the board's Pull request linked to issue workflow moves an issue to `In Progress` | The Project board's planning fields changed; Effort is retired; the board's Status and enrollment are automated on the board | #60 |
| CONTRIBUTING.md, .github/PROJECT_FIELDS.md ("Where things are defined", Delivery checkpoint row), docs/adr/README.md (lifecycle, index) | The coarse type is described as the `type:bug` / `type:feature` labels; milestones are `M1`–`M4`; the ADR lifecycle allows `Accepted (Partially superseded <date>: …)`, and the index shows each ADR's status line | Native issue types cannot be applied on a personal account; the milestones group work by delivery checkpoint; part of an accepted decision can change without a new ADR | #64 |
| docs/setup/bootstrap.md (phase 3) | A note at the top of phase 3: the unchanged script still offers a `v0.1.0` milestone, so decline it | `scripts/bootstrap.sh` is not changed, while the milestones are `M1`–`M4` | #64 |
| AGENTS.md (Workflow, AI agent conventions), skills/agent-workflow/SKILL.md, skills/issue-writing/SKILL.md, skills/milestone-planning/SKILL.md, skills/release-management/SKILL.md (rule 5), skills/adr-writing/SKILL.md (rule 5), docs/adr/template.md (status line), docs/adr/ADR-0007-retire-agent-labels.md (status line) | The coarse type is carried by labels, added by hand for Bug and Feature; milestones are `M1`–`M4`, and release readiness is checked against open `priority:p0` / `priority:p1` issues instead of a milestone; `Ready` is computed by the status sync and does not mean an issue can be picked up; `In Progress` is set when a pull request is linked, not by hand; ADR-0007 is marked partially superseded; the ADR skill and template allow `Accepted (Partially superseded <date>: …)` | The board's `Status` is automated | #64 |
| docs/setup/bootstrap.md (phase 4) | A note at the top of phase 4: the unchanged script still creates a per-repository board with `Effort`, so skip the phase and check the shared board instead; and the script does not create Project views (instead of saying the API cannot) | `scripts/bootstrap.sh` is not changed for the shared board, and its phase 4 still creates a per-repository board, while the board is a shared user-level board | #62 |
| AGENTS.md | Build-and-validation paragraph lists four per-workflow runner variables instead of one `RUNNER_LABELS` | Matches the workflow files' actual variable names | bb37223 (#18) |
| skills/github-actions-hygiene/SKILL.md | Rule 1 names the four per-workflow runner variables | Matches the workflow files' actual variable names | bb37223 (#18) |
| docs/setup/runners.md | Documents four per-workflow variables and a comparison table instead of one `RUNNER_LABELS` | Matches the workflow files' actual variable names | bb37223 (#18) |
| scripts/install-ci-tools.sh | Comment says "`*_RUNNER_LABELS` variables" (plural) instead of `RUNNER_LABELS` | Matches the workflow files' actual variable names | bb37223 (#18) |
| docs/setup/licensing.md | Adds an adopter note at the top: this repo's `scripts/bootstrap.sh` has no phase 9 (it predates that phase), states the Apache-2.0 choice, and links upstream ADR-0004 by URL; the commissioned-work section is shorter | This repo bootstrapped before the licence-choice phase existed upstream | bb37223 (#18) |
| docs/setup/bootstrap.md | Phase numbers read 7/8 instead of 8/9/10 | This repo's bootstrap.sh has fewer phases than the current template (no coarse-Type or licence-choice phase; see below) | ed98cc2 (#13) |
| scripts/bootstrap.sh | Only the phase-5 repository-settings block (squash-only, `squash_merge_commit_title=PR_TITLE`, `squash_merge_commit_message=PR_BODY`, `allow_update_branch=true`) was taken from the current template; the rest of the script is older and has no phases 6 or 9 | Phase 2's REST-based issue-type probe misreports on personal accounts, and phases 6/9 (repo security settings, licence choice) postdate this repo's bootstrap; only the phase-5 fix was worth porting | bb37223 (#18) |
| SECURITY.md | "Repository security settings" section attributes the four-protection check to "the upstream template's `scripts/bootstrap.sh`" and adds a manual `gh api ... .security_and_analysis` check | This repo's own bootstrap.sh predates that phase | bb37223 (#18) |
| skills/anti-patterns/SKILL.md | "Inherited-licence leak" row describes this repo's own NOTICE history instead of citing bootstrap phase 9 / ADR-0004 | Same reason — no phase 9 here | bb37223 (#18) |
| skills/labels-and-taxonomy/SKILL.md | Notes that this repository's (older) phase 2 does not flag the coarse-Type-fallback-on-an-organization-repo mistake | Same reason — phase 2 here predates the GraphQL probe | bb37223 (#18) |
| skills/issue-writing/SKILL.md (~line 67) | The `### Area` example is a generic placeholder instead of a concrete `area:docs` / `area:ci` checkbox pair | Same placeholder in all six sibling repos: four of them have no `area:docs`/`area:ci`, so the template v0.5.2 sync replaced the example everywhere to keep one patch applicable to all six | #18 |
| Makefile | `check` no longer calls `scripts/check-license-marker.sh` (removed) and instead runs `scripts/test_check_licenses.py` under `python3 -m unittest` when present | check-license-marker.sh was not taken (see above); the licence allowlist has its own test | 9d49270 (#39) |
| .gitignore | Adds `dist/` (SBOM output) | `make sbom` writes SPDX + licence-list files there | bootstrap |
| CONTRIBUTING.md | Tool-install table reorders two rows and drops a trailing comma | Editorial only, no functional difference | 76cacb2 (#15) |
| .github/workflows/ci.yml "Install CI tools" step | Runs a bare `make ci-tools` | The tool list lives in the Makefile (`CI_TOOLS`), so a tool this repository adds needs no YAML change | #52 |
| Makefile `lint` and `ci-tools` | `lint-licenses` added to `lint`; `ci-tools` installs `CI_TOOLS` by default and sends `EXTRA_CI_TOOLS` (syft) to `scripts/install-extra-tools.sh` | The licence check runs in CI with a pinned syft while `scripts/install-ci-tools.sh` stays identical to the template | #52 |
| CONTRIBUTING.md tool-install table | Adds a `syft` row | `make lint` now runs `lint-licenses`, which needs syft | #52 |
| Makefile | `lint` gains `lint-cpp`; `test` runs ctest on the `dev` and `asan-ubsan` builds instead of the template's placeholder; new `setup`, `configure`, `build`, `test-unit`, `test-sanitize`, `test-one`, `clean` targets; markdownlint skips `build/`; `lint-licenses` and `sbom` exclude `./build/**`; `CI_TOOLS` and `EXTRA_CI_TOOLS` add cmake and ninja | C++ build and tests wired into `make` and CI (the Makefile is the only executable contract) | #68 |
| .gitignore, .yamllint.yml | Ignore `build/` (and `CMakeUserPresets.json` in .gitignore) | CMake build trees are not delivered content | #68 |
| .github/workflows/ci.yml (header comment) | Says the job lints, builds and runs the unit tests in a few minutes instead of "~15s" | The job now builds and tests C++ | #68 |
| CONTRIBUTING.md (Getting started) | Tool table adds cmake, ninja and LLVM rows; adds `make setup` and a pointer to docs/development.md | The C++ build needs them | #68 |
| CONTRIBUTING.md tool-install table (node row) | Says node 22 or later instead of any LTS | The pinned markdownlint-cli2 0.24.1 requires Node.js 22 or later | #72 |
| Makefile `ci-tools` help text | Says the target installs Linux x86_64 binaries and runs locally with `ALLOW_LOCAL_INSTALL=1`, instead of "CI only" | The README's Getting started uses it to install the pinned tools on a Linux x86_64 development machine | #72 |
| Makefile | New `test-install` target: installs `build/dev` into `build/install-test/prefix`, builds and runs `tests/consumer` against it with `find_package()`, and checks that `find_package()` fails without `CMAKE_PREFIX_PATH` and for a version that is not compatible; then runs `tests/check_shared_library.sh`, which checks the SONAME and the versions a program linked with the shared library starts with; not part of `test` or `verify` | Checks the installed CMake package and the shared library the way a downstream project uses them | #74, #104 |
| .github/workflows/ci.yml | A `Test the installed package` step after `Run CI` runs `make test-install` | CI checks the installed package while `make ci-pr` stays an alias of `make verify` | #74 |
| release-please-config.json | `extra-files: ["CMakeLists.txt"]`, so a release updates the `project(phm_sensor_io VERSION ...)` line marked `x-release-please-version` | The installed package reports that version to `find_package()` | #74 |
| scripts/pr-lint.js, scripts/pr-lint.test.js | A PR states its issue relation with `Closes #N`, `Refs #N` or `No issue: <reason>` instead of having to close exactly one issue; the branch may be `<type>/<slug>` without an issue number; `Refs` and `No issue:` are read from line starts outside code, raw `<pre>` blocks and HTML comments, in source order; a `Refs` of this repository must name an existing issue, not a pull request, and at most 20 are looked up | Small fixes and work that advances an issue without finishing it no longer need a throwaway issue or sub-issue just to satisfy the lint | #76 |
| scripts/pr-lint.js, scripts/pr-lint.test.js | The lint reads English only: a `No issue:` reason fails when it is an English placeholder (`N/A`, `none`, `TBD`, `todo`, `<reason>` and similar) or contains no ASCII letter; `No issue` takes an ASCII colon; `Refs` items are separated by commas or spaces; the tests use English examples only | Everything in this repository is written in English (AGENTS.md, "Repository policy"); a sync or port of the PR lint keeps this behaviour | #80 |
| .github/PULL_REQUEST_TEMPLATE.md | Related issue section offers the three forms behind a `<!-- related-issue -->` placeholder, and the checklist line matches | Same rule as pr-lint | #76 |
| AGENTS.md (operating rules 1 and 2, Workflow 2 and 4), CONTRIBUTING.md (Branches & commits, Pull requests), skills/pr-authoring/SKILL.md (rule 5, How, Pitfalls), skills/branch-and-commit/SKILL.md (rule 1, How) | Describe the two branch forms and the three issue relations | Same rule as pr-lint | #76 |
| .github/workflows/ci.yml `Lint the pull request` step | The comment above the step names both branch forms and the three issue relations | Same rule as pr-lint; comment only, the step is unchanged | #79 |
| docs/adr/ADR-0008-event-workflow-logic-in-scripts.md (status line) | Marked partially superseded (2026-10-16) by the PR-lint relation rule and its token use; the body is unchanged | The PR lint's checks changed after the ADR was accepted | #79 |
| Makefile | `setup` also reports a missing pkg-config or libmodbus; `ci-tools` with its default tool list also runs the new `ci-system-packages` target, which installs `libmodbus-dev` and `pkg-config` with apt-get (in CI or with `ALLOW_LOCAL_INSTALL=1`); the `test-one` usage example names `TEST=SensorBus` | The library links the shared libmodbus, which CI installs from the distribution through the Makefile, not the workflow | #1 |
| CONTRIBUTING.md tool-install table | Adds a libmodbus and pkg-config row | The C++ build needs them | #1 |
| AGENTS.md (AI agent conventions, Provenance), skills/agent-workflow/SKILL.md (rule 5), skills/anti-patterns/SKILL.md (Agent over-trust row and paragraph), docs/adr/ADR-0007-retire-agent-labels.md (status line) | Provenance is the PR author account only; commits carry no `Co-Authored-By` or other attribution trailers; ADR-0007 is marked partially superseded | Commits and PR bodies carry no attribution | #82, #83 |
| AGENTS.md (Code Review Rules) | Adds a "Code Review Rules" section before "Pointers": what a pull request review checks here (the linked issue and the documentation, public API, ABI and configuration format compatibility, data integrity and safety), that a patch release keeps the ABI, and that formatting, naming, include order and anything `make lint` catches are out of scope | The template has no repository-specific review criteria; automated pull request review reads them from AGENTS.md | #84, #104 |
| .github/workflows/release-please.yml (header comment), docs/adr/ADR-0002-release-flow.md (2026-12 Addendum), skills/release-management/SKILL.md (rule 1.2, auto-merge pitfall), CONTRIBUTING.md (Releases), scripts/bootstrap.sh (phase 5 comment) | The release PR may also merge through auto-merge that the maintainer enables with their own account, after approving the current head's runs and the PR, pinned to that head; never from a workflow or with a token | Runs on the bot-opened release PR wait for approval on every new head, so the human gate holds without a ruleset bypass | #101 |
| .github/dependabot.yml | Leaves out the comments that describe the file as part of a template repository | This repository is not a template | no issue |

## Local additions in template directories

| File or target | Purpose | Since |
| --- | --- | --- |
| scripts/check-licenses.py | Enforces the dependency licence allowlist from a syft JSON SBOM on stdin | bootstrap |
| scripts/licence-exceptions.json | Named per-component exceptions to the licence allowlist, each with a reason | 9d49270 (#39) |
| scripts/licence-table.tmpl | syft output template producing a name/version/type/licence table | 73653b8 (#41) |
| scripts/test_check_licenses.py | Unit tests for check-licenses.py, run by `make check` | 9d49270 (#39) |
| Makefile: `lint-licenses` target | Runs syft + check-licenses.py against the repository and each image in `SBOM_IMAGES` | fcd885a (#23) |
| Makefile: `sbom` target | Writes an SPDX SBOM and a readable third-party licence list to `dist/`, for the repository and each image in `SBOM_IMAGES` | 73653b8 (#41) |
| scripts/tool-pins.extra | Pins for CI tools this repository adds (syft, cmake, ninja), and the versions and archive digests of the FetchContent libraries (nlohmann/json, GoogleTest) that `cmake/Dependencies.cmake` reads; all read by `make check-tool-versions` | #52, #68, #97 |
| scripts/install-extra-tools.sh | Installs the tools pinned in `scripts/tool-pins.extra`, checksum verified; called by `make ci-tools` | #52, #68 |
| CMakeLists.txt, CMakePresets.json, cmake/ | CMake project for the `phm_sensor_io` library (`dev`, `asan-ubsan` presets; libmodbus found with pkg-config, nlohmann/json and GoogleTest pinned in cmake/Dependencies.cmake; install rules and the package configuration template cmake/phm_sensor_ioConfig.cmake.in) | #68, #74, #1 |
| .clang-format, .clang-tidy | C++ formatting and static-analysis configuration for `make lint-cpp` | #68 |
| include/, src/, tests/ | Library public headers, sources and unit tests; tests/support/ holds the simulated Modbus RTU slave, tests/fixtures/ the test data; tests/consumer/ is a separate CMake project built against the installed package | #68, #74, #1 |
| docs/development.md | Common commands, tools, where each tool version is set, source layout and troubleshooting for building and testing | #68, #72, #1 |
| docs/template-drift.md | This inventory of deliberate differences from the template | #43 |

## Local rules that conflict with kit files

| Rule | Where it is stated | Kit files affected | Why not patched locally |
| --- | --- | --- | --- |
| Every source file starts with an SPDX identifier | AGENTS.md, "Repository policy" | Kit scripts under `scripts/` | No longer a conflict: since template v0.5.7 the kit scripts carry `SPDX-License-Identifier: MIT`, and the rule says template scripts keep that identifier while this library's own code uses Apache-2.0. Row kept so a sync does not re-stamp them |

## Updating this file

- Add a row in the same PR that introduces a deliberate difference from the template.
- Remove the row when the difference is dropped (the file goes back to matching the template).
- Re-baseline the tag (and the date in the intro line) when a new template release is taken.
