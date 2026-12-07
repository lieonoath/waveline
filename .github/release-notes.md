<p align="center"><img src="https://raw.githubusercontent.com/lieonoath/waveline/main/docs/images/hero.png" alt="Waveline" width="640"></p>

## 🎧 Waveline @VERSION@

A Spotify Connect remote for your Nintendo 3DS: now playing, synced lyrics, search, your library, the queue and devices.

### 📥 Downloads
| File | What it's for |
|---|---|
| **`Waveline.cia`** | The 3DS app. Install it with FBI (recommended). |
| `Waveline.3dsx` | The same app for the Homebrew Launcher, if you don't want to install a CIA. |
| `Waveline-Setup.exe` | Optional Windows helper for signing in from a PC instead of a phone. |
| `Waveline-@VERSION@.zip` | Everything above plus an SD card layout, the install guide and the security notes. |
| `SHA256SUMS.txt` | Checksums for the files above. |

### 🛠️ Install
1. Download **`Waveline.cia`** below.
2. Copy it to `SD:/cias/` on your 3DS SD card.
3. Open **FBI** → *SD* → *cias* → `Waveline.cia` → **Install and delete CIA**. (Updating? Install over the old version; your login is kept.)
4. Open **Waveline** from the HOME Menu and choose **Sign in with phone**.

> Needs a 3DS with custom firmware, Spotify **Premium**, and a free Spotify developer app (the sign-in page walks you through it).

### 🔐 Sign-in
Sign in with your phone, no QR codes: in Waveline choose **Sign in with phone**, type the address it shows into your phone's browser (same Wi-Fi), log in on Spotify's own site, then tap **Send to my 3DS**. No password is ever typed on the 3DS.

### ✅ Checksums
| File | Size | SHA-256 |
|---|---|---|
@FILES@

<sub>Built automatically by GitHub Actions from this tag. Windows may warn about the setup tool because it isn't code-signed. Not affiliated with Spotify or Nintendo.</sub>
