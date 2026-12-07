# Waveline 1.0.0

A Spotify Connect remote for the Nintendo 3DS. It shows Now Playing with big artwork, synced lyrics, search, your library, the queue and devices. Music plays on your phone, PC or speaker; the 3DS is the remote. **Spotify Premium is required** for playback control.

## Contents

| File | Purpose |
|---|---|
| `Waveline.3dsx` | Homebrew Launcher build. Copy to `SD:/3ds/Waveline/` |
| `Waveline.cia` | HOME Menu build. Install with FBI (Title ID `000400000F53D100`) |
| `Waveline-Setup.exe` | Windows tool: connects your Spotify account (browser login), then sends it to the 3DS by QR code or SD card |
| `SD_CARD/` | The same files laid out as on the SD card: drag its contents onto the card's root |
| `SD_CARD/3ds/Waveline/config.example.json` | Shows the format of the file the setup tool writes. It contains no credentials. |
| `INSTALL.md` | **Start here**: step-by-step guide and troubleshooting |
| `AUTHENTICATION.md` | How login and encryption work; how to revoke access |
| `LICENSE`, `THIRD_PARTY_NOTICES.md` | Licences |
| `SHA256SUMS.txt` | Checksums of the three binaries |

## Quick start

1. Install `Waveline.3dsx` or `Waveline.cia` on a 3DS running custom firmware.
2. Create a Spotify developer app at <https://developer.spotify.com/dashboard>:
   * Redirect URIs: the phone sign-in page's address (the page shows it, with a Copy button) and/or `http://127.0.0.1:8888/callback` for the PC tool.
   * Tick **Web API**.
   * Add your account under **User Management**.
3. Sign in, using either of these:
   * **Phone:** on the 3DS choose **Sign in with phone**, type the address it shows into your phone's browser (same Wi-Fi), log in, then tap **Send to my 3DS**. This option only appears in builds that include it.
   * **PC:** run `Waveline-Setup.exe`, paste the Client ID, click **CONNECT SPOTIFY** and log in in your browser. On the 3DS, scan the QR code, or use **Save to SD card…**.

Revoke access at any time: <https://www.spotify.com/account/apps/>.

## Testing status

Built and checked automatically:

* Both 3DS files were built and checked for valid structure (3DSX header with SMDH and RomFS; CIA parsed with ctrtool).
* Unit tests ran on a PC: networking, JSON parsing, LRC parsing and encryption.
* The setup tool's self-tests and its QR handoff ran under Wine.
* Phone sign-in ran end to end in headless Chromium with a simulated Spotify redirect, sending the login to the real Wi-Fi receiver code of the 3DS app.

**Not tested:** this release has not been run on real 3DS hardware or in an emulator, and no logged-in Spotify session was tested end to end. Please report problems.

Not affiliated with Spotify AB or Nintendo.
