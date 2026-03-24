# Apollo Fork Plan: Apple Account Bootstrap for Certificate-Trusted Clients

## Document purpose
This document is a working implementation plan for a fork of the Apollo server.

The goal is to preserve Apollo's strengths as a high-quality Windows streaming host, especially its virtual display behavior, while replacing manual PIN-based first-time client approval with an Apple-account-driven bootstrap flow for custom visionOS and iOS clients.

This version of the plan is aligned to Apollo's current auth implementation:
- Apollo already uses certificate-based trusted devices for GameStream auth
- Apollo already persists trusted devices locally
- Apollo already relies on client certificates for the GameStream HTTPS API after pairing

The purpose of the fork is therefore not to replace Apollo's trust model. The purpose is to replace the first-time bootstrap UX while keeping Apollo's certificate-based trust model intact.

---

## Executive summary

### What stays
- Apollo remains the streaming host.
- Apollo remains Windows-first.
- Apollo keeps its virtual display behavior and per-client display identity behavior.
- Apollo continues to use device-level certificate trust for actual streaming authorization.
- Existing streaming, app launch, permission, clipboard, and display logic should remain functional.
- Legacy PIN pairing remains available during transition.

### What changes
- New Apple clients no longer need manual PIN entry in the host web UI.
- A custom Apple bootstrap flow is introduced.
- Each client generates its own local Apollo client certificate/keypair.
- Each Apple client also generates an App Attest key on-device.
- The client uploads its public Apollo certificate, App Attest key ID, and related metadata to the user's CloudKit data.
- Apollo treats CloudKit as pending registration and discovery only, not immediate trust.
- A pending Apple device becomes trusted only after a live CloudKit-bound App Attest verification succeeds over HTTPS when that client first contacts the host.
- After that first trust activation, Apollo continues using its normal certificate-based trust and auth flow.

### Implementation note
The current host implementation now includes:
- persisted CloudKit and App Attest metadata on device records
- a dedicated App Attest verifier module
- a dedicated Apple bootstrap module for CloudKit auth/session handling and pending-device sync
- admin API endpoints for CloudKit auth status, auth start, callback completion, and manual sync
- startup CloudKit sync into `pending_bootstrap` devices

The remaining risk is not architectural scope. It is the exact Apple web-auth credential shape for the Windows-host CloudKit session, which may still require adjustment once exercised against the real Apple flow.

### Current scope
This document is intentionally focused on:
- Apple bootstrap and trust activation
- host-side trusted-device data model
- host-side APIs and policy
- CloudKit discovery as pending registration
- App Attest challenge/response
- compatibility with Apollo's current certificate trust model
- post-MVP headless admin direction

---

## Baseline assumptions about Apollo
- Apollo is a Sunshine fork with a C++/CMake codebase and a web UI.
- Apollo already supports paired clients, per-device permissions, clipboard sync, app launch, and Windows virtual display behavior.
- Apollo already persists trusted client certificates in local state.
- Apollo already performs GameStream HTTPS client certificate verification after trust is established.
- Apollo's current PIN pairing path exists only to bootstrap device trust.
- Apollo's virtual display behavior is a key reason for choosing it as the base.

If implementation inspection shows different naming or internal boundaries than assumed here, preserve the architecture intent and adapt the exact file/module mapping accordingly.

---

## Product goal
A user should be able to install a custom visionOS or iOS client, sign in, and have the host trust that client without typing a PIN into the server UI.

The desired trust model is:
1. each client device has its own Apollo client certificate/keypair
2. the Apollo client private key never leaves the client device
3. the host stores trusted Apollo client identities explicitly
4. CloudKit registration only makes a device visible as pending, not trusted
5. a live App Attest attestation on first host contact is what turns the pending Apollo certificate into a trusted Apollo certificate
6. once trusted, the Apollo client certificate remains the actual identity Apollo uses for GameStream auth
7. future sensitive boundaries can optionally require fresh App Attest assertions in addition to the trusted Apollo certificate

This preserves the security shape of trusted devices while removing the bad UX of host-side PIN entry.

---

## Non-goals
- Do not attempt to make stock Moonlight clients support the new Apple bootstrap flow without changes.
- Do not remove the existing PIN flow on day one.
- Do not make CloudKit registration alone sufficient for trust.
- Do not make account identity alone sufficient for stream authorization.
- Do not use the App Attest key as the streaming certificate.
- Do not synchronize Apollo private keys across devices.
- Do not make CloudKit the source of truth for trusted devices.
- Do not redesign Apollo's virtual display system unless metadata plumbing requires small changes.

---

## High-level design

### Existing model
Today, the host learns to trust a new client via a pairing exchange that results in a client certificate being added to Apollo's trusted client state.

