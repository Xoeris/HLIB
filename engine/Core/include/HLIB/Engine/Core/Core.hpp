// HEngine core (ARCHITECTURE §6): logging, error handling, platform detection, jobs, memory tracking, time.
// No graphics API, UI toolkit or OS headers here (Rules 7, 17).
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace HLIB::Engine::Core {

// ── Logging: structured (level, channel, message, key=value fields), thread-safe, pluggable sinks ──
enum class LogLevel { Trace, Debug, Info, Warn, Error, Fatal };
const char* ToString(LogLevel level);

struct LogField {
    std::string key, value;
    LogField(std::string k, std::string v) : key(std::move(k)), value(std::move(v)) {}
    LogField(std::string k, const char* v) : key(std::move(k)), value(v) {}
    template <class N, class = std::enable_if_t<std::is_arithmetic_v<N>>>
    LogField(std::string k, N v) : key(std::move(k)), value(std::to_string(v)) {}
};

struct LogRecord {
    LogLevel level;
    std::string_view channel;
    std::string_view message;
    const std::vector<LogField>& fields;
};

using LogSink = std::function<void(const LogRecord&)>;

class Log {
public:
    static void SetMinLevel(LogLevel level);
    static LogLevel MinLevel();
    // Returns an id for RemoveSink. The default stderr sink is id 0.
    static int AddSink(LogSink sink);
    static void RemoveSink(int id);
    static void Write(LogLevel level, std::string_view channel, std::string_view message, std::initializer_list<LogField> fields = {});
    // "level channel: message key=value ..." - the format of the default sink, also used by tests
    static std::string Format(const LogRecord& r);
};

#define HLOG_INFO(ch, msg, ...) ::HLIB::Engine::Core::Log::Write(::HLIB::Engine::Core::LogLevel::Info, ch, msg, {__VA_ARGS__})
#define HLOG_WARN(ch, msg, ...) ::HLIB::Engine::Core::Log::Write(::HLIB::Engine::Core::LogLevel::Warn, ch, msg, {__VA_ARGS__})
#define HLOG_ERROR(ch, msg, ...) ::HLIB::Engine::Core::Log::Write(::HLIB::Engine::Core::LogLevel::Error, ch, msg, {__VA_ARGS__})
#define HLOG_DEBUG(ch, msg, ...) ::HLIB::Engine::Core::Log::Write(::HLIB::Engine::Core::LogLevel::Debug, ch, msg, {__VA_ARGS__})

// ── Error handling policy: engine APIs return Result<T>; exceptions never cross module boundaries ──
enum class ErrorCode {
    None,
    InvalidArgument,
    NotSupported,      // feature / backend / stage not available on this device or profile
    NotFound,
    DeviceLost,
    OutOfMemory,
    CompileFailed,     // HSL diagnostics are attached to the message
    BackendFailure,    // the graphics API returned an error
    IoError,
};
const char* ToString(ErrorCode code);

struct Error {
    ErrorCode code = ErrorCode::None;
    std::string message;
    bool Ok() const { return code == ErrorCode::None; }  // operations without a result return Error; None = success
    std::string ToString() const;
};

template <class T>
class Result {
public:
    Result(T value) : v_(std::move(value)) {}
    Result(Error error) : v_(std::move(error)) {}
    bool Ok() const { return v_.index() == 0; }
    explicit operator bool() const { return Ok(); }
    T& Value() { return std::get<0>(v_); }
    const T& Value() const { return std::get<0>(v_); }
    T* operator->() { return &Value(); }
    T& operator*() { return Value(); }
    const Error& Err() const { return std::get<1>(v_); }
private:
    std::variant<T, Error> v_;
};

inline Error MakeError(ErrorCode code, std::string message) { return Error{code, std::move(message)}; }

}  // namespace HLIB::Engine::Core

namespace HLIB::Engine::Platform {

// ── Platform detection (compile time + a few run-time facts from the standard library) ──
enum class OS { Windows, Linux, Android, MacOS, Unknown };
enum class Arch { X64, Arm64, X86, Arm, Unknown };

struct PlatformInfo {
    OS os;
    Arch arch;
    unsigned hardwareThreads;
    bool debugBuild;
};
PlatformInfo GetPlatformInfo();
const char* ToString(OS os);
const char* ToString(Arch arch);

}  // namespace HLIB::Engine::Platform

namespace HLIB::Engine::Memory {

// ── Memory tracking: tagged allocation counters (ARCHITECTURE §30 "memory diagnostics") ──
enum class MemTag : uint8_t { General, Graphics, Mesh, Texture, Shader, Audio, Physics, Scripting, Count };
const char* ToString(MemTag tag);

struct MemStats {
    int64_t liveBytes = 0;
    int64_t peakBytes = 0;
    int64_t allocations = 0;
};

class MemoryTracker {
public:
    static void* Allocate(size_t bytes, MemTag tag, size_t align = alignof(std::max_align_t));
    static void Free(void* p, size_t bytes, MemTag tag, size_t align = alignof(std::max_align_t));
    // For memory owned elsewhere (GPU heaps, driver allocations): count it without allocating
    static void Record(MemTag tag, int64_t deltaBytes);
    static MemStats Stats(MemTag tag);
    static int64_t TotalLiveBytes();
};

// std-compatible allocator that counts under a tag: std::vector<float, TrackedAllocator<float, MemTag::Mesh>>
template <class T, MemTag Tag = MemTag::General>
struct TrackedAllocator {
    using value_type = T;
    TrackedAllocator() = default;
    template <class U> TrackedAllocator(const TrackedAllocator<U, Tag>&) {}
    T* allocate(size_t n) { return static_cast<T*>(MemoryTracker::Allocate(n * sizeof(T), Tag, alignof(T))); }
    void deallocate(T* p, size_t n) { MemoryTracker::Free(p, n * sizeof(T), Tag, alignof(T)); }
    template <class U> struct rebind { using other = TrackedAllocator<U, Tag>; };
    bool operator==(const TrackedAllocator&) const { return true; }
};

}  // namespace HLIB::Engine::Memory

namespace HLIB::Engine::Threading {

// ── Job system: a fixed worker pool; WaitGroup joins a batch; ParallelFor splits a range ──
class JobSystem {
public:
    explicit JobSystem(unsigned workers = 0);  // 0 = hardware threads - 1 (at least 1)
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    class WaitGroup {
    public:
        void Wait();
    private:
        friend class JobSystem;
        std::atomic<int> pending_{0};
        std::mutex m_;
        std::condition_variable cv_;
    };

    void Submit(std::function<void()> job, WaitGroup* group = nullptr);
    // Runs fn(begin, end) over [0, count) in chunks of at least minChunk; blocks until done (the caller helps).
    void ParallelFor(size_t count, size_t minChunk, const std::function<void(size_t, size_t)>& fn);
    unsigned WorkerCount() const { return (unsigned)threads_.size(); }

private:
    bool RunOne();
    void WorkerLoop();
    std::vector<std::thread> threads_;
    std::vector<std::pair<std::function<void()>, WaitGroup*>> queue_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false;
};

}  // namespace HLIB::Engine::Threading

namespace HLIB::Engine::Core {

// ── Time ──
class Clock {
public:
    Clock() : start_(std::chrono::steady_clock::now()), last_(start_) {}
    double Seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }
    // Seconds since the previous Tick (frame delta)
    double Tick() {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        return dt;
    }
private:
    std::chrono::steady_clock::time_point start_, last_;
};

}  // namespace HLIB::Engine::Core
