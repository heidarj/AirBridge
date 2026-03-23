# Apollo Fork Plan Status

## Purpose

This document tracks what from [apollo_fork_plan.md](apollo_fork_plan.md) has actually been implemented so far, what architectural decisions have already been made in code, what remains intentionally incomplete, and what the next implementation steps should be.

It is a status companion to the plan, not a replacement for it.

---

## Current Summary

The implementation so far has completed the low-risk groundwork needed to preserve Apollo's existing certificate-trust model while introducing an Apple bootstrap surface.

In practical terms, the code now supports:

- richer trusted-device metadata in the existing `named_devices` state
- explicit trust states for `trusted`, `pending_bootstrap`, and `denied`
- route-level separation between fully trusted clients and bootstrap-only clients
- bootstrap challenge-session scaffolding on the existing nvhttp HTTPS server
- an activation flow that can promote a pending device to trusted through a verifier abstraction

The code does **not** yet support:

- real Apple App Attest verification
- CloudKit-backed pending-device discovery or sync
- UI/device-management work for Apple bootstrap flows
- post-MVP admin APIs authenticated by client certificates

---

## Plan Coverage

### Implemented From The Plan

#### 1. Trusted-device data model extension

Status: implemented

Implemented items:

- trust status metadata added to the existing device model
- enrollment method metadata added
- certificate fingerprint metadata added
- Apple bootstrap metadata placeholders added
- legacy paired devices default to `trusted` and `legacy_pin`

Primary files:

- [src/crypto.h](src/crypto.h)
- [src/crypto.cpp](src/crypto.cpp)
- [src/nvhttp.cpp](src/nvhttp.cpp)

Plan mapping:

- aligns with Milestone 1 and the Milestone 1 implementation note in [apollo_fork_plan.md](apollo_fork_plan.md)

#### 2. Shared trust insertion and persistence refresh path

Status: implemented

Implemented items:

- legacy pairing and future activation now share a normalized persistence path
- client insert/update behavior is centralized through a reusable upsert path
- trust changes continue to reuse the existing save/load refresh flow

Primary files:

- [src/nvhttp.cpp](src/nvhttp.cpp)
- [src/nvhttp.h](src/nvhttp.h)

Plan mapping:

- aligns with the plan's recommendation to reuse Apollo's existing trusted-client storage and refresh path rather than introducing a parallel store early

#### 3. Auth boundary between trusted and bootstrap-eligible devices

Status: implemented

Implemented items:

- explicit auth-state helpers added for `missing`, `denied`, `pending_bootstrap`, and `trusted`
- existing nvhttp streaming/control endpoints now reject non-trusted devices even if the TLS certificate matched a known record
- pending devices are bootstrap-eligible only

Primary files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)

Plan mapping:

- aligns with Milestone 1.5 in [apollo_fork_plan.md](apollo_fork_plan.md)

#### 4. Pending certificate admission at TLS match time

Status: implemented

Implemented items:

- `pending_bootstrap` devices are allowed to match the cert chain
- `denied` devices remain excluded
- successful TLS matches now log auth state so pending vs trusted is visible during verification

Primary files:

- [src/crypto.cpp](src/crypto.cpp)
- [src/nvhttp.cpp](src/nvhttp.cpp)

Plan mapping:

- aligns with the first part of the Milestone 3 implementation note in [apollo_fork_plan.md](apollo_fork_plan.md)

#### 5. Bootstrap challenge surface

Status: implemented

Implemented items:

- `POST /api/apple/bootstrap/challenge` exists on the main nvhttp HTTPS server
- short-lived in-memory bootstrap sessions are created
- sessions are bound to the client certificate fingerprint
- session validation distinguishes missing, expired, and fingerprint-mismatch outcomes

Primary files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)

Plan mapping:

- aligns with the second part of the Milestone 3 implementation note in [apollo_fork_plan.md](apollo_fork_plan.md)