### New model
Introduce a new Apple bootstrap path:
1. Client signs in with Apple and uses the single CloudKit user account associated with the host owner.
2. Client generates a device-local Apollo client certificate/keypair.
3. Client generates an App Attest key on-device.
4. Client uploads pending registration material to CloudKit, including:
   - Apollo client certificate or equivalent public identity material
   - App Attest key ID
   - device identifier
   - device display name
   - platform and app metadata
5. Apollo observes or syncs that CloudKit data and creates a pending device record locally.
6. Apollo does not trust that record yet.
7. When the client first contacts Apollo over HTTPS, Apollo issues a live App Attest challenge.
8. The client answers using App Attest material and enough metadata to bind the response to the pending Apollo certificate.
9. If verification succeeds, Apollo inserts the Apollo certificate into its normal trusted-client certificate store and persists the verified App Attest public key metadata for later assertions.
10. Future GameStream auth continues through Apollo's existing certificate-based flow.

### Important design constraint
The trust anchor for streaming must remain device key material known to the host.

In this fork, that trust anchor remains the Apollo client certificate, not the App Attest key.

### Important CloudKit rule
CloudKit is pending registration, discovery, and user-binding only.

CloudKit must never be treated as sufficient proof to trust a client certificate.

For MVP, CloudKit may also act as the only source of pending-device data. A separate local pending-device file is not required unless caching, offline behavior, or operational complexity later make one worthwhile.

---

## Recommended rollout strategy

### Phase 1: additive implementation
Keep legacy PIN pairing intact.
Add a parallel Apple bootstrap pipeline.
Allow both flows behind configuration flags.

### Phase 2: custom-client-first
Custom visionOS and iOS clients use only the new CloudKit plus App Attest bootstrap flow.
PIN pairing remains available for legacy clients and recovery.

### Phase 3: optional hardening
Require fresh App Attest assertions at selected sensitive boundaries such as session start or admin actions.

### Phase 4: optional deprecation
Optionally disable legacy PIN pairing in environments that use only the custom clients.

---

## Functional requirements

### FR-1: account-backed bootstrap
Apollo must support account-backed bootstrap for Apple clients using CloudKit pending registration plus a first-contact live App Attest verification flow, with the Windows host authenticating to CloudKit through web APIs.

### FR-2: per-device identity
Each client installation must have a unique Apollo client certificate/keypair.

### FR-3: local private key custody
The Apollo client private key must remain on the device.

### FR-4: explicit host trust
Apollo must only trust devices that have been explicitly activated through live host-side verification.

### FR-5: persistent trust store
Apollo must persist trusted client identities so reconnects do not require reactivation.

### FR-6: revocation
Apollo must support removing trust for a device and revocation must take effect immediately.

### FR-7: permission integration
Activated devices must integrate with Apollo's existing per-client permission system.

### FR-8: auditable events
Apollo must log pending-device discovery, challenge issuance, activation success/failure, trust insertion, and revocation.

### FR-9: compatibility fallback
Apollo should retain the existing PIN flow until the custom Apple flow is stable.

### FR-10: headless operation
The MVP should not depend on a human approving devices in the web UI. The intended policy for MVP is single-user automatic trust activation after successful App Attest verification.

---

## Current Apollo findings that shape this plan

These findings are important because they determine the safest implementation path.

### Apollo already has a trusted-client certificate model
Apollo stores trusted devices as records that contain, at minimum:
- a server-side device UUID
- a trusted client certificate
- display metadata
- permission data

### Apollo already persists this state locally
Apollo already has a local trusted-device persistence mechanism. For MVP, extending this is preferable to introducing a new database unless the existing format becomes too limiting.

### Apollo already verifies client certificates at runtime
Apollo's GameStream HTTPS surface already uses client TLS certificates after a device is trusted.

### Apollo already propagates permissions into stream sessions
Once a trusted device launches or resumes, the permission model is already carried through the runtime streaming path.

### Main implementation implication
The easiest compatible path is:
- do not replace Apollo's runtime certificate-authenticated flow
- do replace the first-time trust bootstrap path
- insert trusted Apple devices into Apollo's existing trusted-client certificate state

---

## Proposed architecture changes

## 1) Introduce a bootstrap subsystem
Create a new host-side subsystem responsible for CloudKit-backed pending-device discovery and live trust activation.

### Responsibilities
- ingest or sync pending Apple device registrations from CloudKit
- resolve the single CloudKit user identity expected for this host
- normalize client metadata
- create and manage pending device records
- issue live App Attest challenges
- verify App Attest responses
- activate a pending Apollo certificate into trusted Apollo state
- persist trusted and pending device records
- bridge trusted device records into Apollo's existing trusted-client certificate model

