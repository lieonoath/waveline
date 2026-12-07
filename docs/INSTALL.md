# Waveline: beginner installation guide

This guide takes you from nothing to controlling Spotify from your 3DS. It takes about 15 minutes the first time.

> **Important**
> * Waveline is a **remote control** (Spotify Connect). Music plays on your phone, PC, speaker or TV. The 3DS shows what's playing, lyrics and your library, and sends the commands.
> * Spotify only allows playback control for **Spotify Premium** accounts.
> * You never type your Spotify password on the 3DS. You log in once in your phone's or PC's browser.

## What you need

* A Nintendo 3DS / 2DS / New 3DS / New 2DS XL with **custom firmware** (Luma3DS) and the Homebrew Launcher. If you don't have that yet, follow <https://3ds.hacks.guide>.
* For the CIA version: **FBI** installed on the 3DS.
* For signing in, **either**:
  * a phone with a camera and a web browser (no app to install), **or**
  * a Windows 10 or 11 PC (for the setup tool), on the same Wi-Fi as the 3DS for its QR code method.
* A Spotify **Premium** account.
* Something to play music on: the Spotify app open on a phone, PC, smart speaker, console or TV.

Files in the release:

| File | What it is |
|---|---|
| `Waveline.3dsx` | Homebrew Launcher version |
| `Waveline.cia` | Installable version with a HOME Menu icon (via FBI) |
| `Waveline-Setup.exe` | Windows tool that connects your Spotify account |
| `SD_CARD/` | A copy of the files, laid out the way they go on the SD card |

---

## Step 1: Put Waveline on the 3DS

Turn off the 3DS, take out the SD card and put it in your PC.

