# Authentication and security design

This document explains how Waveline logs in, what is stored where, and how to revoke access.

## Goals

* No Spotify password is ever entered on the 3DS.
* No client secret exists anywhere: each user brings their own **public** Client ID, and the OAuth flow is Authorization Code with **PKCE** (RFC 7636).
* Access and refresh tokens are never written to logs or shown on screen.
* A long-lived refresh token is **never** put inside a QR code.
* Credentials at rest on the SD card are encrypted and bound to the console.
* Nothing from Spotify (tokens, user ID, account data) is sent to LRCLIB.

## PC setup tool flow

```
 PC (Waveline-Setup.exe)                         Spotify                    3DS (Waveline)
 ─────────────────────────                         ───────                    ────────────────
 1. user pastes Client ID
 2. code_verifier = 64 random bytes (base64url)
    challenge = BASE64URL(SHA256(verifier))
 3. open browser ─────────► accounts.spotify.com/authorize
                             ?response_type=code&client_id=…&code_challenge=…
                             &code_challenge_method=S256&state=<random>
                             &redirect_uri=http://127.0.0.1:8888/callback&scope=…
 4. user logs in on Spotify's site, approves
 5. browser ◄── redirect to 127.0.0.1:8888/callback?code=…&state=…
    (state is verified)
 6. POST /api/token  grant_type=authorization_code, code, verifier, client_id
    ◄── access_token, refresh_token
 7. GET /v1/me (verifies the account works; shows "Connected as …")

 8a. QR handoff                                                            9a. camera scans QR
    random 32-byte key K, random session id, 10-min expiry                     S3DS1;<ip>:<port>;<sid>;<K>
    body = AES-256-GCM_K({client_id, refresh_token, display_name})        10a. GET http://<ip>:<port>/handoff/<sid>
    QR  = "S3DS1;<LAN-IP>:<port>;<sid>;<K>"                                     decrypt + verify tag
    one HTTP response, then the listener closes                           11. POST /api/token (refresh) → access token
                                                                               GET /v1/me → signed in
 8b. SD card: write SD:/3ds/Waveline/config.json                         9b. import on start, delete the file
```

### Scopes requested
`user-read-playback-state user-modify-playback-state user-read-currently-playing user-read-recently-played user-library-read user-library-modify playlist-read-private playlist-read-collaborative user-follow-read`

## Phone sign-in (no PC)

Builds made with `SETUP_PAGE_URL` offer **Sign in with phone**. It is the same Authorization Code + PKCE flow, but the browser part runs on the user's phone, the token exchange runs on the 3DS, and the two talk over the home Wi-Fi. No QR codes are involved.

```
 3DS                                          phone (static page)                 Spotify
 ───                                          ───────────────────                 ───────
 1. verifier = 48 random bytes (kept on 3DS)
    challenge = BASE64URL(SHA256(verifier)), state = 16 random bytes
    listens on TCP 80 (or 47850-47859), shows its address, e.g. 192.168.1.23
    start link = <page>#v=1&c=<challenge>&s=<state>[&id=<client id>]&h=<address>
                 ◄── user types the address ──  2. GET http://<3DS>/
    302 → start link ─────────────────────────►    page reads the #fragment (never
                                                   sent to the web server), asks for
                                                   the Client ID if needed
                                                3. ──────────────────────────────────► /authorize
                                                   (client_id, challenge, S256,
                                                    state = <state>.<client id>.<address>,
                                                    redirect_uri = page)
                                                4. ◄── redirect to <page>?code=…&state=…
                                                   page removes ?code from history
                                                5. user taps "Send to my 3DS":
    ◄──── GET http://<3DS>/c?s=<state>&id=<client id>&code=<code>
 6. checks state, answers "Sent to your 3DS",
    POST /api/token (code + verifier) ─────────────────────────────────────────────► 
    ◄── refresh token → account.dat (encrypted, as above)
```

* **Plain HTTP inside the home network.** The only secret-like value that crosses the LAN is the **authorization code**. Spotify accepts it once, only for a few minutes, and only together with the PKCE verifier, which never leaves the 3DS. Someone who captured it could not use it. No refresh or access token ever leaves the 3DS.
* **The listener** runs only while the sign-in screen is open and stops after a successful sign-in. It answers just two requests: `/` (a redirect to the start link) and `/c?…` (the reply, checked against the state). Anything else gets a 404, and requests are capped at 4 KB.
* **The start link** holds no secret: the challenge is public by design. Anyone on the same network could open it while the screen is open and log in with *their own* Spotify account, so the 3DS would be signed in to their account. You would see their name on the 3DS. This risk is the same as someone photographing a QR code.
* **The `state` value** ties the reply to the sign-in started on that 3DS. A reply from another session is rejected.
* **Why a tap.** The page sends only when **Send to my 3DS** is tapped. Browsers drop an automatic navigation right after load from history, which would break retrying with Back.
* **What the page stores.** The page is static (HTML/CSS/JS on GitHub Pages). It makes no network requests of its own, loads nothing from third parties, sends no `Referer` and uses a strict Content-Security-Policy.
  * It never sees the verifier or any token.
  * It keeps the in-progress sign-in in the tab's `sessionStorage`, cleared by **I'm signed in**.
  * It keeps the Client ID in `localStorage`, for convenience. The Client ID is public.