### Suggested internal naming
- enrollment::service
- enrollment::cloudkit_registry
- enrollment::app_attest_verifier
- enrollment::store
- enrollment::trust_policy
- enrollment::bridge_to_trusted_clients

Naming can differ. The important point is a clean separation from the existing PIN flow.

---

## 2) Add a trusted-device model distinct from transient session state
Apollo already has a trusted client representation. Extend or wrap it with a richer model.

### Proposed record shape
```json
{
  "hostDeviceUuid": "server-generated-stable-uuid",
  "deviceId": "stable-client-generated-id",
  "accountSubject": "stable-cloudkit-user-id",
  "displayName": "Heidar Vision Pro",
  "platform": "visionOS",
  "appVersion": "1.0.0",
  "certificate": "pem",
  "certificateFingerprint": "sha256:...",
  "appAttestKeyId": "apple-app-attest-key-id",
  "cloudKitRecordName": "optional-cloudkit-record-id",
  "status": "pending_cloudkit|pending_activation|trusted|revoked|denied",
  "createdUtc": "timestamp",
  "lastSeenUtc": "timestamp",
  "enrollmentMethod": "cloudkit_app_attest",
  "permissionsProfile": "default_personal_device",
  "notes": "optional"
}
```

### Notes
- hostDeviceUuid is the server-side stable identifier Apollo should use for management, permissions, and session correlation.
- deviceId is client metadata and not the trust anchor.
- certificate is the trust anchor Apollo should later verify during normal TLS client-auth.
- accountSubject should be the single stable CloudKit user identity for the host owner.
- Avoid using mutable display names as identifiers.
- Keep key rotation in mind from the beginning, but do not implement it in MVP.

---

## 3) Add a trust policy engine
The host needs a deterministic way to decide what happens when a CloudKit-registered Apple device attempts first-time trust activation.

### Minimum policy modes
- single_user_auto_trust: any pending device registered to the configured CloudKit user may become trusted after successful App Attest activation
- single_user_first_contact_only: trust activation is allowed only if the pending device already exists in CloudKit and the account matches
- manual_approval: reserved for post-MVP if explicit operator approval is later desired
- disabled: Apple bootstrap path present but inactive

### Recommendation for MVP
Start with:
- single_user_auto_trust

This matches the intended headless setup:
- one CloudKit user owns the host
- all of that user's devices should automatically activate once they pass the live App Attest check

---

## 4) Add Apple bootstrap routes
Add Apple bootstrap and device-management routes without disturbing the existing streaming API surface more than needed.

### Important constraint
There should be no standalone pre-registration enrollment endpoint for MVP.

Pre-registration begins on the client when it signs in and uploads pending device metadata to CloudKit.

Apollo still needs a live HTTPS surface to finish trust activation.

These routes are not a separate enrollment system. They are simply the application-level request path Apollo needs in order to perform the live App Attest challenge/response after an unknown client certificate is seen.

### Proposed MVP routes
- POST /api/apple/bootstrap/challenge
- POST /api/apple/bootstrap/activate
- GET /api/devices
- DELETE /api/devices/{hostDeviceUuid}

The exact paths can change. The important boundary is:
- CloudKit handles pending registration and discovery
- Apollo handles live challenge/response and trust activation

If desired, these routes can be folded into an existing first-contact flow rather than presented as a user-visible "enrollment API", but Apollo still needs some request path that can carry the challenge and response.

### Request fields for MVP
POST /api/apple/bootstrap/challenge
```json
{
  "device_id": "...",
  "app_attest_key_id": "..."
}
```

POST /api/apple/bootstrap/activate
```json
{
  "challenge_id": "...",
  "attestation": "...",
  "assertion": "...",
  "client_data": "{\"challenge\":\"...\",\"cert_fingerprint\":\"sha256:...\"}",
  "app_attest_key_id": "...",
  "account_subject": "..."
}
```

### Response examples
Trusted:
```json
{
  "status": "trusted",
  "deviceId": "...",
  "hostDeviceUuid": "...",
  "permissions": ["view_streams", "list_apps"]
}
```

Pending:
```json
{
  "status": "pending_cloudkit",
  "deviceId": "..."
}
```

Denied:
```json
{
  "status": "denied",
  "reason": "app_attest_verification_failed"
}
```

---

## 5) Apple verification abstraction
The host must understand the single CloudKit user identity and verify the Apple material needed for trust activation.

### Design guidance
- Do not trust unsigned client claims or unverified CloudKit metadata.
- Verify the Apple material needed to identify the intended user and to validate App Attest challenge/response.
- Extract a stable CloudKit-linked account subject.
- Fail closed on verification errors.

