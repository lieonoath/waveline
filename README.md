<p align="center">
  <img src="docs/images/hero.png" alt="Waveline: a Spotify Connect remote for Nintendo 3DS" width="100%">
</p>

<p align="center">
  <a href="../../actions/workflows/build.yml"><img src="../../actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <img src="https://img.shields.io/badge/platform-Nintendo%203DS-e4000f" alt="Platform: Nintendo 3DS">
  <img src="https://img.shields.io/badge/license-MIT-7c5cff" alt="MIT license">
  <a href="https://waveline3ds.github.io/"><img src="https://img.shields.io/badge/sign--in-waveline3ds.github.io-ff5c7a" alt="Sign-in page"></a>
</p>

<p align="center">
  <b><a href="../../releases">Download</a></b> &nbsp;·&nbsp;
  <a href="docs/INSTALL.md">Install guide</a> &nbsp;·&nbsp;
  <a href="docs/AUTHENTICATION.md">How sign-in works</a> &nbsp;·&nbsp;
  <a href="https://waveline3ds.github.io/">Sign-in page</a>
</p>

---

**Waveline** turns your 3DS into a remote for Spotify Connect. See what's playing in full-screen artwork, follow synced lyrics, search the catalogue, browse your library, manage the queue and move playback between your devices, all from the couch with a pocket-sized console.

> 🎧 Music plays on your phone, PC, speaker or TV. The 3DS is the remote. Controlling playback needs **Spotify Premium**.

## ✨ Highlights

| | |
|---|---|
| 🎵 **Now Playing** | Big artwork, colours that follow the album art, drag-to-seek, shuffle, repeat, like, volume |
| 🎤 **Sing-along lyrics** | Each word fills in as it's sung, like Apple Music; held notes sweep slowly across the word, in a bold modern font. Breaks show animated waiting dots. Prefer the classic look? Switch to line-by-line and the system font in Settings. Lyrics come from [LRCLIB](https://lrclib.net); tap a line to jump there, timing offset |
| 🔍 **Search** | Songs, artists, albums and playlists, with history and suggestions |
| 📚 **Library** | Playlists, Liked Songs, albums, artists, recently played, with filters and an offline cache |
| 📡 **Spotify Connect** | Pick a device, transfer playback, ZL/ZR volume |
| 🎮 **Made for 3DS** | Touch and buttons everywhere, remappable controls, six accent colours |
| 🔐 **Private by design** | No password on the 3DS, no client secret, login encrypted per console |

## 🚀 Get started

1. **Install**: in **FBI** choose **Remote Install → Scan QR Code** and scan the code below (the 3DS needs Wi-Fi). Or download `Waveline.cia` from [Releases](../../releases) and install it with FBI from the SD card.

   <p align="center"><img src="docs/images/fbi-qr.png" alt="QR code for FBI Remote Install of the latest Waveline.cia" width="220"></p>