**Option A: Homebrew Launcher (.3dsx)**
1. Copy `Waveline.3dsx` to `SD:/3ds/Waveline/Waveline.3dsx` (create the folders if they don't exist).
2. Later you start it from the Homebrew Launcher.

**Option B: HOME Menu icon (.cia)**
1. Copy `Waveline.cia` to `SD:/cias/`.
2. Put the SD card back, start **FBI** → *SD* → *cias* → `Waveline.cia` → *Install and delete CIA* (or *Install CIA*).
3. A Waveline icon appears on the HOME Menu.

You can install both; they share the same settings and login.

## Step 2: Create your free Spotify developer app (one time)

Spotify requires every remote-control app to have a "Client ID". You make your own; it's free and takes two minutes.

1. Open <https://developer.spotify.com/dashboard> and log in with your Spotify account. Accept the developer terms if asked.
2. Click **Create app**.
   * **App name:** `Waveline` (anything works)
   * **App description:** `3DS remote` (anything works)
   * **Redirect URIs** (type exactly, click **Add** after each):
     * for signing in with a **phone**: the sign-in page's address. It appears on the page itself with a **Copy** button (see Step 3).
     * for the **PC setup tool**: `http://127.0.0.1:8888/callback`

     You can add both.
   * **Which API/SDKs are you planning to use?** Tick **Web API**.
   * Accept the terms and click **Save**.
3. Open the app's **Settings** and copy the **Client ID** (32 letters and numbers).
   You do **not** need the Client Secret. Waveline never uses it.
4. New apps are in *Development Mode*. Spotify only lets accounts listed under **User Management** use them. Open **User Management** and add the name and email of every Spotify account that will use this 3DS (your own included, if Spotify asks). Development Mode allows up to 5 users, and the app owner's account needs Premium.

> **Doing this on a phone?** The dashboard works in a phone browser. In Step 3 the sign-in page links to it and shows the exact Redirect URI to paste.
>
> **Using a build with a built-in Client ID** (e.g. one shared among friends)? Skip this step: the person who made the build adds you under User Management instead.

## Step 3 (easiest): Sign in with your phone

No PC needed. If your Waveline has no **Sign in with phone** button, this build doesn't include it; use the PC method below.

1. Start Waveline and choose **Sign in with phone (A)**. The 3DS shows a QR code on the top screen and an address such as `192.168.1.23` on the bottom screen.
2. On your phone (on the same Wi-Fi), **type that address into the browser**, or scan the QR code with the phone's camera. Both open the same page.
3. The first time, paste your **Client ID** (from Step 2) and tap **Continue to Spotify**. The page remembers it for next time.
   The page also shows its own address with a **Copy** button: that's the Redirect URI to add in Step 2 if you haven't yet.
4. Log in on Spotify's website and tap **Agree**.
5. Tap **Send to my 3DS** on your phone. This needs the phone and the 3DS on the same Wi-Fi.
   If the phone can't reach the 3DS (other network, guest Wi-Fi, mobile data), use the cycling QR codes below the button instead. On the 3DS press **A: Scan phone's code** and hold the phone 20–30 cm (8–12 in) from the 3DS outer camera, with the phone held still. If the 3DS says **unreadable**, turn the phone's brightness down to about half.
6. The 3DS signs in and opens the Home screen. Done: skip to [Step 5](#step-5-play).

The phone's code works **once**, expires within minutes, and is useless without a secret that never leaves your 3DS. Your password and Spotify tokens are never shown on either screen.

---

The PC method follows. Use it if you prefer a PC, if the 3DS camera has trouble reading your phone's screen, or if you want the SD card option.

## Step 3 (PC): Connect your account with Waveline Setup

1. Run `Waveline-Setup.exe` on your PC. Windows SmartScreen may warn that the app is unrecognised (it is not code-signed). Click *More info → Run anyway* if you trust this download. Check it against `SHA256SUMS.txt` if you want to be sure.
2. Paste your **Client ID** into the box and click **CONNECT SPOTIFY**.
3. Your browser opens Spotify's login page. Log in there (on Spotify's own website) and click **Agree**.
4. The browser shows "Spotify connected!" and the setup window shows **Connected as <your name>** and a QR code.

If you see an error here, see [Troubleshooting](#troubleshooting).

## Step 4 (PC): Send the login to the 3DS

### Method A: QR code (same Wi-Fi)
1. Start Waveline on the 3DS. The first screen is **Sign in**.
2. Press **A: Scan QR code** and point the outer camera at the QR code on your PC screen.
3. When Windows Firewall asks about *Waveline Setup*, allow it on **Private networks**.
4. The 3DS downloads the login (encrypted), checks it with Spotify and opens the Home screen. The setup window shows a green tick.

The QR code works **once** and expires after **10 minutes**. Click **New QR code** to make another one. If your PC has several network adapters (VPN, virtual machines), click **Change network** until the address shown matches your home Wi-Fi.

### Method B: SD card (no network needed)
1. In the setup window click **Save to SD card…** and choose your 3DS SD card. The tool writes `SD:/3ds/Waveline/config.json`.
   (Or click **Save config file…** and copy the file to that folder yourself.)
2. Put the SD card in the 3DS and start Waveline. It imports the file automatically (or press **Y: Import from SD card** on the Sign in screen).
3. The 3DS stores the login **encrypted for that console** (`account.dat`) and **deletes `config.json`**.

> Treat `config.json` like a password until the 3DS has imported it: anyone who has it can control your Spotify playback.

## Step 5: Play!

1. Open Spotify on your phone/PC/speaker and play anything for a second. This makes the device "active".
2. On the 3DS you'll see it under **Now Playing**. You can also pick a device from **Devices** (quick menu or player screen).

---

## Using Waveline

### Default buttons
| Button | Action |
|---|---|
| A | Select / play |
| B | Back |
| X | Search |
| Y | Lyrics |
| L / R | Previous / next track |
| ZL / ZR | Volume down / up (New 3DS / New 2DS) |
| START | Quick menu |
| SELECT | Settings |
| D-pad / Circle Pad | Move the selection |
| On the player screen | D-pad ←/→ seek 10 s, ↑/↓ volume |

Every button can be changed in **Settings → Button controls** (press the row, then press the new button).

The touch screen works everywhere: tap to open, drag to scroll, **hold** an item to see more actions (play, add to queue, view album, view artist, info).

### Screens
* **Home**: greeting, connection status, recently played, shortcuts.
* **Search**: songs, artists, albums and playlists, with history and suggestions.
* **Now Playing**: large artwork, seek bar, shuffle/repeat, like, volume, devices, queue.
* **Lyrics**: synced lyrics from LRCLIB that follow the song. Scroll by hand, tap a line to jump to it, press **FOLLOW** to re-sync. Plain lyrics are shown when no synced version exists.
* **Library**: your playlists, Liked Songs, albums, artists and recently played, with a filter.
* **Queue** and **Devices**: what's up next, and where the music plays.
* **Settings**: account, lyrics, colours, buttons, storage.

---

## Troubleshooting

| Problem | What to do |
|---|---|
| Browser says **INVALID_CLIENT: Invalid redirect URI** | In the Spotify dashboard the Redirect URI must be exactly `http://127.0.0.1:8888/callback`. Click Save after adding it. |
| Setup says **port 8888 on this PC is busy** | Another program uses that port. Close it (or restart the PC) and try again. |
| **403 / "user not registered"** during setup | Add your account under **User Management** in the dashboard. Development Mode apps only work for listed users. |
| 3DS: **"Couldn't reach your PC"** | Same Wi-Fi? Allow the setup tool in Windows Firewall (Private). Try **Change network**. Some routers isolate devices ("AP/client isolation"); use the SD card method. |
| Phone sign-in: the 3DS won't read the phone's code | First try **Send to my 3DS** (same Wi-Fi), which needs no camera. If you must scan: if the 3DS says *unreadable*, turn the phone's brightness down to about half, hold it steady 20–30 cm away, and avoid reflections. Or use the PC method. |
| Phone sign-in: **"Spotify rejected the sign-in page address"** / *INVALID_CLIENT* on the phone | Add the sign-in page's address (shown on the page, with Copy) as a Redirect URI in your Spotify app, exactly, including the final `/`. |
| Phone sign-in: **"That code belongs to a different sign-in"** | You scanned an old code. On the 3DS choose **New QR code** and start again. |
| 3DS: **"QR code has expired or was already used"** | Click **New QR code** in the setup tool. |
| 3DS: **"No active device"** | Open Spotify on a phone/PC and play something briefly, or choose a device in **Devices**. |
| **"Spotify Premium required"** | Spotify only allows playback control for Premium accounts. Browsing still works. |
| **"Access revoked"** / asked to sign in again | The login was removed or expired. Run the setup tool again and use **Settings → Spotify account → Re-authenticate**. |
| **"Too many requests"** | Spotify is rate-limiting this Client ID. Waveline waits automatically. |
| A playlist says it can't be opened | Since 2026 Spotify only lets Development Mode apps read the contents of playlists you **own or collaborate on**. You can still play it. |
| No lyrics | LRCLIB doesn't have that song yet. Instrumental tracks are labelled as such. |
| The 3DS can't connect at all | Waveline needs Wi-Fi that the 3DS can join (WPA2 or older; the 3DS doesn't support WPA3 or 5 GHz). |

## Removing Waveline / revoking access

* **On the 3DS:** Settings → Spotify account → **Disconnect Spotify** deletes the saved login.
* **Revoke it everywhere:** open <https://www.spotify.com/account/apps/>, find your app and click **Remove access**. The 3DS login stops working immediately.
* You can also delete the app in the [Spotify dashboard](https://developer.spotify.com/dashboard).
* To uninstall: delete `SD:/3ds/Waveline/` (and, for the CIA, remove it in FBI or System Settings → Data Management).