### Abstraction
Implement an abstraction even if only Apple is supported initially.

Suggested interface:
```cpp
struct VerifiedIdentity {
  std::string provider;
  std::string subject;
  std::string displayName;
};

class IdentityVerifier {
public:
  virtual VerificationResult verifyCloudAccount(const PendingDeviceRecord& record) = 0;
  virtual VerificationResult verifyAppAttest(const BootstrapActivationPayload& payload) = 0;
};
```

### MVP provider support
- Apple only

### Later extensibility
- Microsoft
- Google
- custom OIDC

---

## 6) Bridge activation to Apollo's trust model
This is the most important implementation detail.

The new flow should ultimately insert or update the same host-side trust state that Apollo checks when deciding whether a client certificate is trusted.

### Desired outcome
After successful live activation, Apollo should behave as if the client certificate had already been paired, without requiring the old PIN UI.

This is not pairing emulation. The real bridge target is Apollo's trusted-client certificate state.

### Implementation options

#### Option A: reuse existing trusted-client storage directly
Pros:
- minimal runtime branching
- existing permission and lookup paths keep working
- smallest compatibility risk

Cons:
- storage format may be tightly coupled to legacy naming
- richer Apple metadata may become awkward

#### Option B: create a canonical trusted-device store and adapt Apollo to read from it
Pros:
- cleaner long-term architecture
- easier future key rotation and audit support

Cons:
- larger refactor

### Recommendation
For MVP, prefer Option A if the existing trusted-client storage is simple enough.

Also treat live runtime updates as mandatory. On trust activation, revocation, and future rotation, the implementation must update both:
- persisted state
- in-process trust structures

---

## 7) Web UI changes
Apollo already has a web UI. Extend it to manage the new device model.

### Required UI areas
- Devices page
- Device details page
- Revocation action
- Permissions assignment
- Feature flags and bootstrap policy settings

### MVP UI requirements
- list trusted devices
- revoke trusted device
- show which devices came from legacy PIN pairing vs CloudKit/App Attest activation

### MVP note
The system should be designed to work headlessly.

The web UI is useful for inspection and revocation, but not required for first-time approval in the single-user MVP.

### Nice-to-have
- show last seen
- show platform and app version
- show account identifier
- show certificate fingerprint

---

## 8) Client permissions integration
Apollo already has a permission model. Newly activated devices should enter that model immediately.

### Recommended default permissions for MVP
For a conservative default:
- view_streams
- list_apps

For a practical personal-device profile:
- view_streams
- list_apps
- launch_apps
- mouse_input
- keyboard_input
- clipboard

### Recommendation
Tie default permissions to a named profile.

Example:
- default_read_only
- default_personal_device
- default_full_trust

For the stated single-user setup, default_personal_device is a sensible MVP default if that matches the intended UX.

---

## 9) Device lifecycle operations
Support more than just first activation.

### Required lifecycle operations
- first CloudKit registration
- first live activation
- reconnect using existing trust
- revoke device
- rename device
- re-register after uninstall
- duplicate device detection
- future key rotation support

### Edge case handling
- Same CloudKit account, same display name, different certificate: treat as a distinct device in MVP.
- Same deviceId, different certificate: reject in MVP unless explicitly handled as recovery.
- Revoked certificate attempts reconnect: reject with a precise error.

### Important policy rule for MVP
The server is intended to be bound to a single CloudKit user. All devices for that user should automatically activate after successful App Attest verification.

---

## 10) Audit and observability
Add structured logs and, if Apollo has metrics hooks, basic counters.

### Log events
- pending CloudKit device discovered
- App Attest challenge issued
- App Attest verification succeeded or failed
- trust policy result
- trusted device persisted
- trusted device revoked
- device reconnect accepted or rejected
- certificate mismatch detected

### Suggested counters
- pending_devices_discovered_total
- bootstrap_challenges_issued_total
- bootstrap_trusted_total
- bootstrap_denied_total
- trusted_devices_total
- device_auth_failures_total

---

## Security model

### Core principles
- Apollo private keys and client private keys stay on their respective devices.
- CloudKit registration is not enough by itself; only live App Attest activation can create trust.
- The App Attest key is a bootstrap proof, not the streaming identity.
- The Apollo client certificate remains the streaming identity Apollo trusts long-term.
- Trust activation should be resistant to replay.
- Trust decisions should be auditable.
- Revocation should take effect immediately.

### Minimum security requirements
- verify the relevant Apple account and App Attest inputs
- require TLS for bootstrap endpoints
- require a live App Attest challenge/response before trusting a pending certificate
- reject conflicting registrations unless explicitly handled as recovery later
- store certificate fingerprints for operator review
- rate-limit bootstrap attempts
- avoid logging raw Apple tokens, attestation blobs, or assertions