* **Redirect URI.** The page's address must be listed as a Redirect URI in the Spotify app. Spotify only allows HTTPS for non-loopback redirect URIs, which is why a hosted page is needed. The 3DS itself cannot be the redirect target.
* **Requirements.** The phone must be able to reach the 3DS: same Wi-Fi, and no "client isolation" (common on guest networks). Otherwise use the PC method.

## The PC QR code

The QR code contains **no Spotify token**. It holds:

* the PC's LAN IPv4 address and port (47830–47849),
* a random session id (128 bits),
* a random one-time AES-256 key (256 bits).

The login itself is fetched over the local network and is encrypted with AES-256-GCM. The associated data `S3DS-handoff-v1|<sid>` binds it to the session. The setup tool:

* serves the encrypted body **once**, then closes the listener;
* expires it after **10 minutes** even if unused;
* only answers on the address shown in its window.

A photo of the QR code taken after it has been used or has expired is worthless. While the code is still live, someone on the same network who photographs it could fetch the login first. The 3DS would then report "expired or already used", which you would notice. If that happens, revoke access (below) and repeat the setup. The handoff is plain HTTP inside your LAN; confidentiality and integrity come from the AES-GCM layer, not from the transport.

The 3DS only accepts QR codes whose host part is a numeric IPv4 address. A malicious QR code cannot point it at an arbitrary internet host.

## Storage on the 3DS

`SD:/3ds/Waveline/account.dat`:

| Field | Size |
|---|---|
| magic `S3DA` | 4 |
| version (1) | 1 |
| salt | 16 |
| nonce | 12 |
| AES-256-GCM ciphertext + 16-byte tag (AAD `S3DS-account`) | n |

The key is `SHA-256("Spotify3DS/account-key/v1" ‖ console secret ‖ salt)`. The label keeps the app's original name so existing logins stay readable. The console secret comes from the system's console-unique hash (`CFG:GenHashConsoleUnique`) and the local friend code seed. Copying `account.dat` to another console therefore does not work there.

**Limits (honest version).** This protects against casual theft of the SD card contents. Homebrew running on the same console can derive the same key. That is a limit of any app on a device without a user-protected keystore. The refresh token can always be revoked server-side.

Refresh tokens are rotated: when Spotify returns a new refresh token, `account.dat` is rewritten. If Spotify answers `invalid_grant` (revoked or expired), the app switches to a *Revoked* state and asks you to sign in again.

## What the release contains

The release contains **no credentials**. `config.example.json` holds placeholders only. Tokens are always created on the user's own devices.

A build may contain a **built-in Client ID** (`SPOTIFY_CLIENT_ID`). A Client ID is public by design (it is sent in every login URL), and PKCE needs no secret, so this is safe. However, Spotify's Development Mode limits one Client ID to 5 accounts, each added by the app owner, so a built-in ID is only suitable for a small group.

## Logging

Waveline has no file log. Error messages shown to the user never include tokens, `Authorization` headers or request bodies to the token endpoint.

## Revoking access

* **On the 3DS:** Settings → Spotify account → *Disconnect Spotify* deletes `account.dat`.
* **Server-side (recommended if a device is lost):** <https://www.spotify.com/account/apps/> → your app → *Remove access*. Every refresh token issued to that Client ID for your account stops working.
* **Nuclear option:** delete the app in <https://developer.spotify.com/dashboard>.

## Spotify Web API status (checked December 2026)

Spotify changed Development Mode in February 2026 (migration guide and changelog on developer.spotify.com). Waveline is written for the new rules:

* The app owner needs Premium, and up to 5 users can be added under User Management.
* Search returns at most 10 results per page; Waveline pages with `offset`.
* Playlist contents (`/playlists/{id}/items`) are only readable for playlists you own or collaborate on. Others can still be **played**.
* `artists/{id}/top-tracks` and the browse endpoints were removed. The artist page shows "Popular" via a search for the artist instead.
* Saving to the library uses `PUT/DELETE /me/library` with Spotify URIs.
* All Player endpoints (play, pause, seek, volume, transfer, queue) remain available. They require Premium.
