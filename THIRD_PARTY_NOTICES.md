# Third-party notices

Waveline is MIT-licensed (see `LICENSE`). It is built with, or includes, the following components.

| Component | Used in | License | Notes |
|---|---|---|---|
| [quirc](https://github.com/dlbeer/quirc) by Daniel Beer | 3DS app (QR decoding), `source/third_party/quirc` | ISC | Included as source; license header kept in each file |
| [QR Code generator library](https://www.nayuki.io/page/qr-code-generator-library) by Project Nayuki | Setup tool (`windows-setup/third_party`, C++), 3DS app (`source/third_party/qrcodegen`, C), phone sign-in page (`web/qrcodegen.js`, compiled from TypeScript) | MIT | Included as source |
| RSF template from [Steveice10/buildtools](https://github.com/Steveice10/buildtools) | `resources/app.rsf` | MIT | Adapted (added `ps:ps` service, Title ID, product code) |
| [libctru](https://github.com/devkitPro/libctru), [citro2d](https://github.com/devkitPro/citro2d), [citro3d](https://github.com/devkitPro/citro3d) | 3DS app (statically linked) | zlib | devkitPro |
| [curl / libcurl](https://curl.se/) | 3DS app (statically linked) | curl (MIT-style) | via devkitPro portlibs |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 2.28 | 3DS app (statically linked) | Apache-2.0 | TLS 1.2 and AES-GCM |
| [json-c](https://github.com/json-c/json-c) | 3DS app (statically linked) | MIT | |
| [libjpeg-turbo](https://libjpeg-turbo.org/) | 3DS app (statically linked) | IJG / BSD-3-Clause / zlib | This software is based in part on the work of the Independent JPEG Group. |
| [zlib](https://zlib.net/) | 3DS app (statically linked) | zlib | |
| Mozilla CA certificate store (subset) | `romfs/certs/cacert.pem` | MPL-2.0 | 40 root certificates; the source form is the Mozilla NSS `certdata.txt` |
| MinGW-w64 runtime and libstdc++ | Setup tool (statically linked) | MinGW-w64 runtime licenses (ZPL / public domain), GCC Runtime Library Exception | |

## Services

* **Spotify Web API**: Waveline is a remote control that uses the official Web API under Spotify's
  Developer Terms. Every user creates their own Spotify developer app (Client ID). Waveline does not
  stream, download or decrypt audio.
* **[LRCLIB](https://lrclib.net)**: free, community-maintained lyrics database. Waveline sends only the
  track title, artist, album and duration. No Spotify credentials or account data are sent.

## Inspiration

The idea of a Spotify Connect remote for the 3DS was inspired by
[avncharlie/spotify3ds](https://github.com/avncharlie/spotify3ds). That repository has no license, so no
code, art or text was copied from it. Waveline is a separate implementation with its own design,
authentication scheme and visual identity.