### Strongly recommended
- bind challenges to a short-lived bootstrap session
- explicitly display certificate fingerprints in the UI
- keep a bounded audit trail of trust transitions

### Optional future hardening
- require fresh App Attest assertions at selected sensitive boundaries
- two-device approval flow
- signed enrollment manifests

---

## Proposed Apple bootstrap flow

## MVP flow: CloudKit pending registration plus first-contact activation
1. Client signs in with Apple and CloudKit.
2. Client generates an Apollo client certificate/keypair locally.
3. Client generates an App Attest key locally.
4. Client uploads pending metadata to CloudKit, including the Apollo certificate, App Attest key ID, and device metadata.
5. Apollo observes or syncs that CloudKit data and creates a pending device record locally, but does not trust it yet.
6. On the first live HTTPS contact from that device, Apollo issues an App Attest challenge.
7. The client answers using the App Attest key and enough metadata to bind the response to the pending Apollo certificate.
8. Apollo verifies the challenge/response and, if valid, inserts the Apollo certificate into its trusted-client store.
9. Future connections proceed through Apollo's existing certificate-based authentication flow.

### Pros
- matches the intended architecture
- avoids manual PIN entry
- keeps Apollo's certificate-based trust model intact
- avoids blindly trusting whatever appears in CloudKit

### Cons
- requires Apple-specific bootstrap support in the host
- requires both CloudKit discovery logic and Apollo-side HTTPS bootstrap logic

## Post-MVP flow: fresh proof at sensitive boundaries
1. The client continues using the previously trusted Apollo certificate for normal nvhttp authentication.
2. At selected boundaries such as session start, device relink, revocation recovery, or admin APIs, Apollo issues a fresh App Attest challenge.
3. The client returns a fresh App Attest assertion.
4. Apollo verifies the assertion before allowing the sensitive action to continue.

### Recommendation
Structure the MVP bootstrap so that post-trust fresh-assertion checks can be added without rewriting the trust store or the normal certificate flow.

---

## Storage plan

### Initial recommendation
Use Apollo's existing local trusted-client persistence approach if it can cleanly store the extra metadata.

### If new storage is needed later
Add a separate structured store dedicated to trusted and pending devices.

Possible approaches:
- JSON for MVP simplicity
- SQLite for better lifecycle and audit support later

### Recommendation
- Use the existing JSON-backed state for MVP if practical.
- Consider a separate canonical store only if the legacy state file becomes too awkward.

### Minimum persisted entities
- trusted devices
- revocation state
- device permissions mapping
- audit trail or bounded audit log

For MVP, pending CloudKit registrations do not need to be persisted locally if CloudKit is treated as the authoritative pending source.

Apollo may still need a short-lived in-memory bootstrap session store for:
- issued App Attest challenges
- challenge expiry
- anti-replay state
- in-flight trust activation context

---

## Backward compatibility strategy

### Requirements
- Existing paired clients should continue to work.
- Existing permission data should continue to apply.
- Legacy PIN endpoints should remain operational during transition.
- The host should clearly distinguish legacy_paired vs cloudkit_app_attest devices.

### Migration behavior
On startup, load legacy paired devices into the unified device model with:
- enrollmentMethod = legacy_pin
- status = trusted

No forced migration is required initially.

### Compatibility expectation
These changes should not materially affect legacy Moonlight clients beyond ordinary regression risk from touching shared trusted-device storage and routing.

---

## Suggested implementation workstreams

## Workstream A: repository reconnaissance
Agent should inspect:
- where trusted client certificates are stored
- where client permissions are stored
- where the web UI PIN pairing page is implemented
- where auth and handshake decisions check trusted certificate status
- where GameStream and admin endpoints are defined
- how Apollo serializes config and trusted-device state

### Deliverable
Short internal notes mapping current files and modules to the plan below.

## Workstream B: trusted-device domain model
Add the trusted-device and pending-registration data structures and serialization.

### Deliverable
- new structs or classes
- persistence layer
- unit tests for serialization and migration from legacy state if applicable

## Workstream C: Apple verification
Add an Apple-specific verification abstraction and implementation.

### Deliverable
- verification interface
- CloudKit account handling as needed
- App Attest verifier
- validation tests

## Workstream D: bootstrap APIs
Add the Apple bootstrap and device-management endpoints.

### Deliverable
- endpoint handlers
- request validation
- structured error responses
- API tests if present in repo

## Workstream E: trust bridge
Make successful live activation create host trust equivalent to successful pairing.

### Deliverable
- new trust insertion path
- reconnect path using activated device trust
- regression tests proving existing paired-client logic still works

## Workstream F: web UI
Add pages and components for trusted device inspection and revocation.

