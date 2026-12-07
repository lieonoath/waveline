// Waveline - background work lanes and network status
//
// All HTTP happens on worker threads. The UI thread never blocks: it enqueues a
// job on a lane, and the job posts a completion closure back with
// net::postToMain(), which the UI thread drains once per frame.
#pragma once

#include <functional>
#include <string>

namespace net {

enum class Lane {
    Player = 0,   // playback state polling + transport commands (latency sensitive)
    Content,      // search, library, queue, devices, lyrics
    Art,          // artwork download + decode
    Count
};

using Job = std::function<void()>;

bool startWorkers();
void stopWorkers();

// Enqueue a job. A non-empty key coalesces: a pending (not yet started) job with
// the same key on the same lane is replaced by this one.
// front=true jumps the queue (LIFO), used so artwork for what's on screen
// right now loads before artwork that has already scrolled away.
void submit(Lane lane, Job job, const std::string& key = std::string(), bool front = false);

// Number of jobs queued or running on a lane (for loading indicators).
int pending(Lane lane);

// Drop every queued job whose key starts with prefix.
void cancelPrefix(Lane lane, const std::string& prefix);

// Called from worker threads: run fn on the UI thread during the next frame.
void postToMain(Job fn);
// Called from the UI thread once per frame.
void drainMain(int maxJobs = 64);

// Platform network bring-up (SOC on 3DS).
bool initSockets();
void exitSockets();

// Wi-Fi association state; always true on host builds.
bool wifiConnected();

} // namespace net
