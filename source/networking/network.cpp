// Waveline - background work lanes and network status
#include "networking/network.h"
#include "networking/http.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>

#ifdef __3DS__
#include <3ds.h>
#include <malloc.h>
#else
#include <thread>
#endif

namespace net {

namespace {

struct QueuedJob {
    Job fn;
    std::string key;
};

struct LaneState {
    std::mutex mtx;
    std::condition_variable cv;
    std::deque<QueuedJob> queue;
    std::atomic<int> running{0};
#ifdef __3DS__
    Thread thread = nullptr;
#else
    std::thread thread;
#endif
};

LaneState g_lanes[(int)Lane::Count];
std::atomic<bool> g_quit{false};
bool g_started = false;

std::mutex g_mainMtx;
std::deque<Job> g_mainQueue;

void laneLoop(LaneState* ls)
{
    for (;;) {
        QueuedJob job;
        {
            std::unique_lock<std::mutex> lk(ls->mtx);
            ls->cv.wait(lk, [&] { return g_quit.load() || !ls->queue.empty(); });
            if (g_quit.load()) break;
            job = std::move(ls->queue.front());
            ls->queue.pop_front();
            ls->running++;
        }
        if (job.fn) job.fn();
        ls->running--;
    }
    releaseThreadClient();
}

#ifdef __3DS__
void threadEntry(void* arg) { laneLoop((LaneState*)arg); }
#endif

} // namespace

bool startWorkers()
{
    if (g_started) return true;
    g_quit = false;
#ifdef __3DS__
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    for (int i = 0; i < (int)Lane::Count; i++) {
        // Lower priority than the UI thread (higher number) so rendering stays
        // smooth; the player lane gets the best of the worker priorities.
        s32 p = prio + 1 + (i == (int)Lane::Player ? 0 : 1);
        if (p > 0x3F) p = 0x3F;
        g_lanes[i].thread = threadCreate(threadEntry, &g_lanes[i], 256 * 1024, p, -2, false);
        if (!g_lanes[i].thread) return false;
    }
#else
    for (int i = 0; i < (int)Lane::Count; i++)
        g_lanes[i].thread = std::thread(laneLoop, &g_lanes[i]);
#endif
    g_started = true;
    return true;
}

void stopWorkers()
{
    if (!g_started) return;
    g_quit = true;
    for (auto& ls : g_lanes) {
        { std::lock_guard<std::mutex> lk(ls.mtx); ls.queue.clear(); }
        ls.cv.notify_all();
    }
    for (auto& ls : g_lanes) {
#ifdef __3DS__
        if (ls.thread) {
            threadJoin(ls.thread, 20ULL * 1000 * 1000 * 1000);
            threadFree(ls.thread);
            ls.thread = nullptr;
        }
#else
        if (ls.thread.joinable()) ls.thread.join();
#endif
    }
    g_started = false;
}

void submit(Lane lane, Job job, const std::string& key, bool front)
{
    LaneState& ls = g_lanes[(int)lane];
    {
        std::lock_guard<std::mutex> lk(ls.mtx);
        if (!key.empty()) {
            for (auto& q : ls.queue) {
                if (q.key == key) { q.fn = std::move(job); return; }
            }
        }
        if (front) ls.queue.push_front(QueuedJob{std::move(job), key});
        else ls.queue.push_back(QueuedJob{std::move(job), key});
    }
    ls.cv.notify_one();
}

int pending(Lane lane)
{
    LaneState& ls = g_lanes[(int)lane];
    std::lock_guard<std::mutex> lk(ls.mtx);
    return (int)ls.queue.size() + ls.running.load();
}

void cancelPrefix(Lane lane, const std::string& prefix)
{
    LaneState& ls = g_lanes[(int)lane];
    std::lock_guard<std::mutex> lk(ls.mtx);
    for (auto it = ls.queue.begin(); it != ls.queue.end();) {
        if (!prefix.empty() && it->key.compare(0, prefix.size(), prefix) == 0) it = ls.queue.erase(it);
        else ++it;
    }
}

void postToMain(Job fn)
{
    std::lock_guard<std::mutex> lk(g_mainMtx);
    g_mainQueue.push_back(std::move(fn));
}

void drainMain(int maxJobs)
{
    for (int i = 0; i < maxJobs; i++) {
        Job fn;
        {
            std::lock_guard<std::mutex> lk(g_mainMtx);
            if (g_mainQueue.empty()) return;
            fn = std::move(g_mainQueue.front());
            g_mainQueue.pop_front();
        }
        if (fn) fn();
    }
}

#ifdef __3DS__
static u32* g_socBuf = nullptr;
static bool g_socUp = false;
static bool g_acUp = false;
#endif

bool initSockets()
{
#ifdef __3DS__
    const u32 size = 0x100000;
    g_socBuf = (u32*)memalign(0x1000, size);
    if (!g_socBuf) return false;
    if (R_FAILED(socInit(g_socBuf, size))) {
        free(g_socBuf);
        g_socBuf = nullptr;
        return false;
    }
    g_socUp = true;
    g_acUp = R_SUCCEEDED(acInit());
#endif
    return true;
}

void exitSockets()
{
#ifdef __3DS__
    if (g_acUp) { acExit(); g_acUp = false; }
    if (g_socUp) { socExit(); g_socUp = false; }
    if (g_socBuf) { free(g_socBuf); g_socBuf = nullptr; }
#endif
}

bool wifiConnected()
{
#ifdef __3DS__
    if (!g_acUp) return true;  // unknown -> let the request decide
    u32 status = 0;
    if (R_FAILED(ACU_GetWifiStatus(&status))) return true;
    return status != 0;
#else
    return true;
#endif
}

} // namespace net