### Deliverable
- device list view
- revoke device action
- permissions editing integration

## Workstream G: logging and observability
Add structured logs and basic counters.

### Deliverable
- log entries at major transitions
- optional metrics if the repo already has a suitable pattern

---

## Suggested milestone plan

### Milestone 0: discovery and design checkpoint
- inspect trusted-client storage
- inspect permission system integration points
- inspect API and web UI structure
- confirm how runtime trust caches are updated

### Milestone 1: trusted-device data model
- add internal trusted and pending device entities
- persist trusted devices locally
- source pending devices from CloudKit for MVP unless a local cache is later justified
- add migration view for legacy paired devices

### Milestone 1 implementation note
The first implementation slice should extend Apollo's existing `named_devices` state rather than introducing a separate canonical store.

That slice should:
- add explicit trust status metadata to trusted-device records
- add enrollment method metadata so legacy PIN pairing and future CloudKit/App Attest activation can share one device model
- add a stored certificate fingerprint for stable device inspection and later activation matching
- normalize trust insertion so legacy pairing already exercises the same persistence and in-process trust refresh path that Apple activation will later reuse

This keeps the initial code change low-risk while creating the exact bridge point the Apple bootstrap work will need next.

### Milestone 1.5: auth boundary before pending-cert admission
Before Apollo allows `pending_bootstrap` certificates through the HTTPS verification path, it should explicitly separate:
- certificate matched a known device record
- device is fully trusted for normal nvhttp routes
- device is only eligible for bootstrap routes

That intermediate slice should:
- add route-level auth helpers that distinguish trusted, pending-bootstrap, denied, and missing device states
- enforce trusted-only access on existing streaming and control endpoints
- register bootstrap route placeholders so the intended request surface exists before Apple verification is wired in

This avoids a dangerous transition state where a pending device could reach existing nvhttp handlers that were originally written assuming every verified certificate is fully trusted.

### Milestone 2: Apple verification
- resolve the relevant CloudKit account identity inputs
- verify first-contact App Attest attestation and later assertions
- add config for expected Apple app and environment identifiers
- persist verified App Attest public key, receipt, environment, and counter metadata

### Milestone 3: CloudKit pending registration plus bootstrap API
- ingest or sync pending CloudKit registrations
- implement Windows-host CloudKit web auth with browser redirect back to localhost
- implement live bootstrap challenge and activate endpoints
- create pending and trusted records
- enforce trust policy

### Milestone 3 implementation note
After the auth-boundary slice, the next host-side bootstrap step should be split in two parts:
- first, allow `pending_bootstrap` certificates to be matched at HTTPS verification time while keeping normal nvhttp routes trusted-only
- second, issue short-lived in-memory bootstrap challenge sessions and validate challenge binding, expiry, and certificate fingerprint before real Apple verification is wired in

The current implementation has completed that scaffolding and the next bridge step on top of it:
- `POST /api/apple/bootstrap/challenge` now issues short-lived in-memory challenge sessions bound to the client certificate fingerprint
- `POST /api/apple/bootstrap/activate` now runs through a dedicated Apple-verification result boundary instead of returning a hard-coded placeholder response
- a verified activation now promotes the pending device into Apollo's normal trusted-device state using the same persistence and reload path already exercised by legacy pairing
- failed verification currently leaves the device in `pending_bootstrap` so transient or infrastructure errors can be retried without widening access to normal nvhttp handlers
- the verifier itself remains an abstraction boundary in code, so real Apple verification and later CloudKit-backed pending lookup can be added without restructuring the routing or trust model

This means Apollo can expose a real bootstrap request surface and prove the pending-device routing model safely before CloudKit ingestion and App Attest verification are added.

### Milestone 4: trust bridge
- ensure activated devices can reconnect as authorized clients
- ensure no PIN is required for activated Apple clients

### Milestone 5: web UI
- manage trusted devices
- revoke devices
- assign permissions

### Milestone 6: hardening
- fresh App Attest assertions at selected sensitive boundaries
- rate limiting
- stronger audit surfaces

---

## Acceptance criteria

### MVP acceptance criteria
- A custom client can pre-register its Apollo certificate and App Attest key ID through CloudKit.
- Apollo can treat CloudKit as the pending-device source for first-time trust activation.
- Apollo can perform a live App Attest challenge/response on first HTTPS contact.
- Apollo can create a trusted device record using the Apollo certificate.
- Apollo can grant default permissions to that device.
- The activated device can reconnect without manual PIN entry.
- An operator can view and revoke trusted devices in the web UI.
- Legacy paired clients still work.

