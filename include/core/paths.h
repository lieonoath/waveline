// Waveline - filesystem locations
#pragma once
#include <string>

namespace paths {

const std::string& dataDir();       // sdmc:/3ds/Waveline
std::string importConfig();         // config.json written by the Windows setup utility
std::string account();              // console-bound encrypted credentials
std::string settings();             // settings.json
std::string searchHistory();        // history.json
std::string artDir();               // artwork cache
std::string libraryDir();           // cached library pages
std::string lyricsDir();            // cached lyrics
const char* caBundle();             // TLS root certificates (nullptr = curl default)
void        ensureDirs();

} // namespace paths
