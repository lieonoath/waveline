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

Builds made with `SETUP_PAGE_URL` offer **Sign in with phone**. It is the same Authorization Code + PKCE flow, but the browser part runs on the user's phone and the token exchange runs on the 3DS:

```
 3DS                                          phone (static page)                 Spotify
 ───                                          ───────────────────                 ───────
 1. verifier = 48 random bytes (kept on 3DS)
    challenge = BASE64URL(SHA256(verifier))
    state = 16 random bytes
    QR: <page>#v=1&c=<challenge>&s=<state>[&id=<client id>]
                     ─── camera ───►  2. page reads the #fragment (never sent to the
                                         web server), asks for the Client ID if needed
                                      3. ─────────────────────────────────────────► /authorize
                                         (client_id, challenge, S256, state, redirect_uri = page)
                                      4. ◄── redirect to <page>?code=…&state=…
                                         page checks state, removes ?code from history
                                      5. "Send to my 3DS" → http://<3DS>/c?s=…&code=…
                                         (fallback: reply = S3DSP1;<state>;<client id>;<code>
                                         shown as ~10 small cycling QR codes)
                                         S3D2<i><n><tag><part of reply>
 6. ◄─── 3DS camera ───
    collects every part (any order), joins them,
    checks state, then POST /api/token ───────────────────────────────────────────► code + verifier
    ◄── refresh token → account.dat (encrypted, as above)
```

* **Typing the address instead of scanning.** While listening, the 3DS also answers `http://<3DS address>/` (port 80 when available) with a redirect to the same start link that its QR code holds. The phone can therefore start without any QR code. Anyone on the same network could fetch that link while the screen is open, which is the same as photographing the QR code; it holds no secret (the PKCE verifier stays on the 3DS).
* **Sending over Wi-Fi (default).** While the 3DS shows its QR code it listens on the home network (TCP 80, or 47850–47859 if 80 is taken), and the QR code includes its address (`h=`). After the Spotify login the page shows **Send to my 3DS**, which opens `http://<3DS address>/c?s=<state>&id=<client id>&code=<code>`. The 3DS checks the state, answers with a short confirmation page and redeems the code. This is plain HTTP inside the LAN. That is acceptable for this one value for the same reason it can be shown as a QR code: it works once, expires within minutes, and is useless without the PKCE verifier, which never leaves the 3DS. The listener only accepts this one request format, and it stops once the sign-in completes or the screen closes. The page needs a tap to send because browsers drop an automatic navigation from history, which would break going back to the QR codes.
* **Why several codes.** Spotify's authorization codes are a few hundred characters long. As one QR code that is about 69×69 modules, too dense for the 3DS's 0.3-megapixel fixed-focus camera. The page splits the reply into 29×29 codes (QR version 3) and loops through them; the 3DS keeps the parts it has already read. `<tag>` is the first 4 characters of the state, so parts from an old sign-in are rejected straight away; the full state is still checked after joining.
* **What the QR codes contain.** The phone's QR code holds only the **authorization code**. Spotify accepts it once and only for a short time, and only together with the PKCE verifier, which never leaves the 3DS. A photo of either QR code is useless. No refresh or access token ever appears on a screen.
* **What the page stores.** The page is static (HTML/CSS/JS on GitHub Pages or similar). It makes no network requests of its own, loads nothing from third parties, sends no `Referer` and uses a strict Content-Security-Policy.
  * It never sees the verifier or any token.
  * It keeps the in-progress sign-in in the tab's `sessionStorage`, cleared by **I'm signed in**.
  * It keeps the Client ID in `localStorage`, for convenience. The Client ID is public.
* **The `state` value** ties the phone's reply to the sign-in started on that 3DS. A code from another session is rejected.
* **Redirect URI.** The page's address must be listed as a Redirect URI in the Spotify app. Spotify only allows HTTPS for non-loopback redirect URIs, which is why a hosted page is needed.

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
