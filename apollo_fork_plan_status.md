# Apollo Fork Plan Status

## Purpose

This document tracks what from [apollo_fork_plan.md](apollo_fork_plan.md) has actually been implemented so far, what remains incomplete, and which parts of the plan were revised as the CloudKit direction became clearer.

It is a status companion to the plan, not a replacement for it.

---

## Current Summary

The fork is no longer in the pure scaffolding stage.

The core host-side Apple bootstrap path is now implemented in code:

- richer trusted-device metadata is persisted in the existing `named_devices` state
- explicit trust states separate `trusted`, `pending_bootstrap`, and `denied`
- bootstrap-only devices can reach the Apple bootstrap routes without gaining normal nvhttp access
- the host can issue bootstrap challenges and promote a pending device to trusted
- a dedicated App Attest verifier module now exists
- a dedicated CloudKit/bootstrap module now exists
- the host can authenticate to CloudKit through a browser-to-localhost callback flow and sync pending devices
- startup can import pending CloudKit devices into local `pending_bootstrap` state

The fork plan is therefore only partially complete, not finished.

The main remaining gaps are:

- no full build or runtime validation has been completed yet
- no end-to-end Windows validation of the CloudKit web-auth flow has been completed yet
- the Apple-device management UI work is still not implemented
- hardening work such as rate limiting, deeper audit surfaces, and fresh proof at later sensitive boundaries is still not implemented
- the plan's broader lifecycle and operational work remains only partially covered

---

## Plan Revision Status

Yes, the fork plan needed revision based on the earlier CloudKit discussion, and that revision has already been applied in [apollo_fork_plan.md](apollo_fork_plan.md).

The important plan corrections now reflected there are:

- CloudKit is not just discovery; it is the pending-device and user-binding source
- CloudKit still is not the source of trust by itself
- App Attest is the live bootstrap proof, not the long-term streaming identity
- the Apollo client certificate remains the long-term trusted identity Apollo uses for streaming auth
- the Windows host is expected to call CloudKit directly through web APIs
- the intended operator flow is browser sign-in followed by a redirect back to `localhost`

No additional major plan rewrite is required right now. The status companion was the stale document.

---

## Milestone Coverage

### Milestone 0: discovery and design checkpoint

Status: completed

Completed work:

- trusted-device storage, runtime trust checks, and nvhttp routing were inspected
- Apollo's certificate-trust model was confirmed as the correct long-term anchor
- the implementation plan was updated to preserve Apollo certificate trust instead of replacing it

---

### Milestone 1: trusted-device data model

Status: completed

Completed work:

- trust status metadata added to the device model
- enrollment method metadata added
- certificate fingerprint metadata added
- CloudKit metadata fields added
- App Attest metadata fields added
- persistence and reload logic extended through the existing `named_devices` state

Primary files:

- [src/crypto.h](src/crypto.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)
- [src/config.h](src/config.h)
- [src/config.cpp](src/config.cpp)

---

### Milestone 1.5: auth boundary before pending-cert admission

Status: completed

Completed work:

- trusted, pending, denied, and missing device states are separated
- pending devices can match the TLS client certificate without gaining access to normal nvhttp routes
- bootstrap routing is separated from normal trusted-client authorization

Primary files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)

---

### Milestone 2: Apple verification

Status: implemented in code, not yet runtime-validated

Completed work:

- a dedicated App Attest verifier module was added
- first-contact attestation verification logic was added
- later assertion verification logic was added
- expected Apple bundle, team, environment, and root certificate configuration was added
- verified App Attest public key, receipt, environment, and counter metadata can now be persisted on device records

Primary files:

- [src/apple_attest.h](src/apple_attest.h)
- [src/apple_attest.cpp](src/apple_attest.cpp)
- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)
- [src/config.h](src/config.h)
- [src/config.cpp](src/config.cpp)

Remaining gap:

- the implementation has not yet been proven against the real Windows-host runtime and Apple production flow

---

### Milestone 3: CloudKit pending registration plus bootstrap API

Status: mostly implemented in code, not yet runtime-validated

Completed work:

- a dedicated Apple bootstrap and CloudKit coordination module was added
- CloudKit session persistence was added
- CloudKit owner lookup and pending-device query plumbing were added
- the Windows-host browser auth start and localhost callback flow was added
- admin API endpoints were added for auth status, auth start, callback completion, and manual sync
- startup sync now imports pending CloudKit devices into local `pending_bootstrap` records
- bootstrap activation now verifies against a CloudKit-backed pending-device lookup path

Primary files:

- [src/apple_bootstrap.h](src/apple_bootstrap.h)
- [src/apple_bootstrap.cpp](src/apple_bootstrap.cpp)
- [src/confighttp.cpp](src/confighttp.cpp)
- [src/nvhttp.cpp](src/nvhttp.cpp)
- [docs/api.md](docs/api.md)

Remaining gaps:

- the CloudKit web-auth credential shape still needs real Windows validation
- the plan's trust-policy engine is still effectively embedded logic rather than a separate configurable policy subsystem
- the user/device lifecycle behavior needs end-to-end validation with real CloudKit data

---

### Milestone 4: trust bridge

