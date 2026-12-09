#include "Check.hpp"
#include "HLIB/Engine/Core/Core.hpp"

#include <atomic>
#include <numeric>
#include <vector>

using namespace HLIB::Engine::Core;
using namespace HLIB::Engine::Memory;
using namespace HLIB::Engine::Platform;
using namespace HLIB::Engine::Threading;

int main() {
    // logging: structured fields reach custom sinks; min level filters
    std::vector<std::string> lines;
    int sink = Log::AddSink([&](const LogRecord& r) { lines.push_back(Log::Format(r)); });
    Log::SetMinLevel(LogLevel::Info);
    HLOG_INFO("Test", "hello", {"frame", 3}, {"backend", "vulkan"});
    HLOG_DEBUG("Test", "filtered");
    Log::RemoveSink(sink);
    CHECK(lines.size() == 1);
    CHECK(!lines.empty() && lines[0] == "INFO Test: hello frame=3 backend=vulkan");

    // errors
    Result<int> good = 7;
    Result<int> bad = MakeError(ErrorCode::NotSupported, "no compute");
    CHECK(good.Ok() && *good == 7);
    CHECK(!bad.Ok() && bad.Err().code == ErrorCode::NotSupported);
    CHECK(bad.Err().ToString() == "NotSupported: no compute");

    // platform
    PlatformInfo p = GetPlatformInfo();
    CHECK(p.hardwareThreads >= 1);
#if defined(__linux__) && !defined(__ANDROID__)
    CHECK(p.os == OS::Linux);
#endif

    // memory tracking
    int64_t before = MemoryTracker::Stats(MemTag::Mesh).liveBytes;
    {
        std::vector<float, TrackedAllocator<float, MemTag::Mesh>> v(1000);
        CHECK(MemoryTracker::Stats(MemTag::Mesh).liveBytes - before >= (int64_t)(1000 * sizeof(float)));
    }
    CHECK(MemoryTracker::Stats(MemTag::Mesh).liveBytes == before);
    CHECK(MemoryTracker::Stats(MemTag::Mesh).peakBytes >= (int64_t)(1000 * sizeof(float)));
    MemoryTracker::Record(MemTag::Graphics, 4096);
    CHECK(MemoryTracker::Stats(MemTag::Graphics).liveBytes == 4096);
    MemoryTracker::Record(MemTag::Graphics, -4096);

    // jobs: every index visited exactly once; wait groups join; exceptions do not kill workers
    JobSystem jobs(3);
    std::vector<std::atomic<int>> hits(10007);
    jobs.ParallelFor(hits.size(), 64, [&](size_t b, size_t e) { for (size_t i = b; i < e; ++i) hits[i]++; });
    bool once = true;
    for (auto& h : hits) once = once && h.load() == 1;
    CHECK(once);
    JobSystem::WaitGroup wg;
    std::atomic<int> sum{0};
    for (int i = 1; i <= 100; ++i) jobs.Submit([&sum, i] { sum += i; }, &wg);
    jobs.Submit([] { throw std::runtime_error("boom"); }, &wg);
    wg.Wait();
    CHECK(sum == 5050);

    // time
    Clock c;
    CHECK(c.Seconds() >= 0.0 && c.Tick() >= 0.0);
    return Checks::Exit();
}
