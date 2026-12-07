// Waveline - sign in with a phone (no PC needed)
//
// Authorization Code + PKCE where the browser part runs on the user's phone:
//   1. The 3DS creates a PKCE verifier (kept on the console) and shows a QR code
//      with the setup page URL, the S256 challenge and a random state.
//   2. The phone opens the static setup page, which sends the user to Spotify's
//      login with that challenge. Spotify redirects back to the page.
//   3. The page shows "S3DSP1;<state>;<client_id>;<code>". Spotify's codes are a
//      few hundred characters, too dense for the 3DS camera as one QR code, so
//      the page splits that text into small (29x29) codes "S3D2<i><n><tag><chunk>"
//      (i, n: one base-36 digit each, 1-based; tag: first 4 characters of the
//      state) and cycles through them.
//   4. The 3DS scans it and exchanges code + verifier for tokens directly with
//      Spotify. The code is single-use, short-lived and useless without the
//      verifier, so no long-lived token ever appears on a screen.
#pragma once

#include <string>

namespace spotify {
namespace phone {

const char* configuredPageUrl();       // from the build ("" = phone sign-in disabled)
const char* defaultClientId();         // optional built-in Client ID ("" = none)
inline bool enabled() { return configuredPageUrl()[0] != '\0'; }

struct Session {
    std::string pageUrl;    // also the redirect_uri
    std::string verifier;   // never leaves the console
    std::string challenge;
    std::string state;
    std::string clientId;   // known in advance (built-in / previous login) or empty
    std::string lanHost;    // h= value when the 3DS listens on the LAN (see auth/lanreceiver.h)
    bool active() const { return !verifier.empty(); }
    void wipe();
};

bool begin(const std::string& pageUrl, const std::string& knownClientId, Session& out);
// Text for the QR code the phone scans.
std::string startUrl(const Session& s);
// True when the text looks like a phone reply (so the scanner can route it).
bool isReply(const std::string& qr);
// Validates the phone's QR code against the session.
bool parseReply(const std::string& qr, const Session& s, std::string& clientId, std::string& code,
                std::string& err);
// Collects the parts of a split reply (scanned in any order, repeats ignored).
class ReplyAssembler {
public:
    enum class Result { Ignored, Progress, Complete, Error };
    static constexpr int kMaxParts = 32;
    static bool isPart(const std::string& qr);
    // Feeds one scanned part. On Complete, `full` holds the joined S3DSP1 reply.
    Result add(const std::string& qr, const Session& s, std::string& full, std::string& err);
    int have() const { return have_; }
    int total() const { return count_; }
    void reset();
    ~ReplyAssembler() { reset(); }

private:
    std::string tag_;
    std::string parts_[kMaxParts];
    int count_ = 0;
    int have_ = 0;
};

// Exchanges the code for tokens and stores the account (blocking; worker thread).
bool complete(Session& s, const std::string& clientId, std::string& code, std::string& err);

} // namespace phone
} // namespace spotify
