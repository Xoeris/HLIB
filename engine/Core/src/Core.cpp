#include "HLIB/Engine/Core/Core.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <new>

namespace HLIB::Engine::Core {

// ── Log ──
namespace {
struct LogState {
    std::mutex m;
    std::atomic<LogLevel> minLevel{LogLevel::Info};
    std::map<int, LogSink> sinks;
    int nextId = 1;
    LogState() {
        sinks[0] = [](const LogRecord& r) { std::fprintf(stderr, "%s\n", Log::Format(r).c_str()); };
    }
};
LogState& L() {
    static LogState s;  // function-local: initialised on first use, so logging works from static initialisers too
    return s;
}
}  // namespace

const char* ToString(LogLevel level) {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info: return "INFO";
        case LogLevel::Warn: return "WARN";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Fatal: return "FATAL";
    }
    return "?";
}

void Log::SetMinLevel(LogLevel level) { L().minLevel = level; }
LogLevel Log::MinLevel() { return L().minLevel; }

int Log::AddSink(LogSink sink) {
    std::lock_guard lock(L().m);
    int id = L().nextId++;
    L().sinks[id] = std::move(sink);
    return id;
}

void Log::RemoveSink(int id) {
    std::lock_guard lock(L().m);
    L().sinks.erase(id);
}

std::string Log::Format(const LogRecord& r) {
    std::string s = std::string(ToString(r.level)) + " " + std::string(r.channel) + ": " + std::string(r.message);
    for (auto& f : r.fields) s += " " + f.key + "=" + f.value;
    return s;
}

void Log::Write(LogLevel level, std::string_view channel, std::string_view message, std::initializer_list<LogField> fields) {
    if (level < L().minLevel.load()) return;
    std::vector<LogField> fv(fields);
    LogRecord r{level, channel, message, fv};
    std::lock_guard lock(L().m);
    for (auto& [id, sink] : L().sinks) sink(r);
}

// ── Error ──
const char* ToString(ErrorCode code) {
    switch (code) {
        case ErrorCode::None: return "None";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::NotSupported: return "NotSupported";
        case ErrorCode::NotFound: return "NotFound";
        case ErrorCode::DeviceLost: return "DeviceLost";
        case ErrorCode::OutOfMemory: return "OutOfMemory";
        case ErrorCode::CompileFailed: return "CompileFailed";
        case ErrorCode::BackendFailure: return "BackendFailure";
        case ErrorCode::IoError: return "IoError";
    }
    return "?";
}

std::string Error::ToString() const { return std::string(Core::ToString(code)) + ": " + message; }

}  // namespace HLIB::Engine::Core

namespace HLIB::Engine::Platform {

// ── Platform ──
PlatformInfo GetPlatformInfo() {
    PlatformInfo p{};
#if defined(__ANDROID__)
    p.os = OS::Android;
#elif defined(_WIN32)
    p.os = OS::Windows;
#elif defined(__APPLE__)
    p.os = OS::MacOS;
#elif defined(__linux__)
    p.os = OS::Linux;
#else
    p.os = OS::Unknown;
#endif
#if defined(__x86_64__) || defined(_M_X64)
    p.arch = Arch::X64;
#elif defined(__aarch64__) || defined(_M_ARM64)
    p.arch = Arch::Arm64;
#elif defined(__i386__) || defined(_M_IX86)
    p.arch = Arch::X86;
#elif defined(__arm__) || defined(_M_ARM)
    p.arch = Arch::Arm;
#else
    p.arch = Arch::Unknown;
#endif
    p.hardwareThreads = std::max(1u, std::thread::hardware_concurrency());
#ifdef NDEBUG
    p.debugBuild = false;
#else
    p.debugBuild = true;
#endif
    return p;
}

const char* ToString(OS os) {
    switch (os) {
        case OS::Windows: return "Windows";
        case OS::Linux: return "Linux";
        case OS::Android: return "Android";
        case OS::MacOS: return "macOS";
        default: return "Unknown";
    }
}

const char* ToString(Arch arch) {
    switch (arch) {
        case Arch::X64: return "x64";
        case Arch::Arm64: return "arm64";
        case Arch::X86: return "x86";
        case Arch::Arm: return "arm";
        default: return "unknown";
    }
}

}  // namespace HLIB::Engine::Platform