Status: implemented in code, not yet fully proven

Completed work:

- verified Apple bootstrap activation promotes a pending device into Apollo's existing trusted-device state
- promotion persists the trusted result and related Apple metadata
- startup and runtime paths reuse Apollo's existing trust model rather than introducing a parallel trust store

Primary files:

- [src/nvhttp.h](src/nvhttp.h)
- [src/nvhttp.cpp](src/nvhttp.cpp)

Remaining gap:

- there has not yet been a full compiled end-to-end reconnect proof showing a newly activated Apple device reconnecting as a normal trusted client on a real target environment

---

### Milestone 5: web UI

Status: not implemented

Missing work:

- Apple-specific device list and details views
- explicit UI for revocation and Apple enrollment metadata
- permissions editing surfaces tied to the new Apple enrollment flow

Note:

- some host-side admin API surfaces now exist, but the intended UI work from the plan has not been done

---

### Milestone 6: hardening

Status: not implemented

Missing work:

- fresh App Attest checks at later sensitive boundaries
- rate limiting for bootstrap attempts
- stronger audit surfaces and counters
- deeper conflict and lifecycle handling beyond the current core path

---

## Functional Requirement Coverage

### Covered or mostly covered in code

- FR-1 account-backed bootstrap: mostly covered in code through CloudKit plus App Attest plumbing, pending runtime validation
- FR-2 per-device identity: covered by certificate-based device records
- FR-3 local private key custody: unchanged and preserved by design
- FR-4 explicit host trust: covered by challenge plus verification plus promotion flow
- FR-5 persistent trust store: covered through existing trusted-device persistence
- FR-9 compatibility fallback: covered because legacy PIN pairing remains in place
- FR-10 headless operation: mostly covered at the host side because bootstrap does not require manual UI approval

### Partially covered

- FR-6 revocation: existing Apollo revocation behavior exists, but the Apple-specific lifecycle and UI around it are not yet complete
- FR-7 permission integration: the trusted-device model remains integrated with Apollo's permission fields, but no Apple-specific permission profile or UI workflow has been completed
- FR-8 auditable events: some logging exists through existing host paths, but the fuller audit surface from the plan is not implemented

---

## Acceptance Criteria Status

### Already true in code, subject to runtime validation

- Apollo can treat CloudKit as a pending-device source
- Apollo can perform a live Apple bootstrap challenge and activation exchange
- Apollo can create a trusted device record using the Apollo certificate
- legacy paired clients remain supported

### Not yet fully proven

- the custom client pre-registration flow is not yet validated against the real CloudKit environment
- activated-device reconnect without PIN has been wired but not fully proven in a real build-and-run validation pass

### Not yet done

- operator-facing Apple device management in the web UI

---

## Validation Status

### Completed validation

- editor diagnostics were clean for the touched Apple, nvhttp, config, and admin API files during implementation

### Missing validation

- full build
- `test_sunshine` run
- end-to-end Windows runtime validation
- real CloudKit browser-auth and callback validation
- real App Attest and CloudKit interoperability validation

This is the main reason the fork should be described as implemented in large part, but not finished.

---

## Remaining Work By Priority

### 1. Build and runtime validation

This is the immediate next step.

Reason:

- the core host code path is now present, so the highest-value next move is proving where it breaks in the real Windows build and runtime environment

### 2. CloudKit web-auth validation and adjustment

Reason:

- the biggest remaining implementation risk is the exact session and credential shape returned by the real Apple web-auth flow

### 3. End-to-end reconnect and lifecycle proof

Reason:

- the trust bridge is present in code, but it still needs proof that activation, persistence, restart, reconnect, and revocation all behave correctly together

### 4. Web UI implementation

Reason:

- the plan still expects device inspection and revocation surfaces beyond the current API-only host work

### 5. Hardening

Reason:

- the MVP security shape exists, but the deeper operational defenses from the plan are still pending

---

## Suggested Reading Order

For understanding the current implementation state:

1. [apollo_fork_plan.md](apollo_fork_plan.md)
2. [apollo_fork_plan_status.md](apollo_fork_plan_status.md)
3. [src/apple_attest.h](src/apple_attest.h)
4. [src/apple_attest.cpp](src/apple_attest.cpp)
5. [src/apple_bootstrap.h](src/apple_bootstrap.h)
6. [src/apple_bootstrap.cpp](src/apple_bootstrap.cpp)
7. [src/nvhttp.h](src/nvhttp.h)
8. [src/nvhttp.cpp](src/nvhttp.cpp)
9. [src/confighttp.cpp](src/confighttp.cpp)
10. [src/config.h](src/config.h)
11. [src/config.cpp](src/config.cpp)

---

## Bottom Line

No, we have not done everything the fork plan outlined.

Yes, the plan needed CloudKit-related revision earlier, and that revision is now already reflected in [apollo_fork_plan.md](apollo_fork_plan.md).

The current state is:

- the core host-side Apple bootstrap architecture is implemented in code
- the CloudKit and App Attest paths are implemented in first real form, not just as placeholders
- the remaining work is now dominated by validation, UI, lifecycle completion, and hardening rather than by missing core architecture
