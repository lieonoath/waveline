# Waveline: beginner installation guide

This guide takes you from nothing to controlling Spotify from your 3DS. It takes about 15 minutes the first time.

> **Important**
> * Waveline is a **remote control** (Spotify Connect). Music plays on your phone, PC, speaker or TV. The 3DS shows what's playing, lyrics and your library, and sends the commands.
> * Spotify only allows playback control for **Spotify Premium** accounts.
> * You never type your Spotify password on the 3DS. You log in once in a web browser on your phone, tablet or computer.

## What you need

* A Nintendo 3DS / 2DS / New 3DS / New 2DS XL with **custom firmware** (Luma3DS) and the Homebrew Launcher. If you don't have that yet, follow <https://3ds.hacks.guide>.
* For the CIA version: **FBI** installed on the 3DS.
* A phone (or tablet) with a web browser, on the same Wi-Fi as the 3DS. No app to install.
* A Spotify **Premium** account.
* Something to play music on: the Spotify app open on a phone, PC, smart speaker, console or TV.

Files in the release:

| File | What it is |
|---|---|
| `Waveline.3dsx` | Homebrew Launcher version |
| `Waveline.cia` | Installable version with a HOME Menu icon (via FBI) |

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

**Option C: straight from the internet (.cia, no PC)**
1. Connect the 3DS to Wi-Fi and start **FBI** → **Remote Install** → **Scan QR Code**.
2. Point the camera at the QR code in the [README](../README.md) or on the release page and confirm. FBI downloads and installs the newest `Waveline.cia`.

You can install both the .3dsx and the .cia; they share the same settings and login.

## Step 2: Create your free Spotify developer app (one time)

Spotify requires every remote-control app to have a "Client ID". You make your own; it's free and takes two minutes.

1. Open <https://developer.spotify.com/dashboard> and log in with your Spotify account. Accept the developer terms if asked.
2. Click **Create app**.
   * **App name:** `Waveline` (anything works)
   * **App description:** `3DS remote` (anything works)
   * **Redirect URI** (type exactly, then click **Add**): `https://waveline3ds.github.io/`
     (the sign-in page also shows it with a **Copy** button, see Step 3).
   * **Which API/SDKs are you planning to use?** Tick **Web API**.
   * Accept the terms and click **Save**.
3. Open the app's **Settings** and copy the **Client ID** (32 letters and numbers).
   You do **not** need the Client Secret. Waveline never uses it.
4. New apps are in *Development Mode*. Spotify only lets accounts listed under **User Management** use them. Open **User Management** and add the name and email of every Spotify account that will use this 3DS (your own included, if Spotify asks). Development Mode allows up to 5 users, and the app owner's account needs Premium.

> **Doing this on a phone?** The dashboard works in a phone browser. In Step 3 the sign-in page links to it and shows the exact Redirect URI to paste.
>
> **Using a build with a built-in Client ID** (e.g. one shared among friends)? Skip this step: the person who made the build adds you under User Management instead.

## Step 3: Sign in

No PC needed.

1. Start Waveline and choose **Sign in (A)**. The 3DS shows an address such as `192.168.1.23`.
2. On your phone, connected to the **same Wi-Fi**, type that address into the browser (Safari, Chrome, …).
3. The first time, paste your **Client ID** (from Step 2) and tap **Continue to Spotify**. The page remembers it for next time.
   The page also shows its own address with a **Copy** button: that's the Redirect URI to add in Step 2 if you haven't yet.
4. Log in on Spotify's website and tap **Agree**.
5. Tap **Send to my 3DS** on your phone.
6. The 3DS signs in and opens the Home screen. Done.

The phone's code works **once**, expires within minutes, and is useless without a secret that never leaves your 3DS. Your password and Spotify tokens are never shown on either screen.

## Step 4: Play!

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
| **403 / "user not registered"** during sign-in | Add your account under **User Management** in the dashboard. Development Mode apps only work for listed users. |
| Sign-in: the address doesn't open, or **Send to my 3DS** says it couldn't reach the 3DS | Put the phone (or tablet/computer) on the same Wi-Fi as the 3DS (not mobile data, not a guest network: those keep devices apart). Keep the 3DS on the sign-in screen. Try typing `http://` before the address. Some routers isolate devices ("AP/client isolation"); turn that off in the router settings, or use a network without it. |
| Sign-in: 3DS says **"Wi-Fi sign-in couldn't start"** | Make sure the 3DS is connected to Wi-Fi; Waveline keeps trying on its own. The message includes the reason; mention it when reporting a problem. |
| Sign-in: **"Spotify rejected the sign-in page address"** / *INVALID_CLIENT* on the phone | Add the sign-in page's address (shown on the page, with Copy) as a Redirect URI in your Spotify app, exactly, including the final `/`. |
| Sign-in: **"That login belongs to a different sign-in"** | The phone used an older sign-in. On the 3DS go **Back**, choose **Sign in** again, open its address again and log in. |
| 3DS: **"No active device"** | Open Spotify on a phone/PC and play something briefly, or choose a device in **Devices**. |
| **"Spotify Premium required"** | Spotify only allows playback control for Premium accounts. Browsing still works. |
| **"Access revoked"** / asked to sign in again | The login was removed or expired. Use **Settings → Spotify account → Re-authenticate** and sign in again. |
| **"Too many requests"** | Spotify is rate-limiting this Client ID. Waveline waits automatically. |
| A playlist says it can't be opened | Since 2026 Spotify only lets Development Mode apps read the contents of playlists you **own or collaborate on**. You can still play it. |
| No lyrics | LRCLIB doesn't have that song yet. Instrumental tracks are labelled as such. |
| The 3DS can't connect at all | Waveline needs Wi-Fi that the 3DS can join (WPA2 or older; the 3DS doesn't support WPA3 or 5 GHz). |

## Removing Waveline / revoking access

* **On the 3DS:** Settings → Spotify account → **Disconnect Spotify** deletes the saved login.
* **Revoke it everywhere:** open <https://www.spotify.com/account/apps/>, find your app and click **Remove access**. The 3DS login stops working immediately.
* You can also delete the app in the [Spotify dashboard](https://developer.spotify.com/dashboard).
* To uninstall: delete `SD:/3ds/Waveline/` (and, for the CIA, remove it in FBI or System Settings → Data Management).