namespace HLIB::Engine::Memory {

// ── Memory ──
namespace {
struct TagCounters {
    std::atomic<int64_t> live{0}, peak{0}, allocs{0};
};
TagCounters g_mem[(size_t)MemTag::Count];

void Count(MemTag tag, int64_t delta) {
    auto& c = g_mem[(size_t)tag];
    int64_t now = c.live.fetch_add(delta) + delta;
    if (delta > 0) {
        c.allocs.fetch_add(1);
        int64_t peak = c.peak.load();
        while (now > peak && !c.peak.compare_exchange_weak(peak, now)) {}
    }
}
}  // namespace

const char* ToString(MemTag tag) {
    static const char* names[] = {"General", "Graphics", "Mesh", "Texture", "Shader", "Audio", "Physics", "Scripting"};
    return (size_t)tag < (size_t)MemTag::Count ? names[(size_t)tag] : "?";
}

void* MemoryTracker::Allocate(size_t bytes, MemTag tag, size_t align) {
    void* p = ::operator new(bytes, std::align_val_t(align));
    Count(tag, (int64_t)bytes);
    return p;
}

void MemoryTracker::Free(void* p, size_t bytes, MemTag tag, size_t align) {
    if (!p) return;
    ::operator delete(p, std::align_val_t(align));
    Count(tag, -(int64_t)bytes);
}

void MemoryTracker::Record(MemTag tag, int64_t deltaBytes) { Count(tag, deltaBytes); }

MemStats MemoryTracker::Stats(MemTag tag) {
    auto& c = g_mem[(size_t)tag];
    return {c.live.load(), c.peak.load(), c.allocs.load()};
}

int64_t MemoryTracker::TotalLiveBytes() {
    int64_t t = 0;
    for (auto& c : g_mem) t += c.live.load();
    return t;
}

}  // namespace HLIB::Engine::Memory

namespace HLIB::Engine::Threading {

// ── Jobs ──
JobSystem::JobSystem(unsigned workers) {
    if (workers == 0) workers = std::max(1u, Platform::GetPlatformInfo().hardwareThreads - 1);
    for (unsigned i = 0; i < workers; ++i) threads_.emplace_back([this] { WorkerLoop(); });
}

JobSystem::~JobSystem() {
    {
        std::lock_guard lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : threads_) t.join();
}

void JobSystem::WaitGroup::Wait() {
    std::unique_lock lock(m_);
    cv_.wait(lock, [this] { return pending_.load() == 0; });
}

void JobSystem::Submit(std::function<void()> job, WaitGroup* group) {
    if (group) group->pending_.fetch_add(1);
    {
        std::lock_guard lock(m_);
        queue_.emplace_back(std::move(job), group);
    }
    cv_.notify_one();
}

bool JobSystem::RunOne() {
    std::pair<std::function<void()>, WaitGroup*> item;
    {
        std::lock_guard lock(m_);
        if (queue_.empty()) return false;
        item = std::move(queue_.back());
        queue_.pop_back();
    }
    try {
        item.first();
    } catch (const std::exception& e) {
        HLOG_ERROR("HEngine.Threading", "job threw", {"what", e.what()});
    } catch (...) {
        HLOG_ERROR("HEngine.Threading", "job threw an unknown exception");
    }
    if (WaitGroup* g = item.second) {
        std::lock_guard lock(g->m_);
        if (g->pending_.fetch_sub(1) == 1) g->cv_.notify_all();
    }
    return true;
}

void JobSystem::WorkerLoop() {
    for (;;) {
        {
            std::unique_lock lock(m_);
            cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (stop_ && queue_.empty()) return;
        }
        RunOne();
    }
}

void JobSystem::ParallelFor(size_t count, size_t minChunk, const std::function<void(size_t, size_t)>& fn) {
    if (count == 0) return;
    size_t parts = std::max<size_t>(1, std::min<size_t>(WorkerCount() + 1, (count + minChunk - 1) / std::max<size_t>(1, minChunk)));
    size_t chunk = (count + parts - 1) / parts;
    WaitGroup wg;
    for (size_t b = chunk; b < count; b += chunk) {
        size_t e = std::min(count, b + chunk);
        Submit([&fn, b, e] { fn(b, e); }, &wg);
    }
    fn(0, std::min(count, chunk));
    while (RunOne()) {}  // help with the queue instead of only sleeping
    wg.Wait();
}

}  // namespace HLIB::Engine::Threading
