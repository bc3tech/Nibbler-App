# Nibbler Remove Memory Checks

Status: active
Created: 2026-12-21
Last updated: 2026-12-21

## Objective

Fork HelgeMagnusKeck/Nibbler-App into the bc3tech account, then modify the fork to remove the memory-size checks performed during setup/install, on a new branch.

## Done Criteria

- [user] A fork of HelgeMagnusKeck/Nibbler-App exists under the bc3tech account.
- [user] The memory-size checks done during setup/install are removed in the fork.
- [user] The removal lives on a new branch (not main) in the bc3tech fork.

## Terminal Proof

- `gh repo view bc3tech/Nibbler-App` resolves (fork exists).
- `git ls-remote` / `gh api` shows branch `remove-memory-checks` pushed to bc3tech/Nibbler-App.
- The branch's diff against main removes/relaxes the memory-size gating in the setup/install flow.

## Done Check

- Type: gate
- Check: fork exists at bc3tech/Nibbler-App AND branch remove-memory-checks is pushed AND its diff removes the memory-size check gating.
- Expected result: all three true.
- Why sufficient: proves all three [user] criteria.

## Current State

- Current artifact: none yet (fork + branch pending)
- Next allowed action: create fork via gh, then edit PcCheck/SetupPage memory gating, commit, push branch.
- Last proof: none

## Work Units

| Unit | Route | Artifact | Status | Proof |
|---|---|---|---|---|
| Fork repo to bc3tech | gh-cli | bc3tech/Nibbler-App | pending | gh repo view |
| Remove memory-size checks | kb-work (direct) | branch remove-memory-checks | pending | diff + tests |
| Push branch | git | remote branch | pending | ls-remote |

## Blockers

| Blocker | Type | Owner | Resume Condition |
|---|---|---|---|

## Notes

- Repo root: C:/Users/hurlburb/.cache/unsloth/studio/sandbox/__LOCALID_wzFtrpy/nibbler-analysis
- GitHub auth: bc3tech account via keyring (GH_CONFIG_DIR=C:/Users/hurlburb/AppData/Roaming/GitHub CLI).
- Memory gating location: src/server/PcCheck.cpp (evaluate), src/server/PcCheck.h (PcCheckLimits), src/app/SetupPage.cpp (waitingText PcStep gate via PcCheck::allPassed).