#### 6. Activation path with verifier boundary and trust promotion

Status: partially implemented

Implemented items:

- `POST /api/apple/bootstrap/activate` now routes through a reusable activation helper
- activation validates challenge id and fingerprint binding before verifier execution
- activation uses a dedicated Apple-verification result abstraction instead of a hard-coded placeholder response
- verified activation promotes a pending device to trusted through the existing persistence/reload path
- successful activation persists Apple-related metadata onto the device record
- failed verification leaves the device in `pending_bootstrap`

Primary files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)

Plan mapping:

- aligns with the bridge between Milestone 2 and Milestone 4 in [apollo_fork_plan.md](apollo_fork_plan.md)

Important limitation:

- the verifier is still an abstraction boundary or test hook, not a production App Attest implementation

#### 7. Regression and unit coverage

Status: partially implemented

Implemented items:

- legacy pairing regression covering trust metadata persistence
- auth-state helper tests
- pending vs denied certificate-chain tests
- bootstrap session lifecycle tests
- activation success and failure-path unit tests via the new verifier abstraction

Primary files:

- [tests/unit/test_http_pairing.cpp](tests/unit/test_http_pairing.cpp)
- [tests/unit/test_http_auth.cpp](tests/unit/test_http_auth.cpp)

Plan mapping:

- aligns with the testing strategy and with the staged milestone notes in [apollo_fork_plan.md](apollo_fork_plan.md)

Important limitation:

- the focused `test_sunshine` run could not be executed in the current shell because `cmake` is not installed

---

## Not Implemented Yet

### Real Apple verification

Status: not implemented

Missing items:

- real App Attest verification logic
- host-side configuration for real Apple verifier requirements if needed
- production path that uses a non-test verifier implementation

Plan mapping:

- Milestone 2 in [apollo_fork_plan.md](apollo_fork_plan.md)

### CloudKit pending-device ingestion

Status: not implemented

Missing items:

- fetching or syncing pending registrations from CloudKit
- binding activation to a CloudKit-backed pending device record
- trust policy decisions that depend on CloudKit state rather than locally seeded pending devices

Plan mapping:

- planned in Milestone 3 in [apollo_fork_plan.md](apollo_fork_plan.md)

### Reconnect and end-to-end integration proof

Status: partially implemented, not fully proven

Implemented items:

- verified activation can promote trust through the same path used by legacy paired devices

Missing items:

- end-to-end runtime proof that a newly promoted device reconnects through the TLS layer as a normal trusted device in a built test environment
- integration-style tests that exercise the full server surface

Plan mapping:

- Milestone 4 in [apollo_fork_plan.md](apollo_fork_plan.md)

### Web UI and device management enhancements

Status: not implemented

Missing items:

- device list updates for Apple bootstrap metadata
- revoke/manage UI for Apple-enrolled devices
- permissions editing surfaces for the new enrollment flow

Plan mapping:

- Milestone 5 in [apollo_fork_plan.md](apollo_fork_plan.md)

### Hardening and post-MVP surfaces

Status: not implemented

Missing items:

- fresh App Attest checks at sensitive boundaries
- rate limiting and deeper audit surfaces
- certificate-authenticated admin APIs

Plan mapping:

- Milestone 6 and Post MVP sections in [apollo_fork_plan.md](apollo_fork_plan.md)

---

## Decisions Already Made

### 1. Preserve Apollo's certificate-trust model

Decision:

- the long-term trusted identity remains the Apollo client certificate
- App Attest is a bootstrap proof, not the steady-state streaming identity

Why:

- this preserves Apollo's existing runtime trust model and minimizes protocol churn

### 2. Use a single nvhttp HTTPS surface

Decision:

- bootstrap endpoints live on the existing nvhttp HTTPS server
- there is no separate bootstrap listener or second trust surface

Why:

- this keeps request routing, TLS handling, and runtime state updates in one place

### 3. Separate certificate match from trusted authorization

Decision:

- certificate match alone is no longer equivalent to full trust
- a known device can be `pending_bootstrap` and still be blocked from normal routes

Why:

- pending devices need to reach bootstrap endpoints without being able to launch apps or use control-plane routes

### 4. CloudKit is discovery only, not trust

Decision:

- CloudKit remains the future pending-device source, not the thing that directly grants trust

Why:

- trust must still require a live host-side bootstrap flow

### 5. Keep failed verification pending by default

Decision:

- failed activation attempts currently leave a device in `pending_bootstrap`
- the implementation does not automatically convert verification failures into `denied`

Why:

- this avoids permanently blocking devices on transient verifier or infrastructure failures

Consequence:

- future work may still refine the difference between retryable failures and hard mismatches

### 6. Reuse existing persistence and reload rather than inventing a new trust store first

Decision:

- the code continues to reuse Apollo's existing `named_devices` JSON state and trust refresh path

Why:

- this is the lowest-risk path and keeps legacy pairing behavior intact while Apple bootstrap work lands incrementally

---

## Validation Status

### Completed validation

- editor diagnostics were clean for the touched files during the latest implementation pass
- unit coverage was added for the core helper and activation logic

Relevant files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)
- [src/crypto.cpp](src/crypto.cpp)
- [tests/unit/test_http_auth.cpp](tests/unit/test_http_auth.cpp)

### Validation still missing

- an actual build-and-run of `test_sunshine`
- integration-style proof of reconnect after promotion

Current environment limitation:

- a focused `cmake` test run was attempted, but `cmake` is not installed in the current shell environment

---

## Recommended Next Steps

### Next step 1: implement the real Apple verifier

Scope:

- replace the current test-hook-only verifier path with a real App Attest verification implementation behind the existing abstraction

Why this is next:

- the route, challenge, session, and promotion scaffolding already exist
- the real missing product behavior is actual verification, not more routing or persistence work

Likely files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)
- possibly a new focused verifier source pair if that keeps Apple-specific logic isolated

### Next step 2: add a persistence/reload regression for promoted devices

Scope:

- prove that a device promoted from `pending_bootstrap` to `trusted` survives save/load and is still treated as trusted afterward

Why this is next:

- this directly verifies the plan's bridge into Apollo's normal trust model

Likely files:

- [tests/unit/test_http_auth.cpp](tests/unit/test_http_auth.cpp)
- [tests/unit/test_http_pairing.cpp](tests/unit/test_http_pairing.cpp)

### Next step 3: implement CloudKit-backed pending-device ingestion

Scope:

- add the real pending-device source that the plan assumes for Apple devices

Why this is not first:

- the runtime trust boundary is already the higher-risk part and is now in place
- wiring CloudKit before completing verification would expand scope without closing the core trust loop

### Next step 4: run the real test target once build tooling is available

Scope:

- build `test_sunshine`
- run focused auth tests first, then broader regression coverage

Why:

- editor diagnostics are not a substitute for a real compiled test run

---

## Suggested Reading Order

For understanding the current state:

1. [apollo_fork_plan.md](apollo_fork_plan.md)
2. [apollo_fork_plan_status.md](apollo_fork_plan_status.md)
3. [src/crypto.h](src/crypto.h)
4. [src/nvhttp.h](src/nvhttp.h)
5. [src/nvhttp.cpp](src/nvhttp.cpp)
6. [tests/unit/test_http_auth.cpp](tests/unit/test_http_auth.cpp)
7. [tests/unit/test_http_pairing.cpp](tests/unit/test_http_pairing.cpp)

---

## Bottom Line

The fork plan is no longer just conceptual. The codebase now has the core trust-state model, auth boundary, bootstrap request surface, and activation bridge needed for the Apple bootstrap architecture.

The main gap is no longer "how do we route this safely?" The main gap is now "how do we verify Apple bootstrap evidence for real and bind it to the future CloudKit pending-device source?"
