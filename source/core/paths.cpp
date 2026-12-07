// Waveline - filesystem locations
#include "core/paths.h"
#include "core/util.h"

#include <cstdio>
#include <cstdlib>

namespace paths {

const std::string& dataDir()
{
    static std::string dir = [] {
#ifdef __3DS__
        return std::string("sdmc:/3ds/Waveline");
#else
        const char* env = getenv("S3DS_DATA");
        return std::string(env && *env ? env : "./s3ds-data");
#endif
    }();
    return dir;
}

std::string importConfig()  { return dataDir() + "/config.json"; }
std::string account()       { return dataDir() + "/account.dat"; }
std::string settings()      { return dataDir() + "/settings.json"; }
std::string searchHistory() { return dataDir() + "/history.json"; }
std::string artDir()        { return dataDir() + "/cache/art"; }
std::string libraryDir()    { return dataDir() + "/cache/library"; }
std::string lyricsDir()     { return dataDir() + "/cache/lyrics"; }

const char* caBundle()
{
#ifdef __3DS__
    // A cacert.pem placed next to the app's data overrides the bundled roots,
    // so the trust store can be refreshed without a new build.
    static std::string chosen = util::fileExists(dataDir() + "/cacert.pem") ? dataDir() + "/cacert.pem"
                                                                             : "romfs:/certs/cacert.pem";
    return chosen.c_str();
#else
    const char* env = getenv("S3DS_CA");
    return env && *env ? env : nullptr;
#endif
}

void ensureDirs()
{
    util::mkdirs(dataDir());
#ifdef __3DS__
    // The app was called Spotify3DS before 1.0. Move the saved login, settings and
    // search history across (caches are simply rebuilt). The old folder is left
    // in place because it may contain the running .3dsx.
    const std::string oldDir = "sdmc:/3ds/Spotify3DS";
    for (const char* name : {"account.dat", "settings.json", "history.json", "config.json"}) {
        std::string from = oldDir + "/" + name, to = dataDir() + "/" + name;
        if (util::fileExists(from) && !util::fileExists(to)) rename(from.c_str(), to.c_str());
    }
#endif
    util::mkdirs(artDir());
    util::mkdirs(libraryDir());
    util::mkdirs(lyricsDir());
}

} // namespace paths