### Security acceptance criteria
- Invalid Apple bootstrap material is rejected.
- Revoked devices cannot reconnect.
- Duplicate-key and conflicting-key scenarios are handled deterministically.
- Raw private keys are never persisted by the host.

---

## Testing strategy

## Unit tests
- Apple verification decisions
- trust policy decisions
- trusted-device serialization
- duplicate detection
- future key rotation rules

## Integration tests
- successful bootstrap creates trusted device
- pending CloudKit registration flow
- bootstrap denial flow
- reconnect after trust
- revoke then reconnect denied
- legacy paired client still works

## Manual tests
- first-time bootstrap from custom client
- host restart and trust persistence
- device rename
- permission edits after activation
- multiple devices under one CloudKit account
- uninstall and reinstall of client

---

## Risks and mitigations

### Risk: Apollo trust internals are tightly coupled to PIN-era assumptions
Mitigation:
- add an adapter layer where needed
- avoid invasive refactor until storage and handshake paths are understood

### Risk: CloudKit becomes an accidental source of truth for trust
Mitigation:
- treat CloudKit as pending registration and discovery only
- require Apollo-side live bootstrap before trust
- persist trusted state locally in Apollo

### Risk: account identity becomes an accidental substitute for device trust
Mitigation:
- require persisted device certificate trust
- require live App Attest activation before trusting the certificate

### Risk: Apple verification complexity slows delivery
Mitigation:
- isolate verifier behind an interface
- support Apple only at first

### Risk: UI work slows core host changes
Mitigation:
- land persistence and bootstrap first
- keep the MVP headless
- add UI primarily for inspection and revocation

---

## Open questions the agent should validate in the codebase
These are not blockers to starting work, but they should be answered early during Milestone 0.

1. Where exactly is Apollo's trusted client certificate data stored?
2. Which runtime structures must be updated in addition to persisted state when trust changes?
3. Does Apollo's current GameStream auth path require anything beyond a trusted client certificate record and metadata?
4. Is Apollo's permission model keyed by client certificate, server-side UUID, client name, or a mix?
5. Which web UI files implement the existing PIN and device management pages?
6. Is there any reusable abstraction for external verification, or will Apple verification be fully new?

---

## Recommended first PR
The first coding-agent PR should not attempt the entire feature.

### First PR scope
- repository reconnaissance notes
- extend the existing trusted-device record with trust status, enrollment method, and certificate fingerprint metadata
- persist those new fields through the existing `named_devices` state file
- refactor trust insertion so legacy PIN pairing and future Apple activation can share one authoritative runtime refresh path
- legacy-device migration view if feasible
- no UI yet
- no Apple verification yet
- no bootstrap integration yet
- no separate pending-device persistence yet for MVP

### Why
This reduces risk and makes the next PRs more deterministic.

---

## Recommended second PR
- Apple verifier abstraction and implementation
- CloudKit pending-registration ingestion
- bootstrap challenge and activate endpoints
- trust policy
- basic API tests

---

## Recommended third PR
- trust bridge into Apollo's existing trusted-client certificate system
- reconnect flow without PIN
- regression coverage for legacy clients

---

## Recommended fourth PR
- web UI for trusted device inspection and revocation
- permissions editing surfaces

---

## Final recommendation to the agent
Treat this project as a host trust-model extension, not as a simple replace-PIN-with-OAuth patch.

The correct end state is:
- CloudKit pending registration discovers candidate Apple devices
- live App Attest activation establishes whether a pending Apollo certificate may become trusted
- the Apollo client certificate remains the long-term device identity Apollo trusts
- Apollo persists trusted devices explicitly
- streaming authorization uses Apollo's existing certificate-based trust model
- virtual display behavior remains untouched unless metadata plumbing requires small changes

That approach keeps the project aligned with Apollo's strengths while removing the worst part of first-time client onboarding.

---

## Post MVP plan

### 1) Fresh App Attest checks at selected sensitive boundaries
After initial trust activation succeeds, Apollo should continue using the trusted Apollo client certificate as the main authentication mechanism.

For Apple clients, add optional fresh App Attest assertion checks at selected boundaries such as:
- session start
- device recovery or relink
- revocation recovery
- sensitive control-plane actions

This should not be added to every streaming packet or the stream hot path.

### 2) Headless administration using client certificate authentication
All admin actions exposed in the current API should eventually be authenticated through the same certificate-based process as nvhttp.

The goal is:
- a trusted client certificate authenticates the caller
- Apollo authorizes admin actions based on explicit device permissions
- the custom client can administer the server without depending on the current admin cookie or session model

Possible approaches:
- add a certificate-authenticated mode to the current admin API
- or introduce a parallel certificate-authenticated admin API first and consolidate later

Either way, the long-term direction should be a more headless model where trusted client certificates can manage the host subject to explicit permissions.