2. **Create a free Spotify app** (one time) at the [developer dashboard](https://developer.spotify.com/dashboard). Add the Redirect URI `https://waveline3ds.github.io/`, tick **Web API**, and add your account under **User Management**.
3. **Sign in from any browser**: in Waveline choose **Sign in**, type the address it shows (like `192.168.1.23`) into the browser on any phone, tablet or computer on the same Wi-Fi, log in on Spotify, then tap **Send to my 3DS**. No PC, no QR codes, no camera.

<p align="center"><img src="docs/images/phone-signin.gif" alt="Signing in with a phone: type the address the 3DS shows, log in on Spotify, tap Send to my 3DS" width="400"></p>

The [install guide](docs/INSTALL.md) has every step plus troubleshooting.

## 🎮 Controls

| Button | What it does |
|---|---|
| **A** | Select / play |
| **B** | Back |
| **X** | Search |
| **Y** | Lyrics |
| **L / R** | Previous / next track |
| **ZL / ZR** | Volume down / up (New 3DS and New 2DS XL) |
| **START** | Quick menu (also has **Exit Waveline**) |
| **SELECT** | Settings |
| **D-pad / Circle Pad** | Move the selection |

**On the Now Playing screen:** D-pad ◀ ▶ seeks 10 seconds, ▲ ▼ changes the volume.

**Touch screen:** tap to open, drag to scroll, and **hold** a song, album or playlist for more actions (play, add to queue, go to album, go to artist, song info). On the lyrics screen, tap a line to jump to that part of the song.

Every button can be changed in **Settings → Button controls**.

## 🧩 Everything it does

* **Home**: greeting, account, connection indicator, mini player, recently played shelf, shortcuts.
* **Now Playing**: hero artwork with an artwork-tinted background, seek bar, transport, shuffle, repeat, like, volume, devices and queue.
* **Lyrics**: synced view on the top screen in a bold font, with the current line lighting up word by word (exact word timing when LRCLIB has it, otherwise estimated from the line timing). Settings → Lyrics switches between *Word by word* and *Line by line*, and between the *Bold* and *Classic* font; a bottom-screen list with manual scroll, tap-to-seek, a FOLLOW button, timing offset and a plain-text fallback. Results are cached.
* **Search**: tabs with paging, history, suggestions and a result cache. Each result can be played, queued, or opened as album, artist or info.
* **Library**: playlists, Liked Songs, albums, artists, recently played, filter, refresh, SD cache for instant start, plus album, playlist and artist pages.
* **Connect**: device list, transfer playback, volume HUD, automatic recovery when no device is active.
* **Settings**: account (re-authenticate, disconnect, revoke help), lyrics, accent colours, album-art colours, animations, clock, volume step, remappable buttons, cache management.
* **Under the hood**: three network worker threads, so the UI never waits; on-device JPEG decoding with memory and SD caches; graceful handling of no Wi-Fi, expired or revoked logins, rate limits, timeouts and missing lyrics.

## 📦 Releases

[GitHub Actions](.github/workflows/build.yml) builds Waveline from source in the devkitPro container on every push. To publish a release, change the version in [`VERSION`](VERSION) and push to `main`. The workflow creates the `v<version>` tag and a release with `Waveline.cia` and `Waveline.3dsx`. Versions with a `-` (e.g. `1.1.0-beta1`) are marked as pre-releases. A full release (no `-`) automatically deletes all pre-releases and their tags. Pushing a `v*` tag yourself works too. To publish the same version again (replacing its release), put `[rerelease]` in the commit message.

```bash
echo 1.0.1 > VERSION && git commit -am "Release 1.0.1" && git push
```

## Repository layout

```
source/, include/       3DS app (C++17, libctru + citro2d)
  core/                 util, paths, settings, crypto (mbedTLS AES-GCM / SHA-256)
  networking/           libcurl wrapper (TLS 1.2 via mbedTLS), worker threads
  spotify/              OAuth token handling, Web API client, data model
  lyrics/               LRCLIB client and LRC parser
  artwork/              JPEG → GPU texture pipeline and caches
  auth/                 Wi-Fi sign-in receiver (the phone sends the login here)
  ui/                   rendering toolkit, widgets, screens
romfs/certs/            CA roots used for TLS
resources/app.rsf       CIA build spec
assets/                 icon, banner, banner sound (generated by tools/make_assets.py)
web/                    static phone sign-in page (host on GitHub Pages)
tests/                  host unit tests for the portable core
docs/                   user and security documentation
```

## Building

### 3DS app

Requirements:

* devkitPro with devkitARM, libctru, citro2d and citro3d.
* The portlibs `3ds-curl`, `3ds-mbedtls`, `3ds-json-c`, `3ds-libjpeg-turbo` and `3ds-zlib`.
* For the CIA: `makerom` and `bannertool` on the `PATH` or in `$DEVKITPRO/tools/bin`.

```bash
sudo dkp-pacman -S 3ds-dev 3ds-curl 3ds-mbedtls 3ds-json-c 3ds-libjpeg-turbo 3ds-zlib
```

```bash
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
```

| Command | Result |
|---|---|
| `make` | `Waveline.3dsx` (with SMDH icon and RomFS) |
| `make cia` | `Waveline.cia`. Stops with an explanation if `makerom` or `bannertool` is missing; it never skips silently. |
| `make all` | both |
| `make release` | both, in `release/` |
| `make check-deps` | reports what is installed |
| `make clean` | removes build output |

`makerom` comes from [3DSGuy/Project_CTR](https://github.com/3DSGuy/Project_CTR). `bannertool` builds from source (for example the [diasurgical/bannertool](https://github.com/diasurgical/bannertool) fork).

**Sign-in page.** Host the `web/` folder (see [web/README.md](web/README.md)), then build with its address:

```bash
make release SETUP_PAGE_URL=https://waveline3ds.github.io/
```

The official page is `https://waveline3ds.github.io/` (repository `waveline3ds/waveline3ds.github.io`) and is the default. Pass another address for your own copy of `web/`. Phone sign-in is the only way to sign in, so `make release` refuses to build without a page.

Optionally add `SPOTIFY_CLIENT_ID=<32 hex chars>` to bake in a Client ID. Spotify limits one Client ID to 5 accounts, so this suits a private build for friends rather than a public release.

CIA details: Title ID `000400000F53D100`, product code `CTR-H-WVLN`. It requests 64 MB of application memory and enables the New 3DS 804 MHz mode and L2 cache when available.

### Tests

```bash
sh tests/run_host_tests.sh
```

This builds the portable core for the host and runs the unit tests. Add `--live` to also query LRCLIB and Spotify's error paths.

```bash
node tests/phone_e2e.js --live
```

This runs phone sign-in end to end without a 3DS:
1. The 3DS logic (host build) creates the start link and runs the real Wi-Fi receiver on loopback.
2. Headless Chromium opens the receiver's address (as if typed on the phone), runs the real page, and a mocked Spotify redirect returns a fake code.
3. **Send to my 3DS** delivers the code to the receiver, where the 3DS parser checks it. Retry, other-browser, old-version and unreachable-3DS cases are covered too.

With `--live`, Spotify's token endpoint is also asked to redeem the fake code, which it must refuse. Run `tests/run_host_tests.sh` first.

## Spotify API notes

Waveline targets the Web API as it stands after Spotify's February 2026 Development Mode changes. See [docs/AUTHENTICATION.md](docs/AUTHENTICATION.md#spotify-web-api-status-checked-december-2026) for the endpoints affected and how the app adapts.

## Credits

* Inspired by [avncharlie/spotify3ds](https://github.com/avncharlie/spotify3ds); no code from it is used.
* Lyrics: [LRCLIB](https://lrclib.net).
* See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

MIT licensed. Not affiliated with Spotify AB or Nintendo.
