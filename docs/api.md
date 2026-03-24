# API

Sunshine has a RESTful API which can be used to interact with the service.

Unless otherwise specified, authentication is required for all API calls. You can authenticate using
basic authentication with the admin username and password.

@htmlonly
<script src="api.js"></script>
@endhtmlonly

## GET /api/apps
@copydoc confighttp::getApps()

## POST /api/apps
@copydoc confighttp::saveApp()

## POST /api/apps/close
@copydoc confighttp::closeApp()

## DELETE /api/apps/{index}
@copydoc confighttp::deleteApp()

## GET /api/clients/list
@copydoc confighttp::getClients()

## GET /api/apple/cloudkit/status
Returns the host-side CloudKit auth status used by the Apple bootstrap flow.

## POST /api/apple/cloudkit/auth/start
Starts the host-side Apple CloudKit auth flow and returns the browser URL used for the localhost callback flow.

## GET /api/apple/cloudkit/callback
Completes the host-side Apple CloudKit auth flow after the browser redirects back to the local server.

## POST /api/apple/cloudkit/sync
Forces a CloudKit pending-device sync and imports pending Apple devices into the local trusted-device state as `pending_bootstrap` records.

## POST /api/clients/unpair
@copydoc confighttp::unpair()

## POST /api/clients/unpair-all
@copydoc confighttp::unpairAll()

## GET /api/config
@copydoc confighttp::getConfig()

## GET /api/configLocale
@copydoc confighttp::getLocale()

## POST /api/config
@copydoc confighttp::saveConfig()

## POST /api/apple/bootstrap/challenge
Issues a short-lived bootstrap challenge bound to the presented Apollo client certificate fingerprint.

## POST /api/apple/bootstrap/activate
Completes Apple bootstrap activation using the pending CloudKit registration and App Attest material. First activation supports App Attest attestation, and later proof points may use App Attest assertions with `client_data`.

## POST /api/covers/upload
@copydoc confighttp::uploadCover()

## GET /api/logs
@copydoc confighttp::getLogs()

## POST /api/password
@copydoc confighttp::savePassword()

## POST /api/pin
@copydoc confighttp::savePin()

## POST /api/reset-display-device-persistence
@copydoc confighttp::resetDisplayDevicePersistence()

## POST /api/restart
@copydoc confighttp::restart()

<div class="section_buttons">

| Previous                                    |                                  Next |
|:--------------------------------------------|--------------------------------------:|
| [Performance Tuning](performance_tuning.md) | [Troubleshooting](troubleshooting.md) |

</div>

<details style="display: none;">
  <summary></summary>
  [TOC]
</details>