### 3) Separate canonical trust store if the legacy state becomes limiting
For MVP, extending Apollo's existing state is preferred.

Post-MVP, consider a cleaner canonical trust store if the existing format becomes too coupled to PIN-era assumptions or too awkward for:
- richer Apple metadata
- audit trails
- key rotation
- multi-surface authorization policy

---

## Addendum: App Attest bootstrap design for Apple clients

This section clarifies how Apple App Attest should fit into the architecture.

### Goal
Use App Attest as an extra proof that a newly activating Apple client is:
- running the real app
- on real Apple hardware
- presenting bootstrap material from the same app install that generated the App Attest key

This is not a replacement for Apollo's trusted-client certificate model. It is an additional bootstrap signal used to activate trust in a separate Apollo client certificate.

### Important mental model
Treat the system as having two separate keys on Apple clients:

1. Apollo client identity key
- generated by the client app for Apollo trust
- Apollo stores the public certificate as the trusted streaming identity
- this is the identity Apollo ultimately trusts for later GameStream and admin auth flows

2. App Attest key
- generated through Apple's App Attest APIs
- used only to prove this bootstrap request came from a genuine copy of the Apple app on Apple hardware
- this key is an authenticity proof, not the streaming identity itself

Recommendation: do not use the App Attest key itself as the Apollo streaming certificate.

### What the client sends during Apple bootstrap
For first-time Apple trust activation, the client should send:
- the previously CloudKit-registered Apollo client certificate or public identity material
- App Attest keyId
- live App Attest response material required by the chosen Apple verification flow
- enough account and device context to bind the live request to the pending CloudKit record

### What the server should do
On first-time Apple trust activation:
1. locate a pending device record from CloudKit using expected account and device metadata
2. accept the Apollo client certificate already associated with that pending record
3. accept the App Attest keyId plus the live response material
4. verify the App Attest data server-side
5. only if verification succeeds, persist the Apollo client certificate as a trusted Apollo client

This means the trust decision becomes:
- I trust this Apollo client certificate because it was pre-registered through the owner's CloudKit account and was later activated by a successful live App Attest exchange from the real app on real Apple hardware.

### CloudKit's role
CloudKit can be used as a registry and sync store for Apple-side metadata, for example:
- Apollo client certificate
- App Attest keyId
- pending registration timestamp
- friendly device name
- platform and app version
- status flags

However, CloudKit must not be the thing that grants trust by itself.

Do not implement logic like:
- if a certificate appears in CloudKit, Apollo should automatically trust it

Instead, use this rule:
- CloudKit = registry and discovery
- Apollo HTTPS live challenge and response = actual trust activation

For MVP, CloudKit can remain the authoritative pending-device source, with Apollo persisting only the trusted result and any short-lived challenge state it needs locally or in memory.

### Why CloudKit alone is not enough
CloudKit registration can tell Apollo which devices the owner intends to use.

But App Attest only adds real value when Apollo can issue a fresh challenge and receive a fresh proof tied to that challenge.

Without that live exchange, an old blob or stale registration could be replayed.

### Suggested implementation phases
#### Phase A - initial Apple bootstrap activation
- sync pending device data from CloudKit
- implement an Apple-only bootstrap challenge and activation endpoint in Apollo
- accept live App Attest material plus the previously registered Apollo certificate
- verify App Attest server-side
- if valid, add the Apollo certificate to Apollo's trusted-client store

#### Phase B - fresh proof on sensitive actions
After initial activation, Apollo may require a fresh App Attest assertion for actions such as:
- creating a first streaming session after sign-in
- re-linking a device
- re-authorizing a client after revocation
- certificate-authenticated admin APIs

This should not be added to every low-level streaming packet.

### Cross-platform limitation
App Attest is Apple-platform only.

So the code should be structured so that:
- Apple clients can use Apollo client certificate plus App Attest bootstrap
- non-Apple clients can keep using legacy pairing or another future bootstrap path
- the core trusted-client store remains platform-neutral

### What the agent should avoid
Do not:
- make App Attest the only trust mechanism in the whole product
- replace Apollo's trusted client identity with the App Attest key directly
- auto-trust CloudKit records without a live App Attest exchange
- couple the streaming hot path tightly to App Attest verification

### Minimal successful outcome
A successful first implementation would achieve all of the following:
- Apple client generates an Apollo client certificate/keypair
- Apple client generates an App Attest key and registers pending metadata through CloudKit
- Apollo discovers the pending device record but does not trust it yet
- Apollo verifies live App Attest evidence during first host contact
- Apollo stores the Apollo client certificate as trusted
- later connections from that client can proceed without manual PIN entry

That is the intended shape of the feature.
