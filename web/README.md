# Waveline phone sign-in page

This folder is the static page that lets people sign in to Waveline with a
phone. It is plain HTML/CSS/JS with no server, no build step, no analytics and
no third-party requests. Spotify redirects here after login, and the page turns
the one-time authorization code into a QR code for the 3DS camera. The PKCE
verifier never leaves the 3DS, so the code is useless to anyone else.

## Publishing on GitHub Pages

1. Create a **public** repository, e.g. `waveline-signin`. Your app's source can
   stay in a private repository: only these files need to be public.
2. Upload the contents of this folder (`index.html`, `app.js`, `style.css`,
   `qrcodegen.js`, `icon.png`, `.nojekyll`) to the root of the repository.
3. Settings → Pages → *Deploy from a branch* → `main` / `(root)` → Save.
4. Your page is at `https://<user>.github.io/waveline-signin/`. Open it once to check.
5. Build the 3DS app with that address (the trailing `/` matters):

       make release SETUP_PAGE_URL=https://<user>.github.io/waveline-signin/

Every Spotify app used with phone sign-in must list exactly that address under
**Redirect URIs**. The page shows it with a Copy button.

Don't rename the repository or your GitHub account after release: the address is
built into the 3DS app.

## Optional: built-in Client ID

    make release SETUP_PAGE_URL=... SPOTIFY_CLIENT_ID=<your 32-char client id>

Users then skip the "create a Spotify app" step. Spotify's Development Mode lets
**at most 5 accounts** use one Client ID, and each must be added under User
Management. Use this for yourself and friends, not for a public release.

## Files

* `qrcodegen.js`: QR Code generator library by Project Nayuki (MIT), compiled
  from the TypeScript source.
