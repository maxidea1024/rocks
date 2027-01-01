#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatPublisher.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>
#include <TraceCapture/TraceCounter.h>
#include <string.h>

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::net::test {
namespace net_stat_tests_file {
namespace {

constexpr uint64 Second = 1'000'000'000;
constexpr double InfiniteValue = platform::BitCast<double>(uint64{0x7FF0'0000'0000'0000});

constinit NetStat TestHostEvents{"net.test.host_events", NetStatKind::Counter, NetStatScope::Host,
                                 NetStatAlways,          NetStatUnit::Count,   "Test host counter"};
constinit NetStat TestHostGauge{"net.test.host_gauge", NetStatKind::Gauge, NetStatScope::Host,
                                NetStatAlways,         NetStatUnit::Count, "Test host gauge"};
constinit NetStat TestBytes{"net.test.bytes", NetStatKind::Counter, NetStatScope::Connection,
                            NetStatAlways,    NetStatUnit::Bytes,   "Test connection counter"};
constinit NetStat TestRtt{"net.test.rtt_ms", NetStatKind::Gauge,        NetStatScope::Connection,
                          NetStatAlways,     NetStatUnit::Milliseconds, "Test connection gauge"};
constinit NetStat TestSize{"net.test.size", NetStatKind::Histogram, NetStatScope::Connection,
                           NetStatAlways,   NetStatUnit::Bytes,     "Test connection histogram"};
constinit NetStat TestDetailed{"net.test.detailed", NetStatKind::Counter, NetStatScope::Connection,
                               NetStatDetailed,     NetStatUnit::Count,   "Test detailed counter"};
constinit NetStat TestSchema{"net.test.schema", NetStatKind::Counter, NetStatScope::Schema,
                             NetStatAlways,     NetStatUnit::Count,   "Test schema counter"};
constinit NetStat TestDuplicateName{"net.test.bytes", NetStatKind::Counter, NetStatScope::Host,
                                    NetStatAlways,    NetStatUnit::Count,   "Same name on purpose"};
constinit NetStat TestNeverRegistered{"net.test.never",         NetStatKind::Counter,
                                      NetStatScope::Connection, NetStatAlways,
                                      NetStatUnit::Count,       "Never registered"};

bool RegisterTestStats() noexcept {
    NetStat* const stats[] = {&TestHostEvents, &TestHostGauge, &TestBytes, &TestRtt,
                              &TestSize,       &TestDetailed,  &TestSchema};
    return NetStatRegistry::TryRegister(Span<NetStat* const>(stats)).IsOk();
}

constexpr char TakeCounterProbe[] = "net-stat-take-counter";
constexpr char TakeGaugeProbe[] = "net-stat-take-gauge";
constexpr char TakeHistogramProbe[] = "net-stat-take-histogram";
// 끝까지 갔다. 준비하다 실패하면 0으로 끝난다.
constexpr int TakeProbeFinished = 3;

int TakeProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    NetStatBlock all;
    NetStatBlock job;
    if (!RegisterTestStats() || !all.TryInitialize(NetStatScope::Connection) ||
        !job.TryInitialize(NetStatScope::Connection)) {
        return 0;
    }

    job.Add(TestBytes);
    for (int argument = 0; argument < argc; ++argument) {
        if (strcmp(argv[argument], TakeGaugeProbe) == 0) {
            job.Set(TestRtt, 0.0);
        } else if (strcmp(argv[argument], TakeHistogramProbe) == 0) {
            job.Record(TestSize, 64.0);
        }
    }

    all.Take(job);
    return all.Total(TestBytes) == 1 ? TakeProbeFinished : 0;
}

const bool TakeProbesRegistered = rocks::test::RegisterProcessProbe(TakeCounterProbe, &TakeProbe) &&
                                  rocks::test::RegisterProcessProbe(TakeGaugeProbe, &TakeProbe) &&
                                  rocks::test::RegisterProcessProbe(TakeHistogramProbe, &TakeProbe);

} // namespace

static_assert(detail::IsValidNetStatName("net.a.b_2"));
static_assert(!detail::IsValidNetStatName("net."));
static_assert(!detail::IsValidNetStatName("net.a."));
static_assert(!detail::IsValidNetStatName("net..a"));
static_assert(!detail::IsValidNetStatName("net.2a"));
static_assert(!detail::IsValidNetStatName("net._a"));
static_assert(!detail::IsValidNetStatName("net.A"));
static_assert(!detail::IsValidNetStatName("rpc.a"));

TEST(NetStat_RegistryIsIdempotentAndRejectsDuplicates) {
    REQUIRE(RegisterTestStats());
    const uint32 count = NetStatRegistry::Count();
    const uint32 index = TestBytes.Index();
    REQUIRE(RegisterTestStats());
    CHECK(NetStatRegistry::Count() == count && TestBytes.Index() == index);
    CHECK(NetStatRegistry::Find("net.test.bytes") == &TestBytes);
    CHECK(NetStatRegistry::Find("net.test.byte") == nullptr);
    CHECK(&NetStatRegistry::At(index) == &TestBytes);

    // 하나라도 틀리면 앞의 것도 등록하지 않는다.
    NetStat* const mixed[] = {&TestNeverRegistered, &TestDuplicateName};
    CHECK(NetStatRegistry::TryRegister(Span<NetStat* const>(mixed)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(NetStatRegistry::Count() == count);
    CHECK(TestNeverRegistered.Index() == NetStatUnregistered);
    NetStat* const missing[] = {nullptr};
    CHECK(NetStatRegistry::TryRegister(Span<NetStat* const>(missing)).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(NetStat_HistogramBucketsCoverTheRange) {
    CHECK(NetHistogramBucketOf(0.0, 1.0) == 0 && NetHistogramBucketOf(-5.0, 1.0) == 0);
    CHECK(NetHistogramBucketOf(0.99, 1.0) == 0 && NetHistogramBucketOf(1.0, 1.0) == 1);
    CHECK(NetHistogramBucketOf(1.25, 1.0) == 2 && NetHistogramBucketOf(2.0, 1.0) == 5);
    CHECK(NetHistogramBucketOf(1e300, 1.0) == NetHistogramBucketCount - 1);
    for (uint32 bucket = 1; bucket < NetHistogramBucketCount; ++bucket) {
        const double lower = NetHistogramLowerBound(bucket, 1.0);
        const double upper = NetHistogramLowerBound(bucket + 1, 1.0);
        CHECK(NetHistogramBucketOf(lower, 1.0) == bucket);
        CHECK(upper > lower && upper - lower <= lower * 0.25);
        CHECK(NetHistogramBucketOf(lower + (upper - lower) * 0.999, 1.0) == bucket);
    }
}

TEST(NetStat_HistogramQuantilesMergeAndDifference) {
    NetHistogram first;
    for (uint32 value = 1; value <= 100; ++value) {
        first.Record(value);
    }

    CHECK(first.Count() == 100 && first.Mean() == 50.5);
    CHECK(first.Quantile(0.0) == 1.0 && first.Quantile(1.0) == 100.0);
    CHECK(first.Quantile(0.5) > 40.0 && first.Quantile(0.5) < 60.0);
    CHECK(first.Quantile(0.95) > 80.0 && first.Quantile(0.95) <= 100.0);

    NetHistogram both = first;
    NetHistogram more;
    more.Record(1000.0);
    more.Record(-3.0);
    both.Merge(more);
    CHECK(both.Count() == 102 && both.minimum == -3.0 && both.maximum == 1000.0);

    const NetHistogram added = both.Since(first);
    CHECK(added.Count() == 2 && added.sum == 997.0);
    CHECK(added.minimum == -3.0 && added.maximum == 1000.0);
    CHECK(both.Since(both).Count() == 0 && both.Since(both).Quantile(0.5) == 0.0);
    CHECK(NetHistogram{}.Quantile(0.5) == 0.0 && NetHistogram{}.Mean() == 0.0);
}

TEST(NetStat_BlockCountsOnlyWhatIsEnabled) {
    REQUIRE(RegisterTestStats());
    NetStatBlock block;
    block.Add(TestBytes, 3); // 초기화하지 않은 블록은 세지 않는다
    CHECK(block.Total(TestBytes) == 0);

    REQUIRE(block.TryInitialize(NetStatScope::Connection));
    block.Add(TestBytes, 3);
    block.Add(TestBytes);
    CHECK(block.Total(TestBytes) == 4);
    CHECK(!block.HasValue(TestRtt) && block.Value(TestRtt) == 0.0);
    block.Set(TestRtt, InfiniteValue);
    CHECK(!block.HasValue(TestRtt));
    block.Set(TestRtt, 42.5);
    CHECK(block.HasValue(TestRtt) && block.Value(TestRtt) == 42.5);

    block.Record(TestSize, 100.0);
    block.Record(TestSize, 300.0);
    const NetHistogram sizes = block.Distribution(TestSize);
    CHECK(sizes.Count() == 2 && sizes.sum == 400.0);
    CHECK(sizes.minimum == 100.0 && sizes.maximum == 300.0);

    block.SetDetail(NetStatAlways);
    block.Add(TestDetailed);
    CHECK(block.Total(TestDetailed) == 0);
    block.SetDetail(NetStatDetailed);
    block.Add(TestDetailed);
    CHECK(block.Total(TestDetailed) == 1);
    block.Add(TestNeverRegistered);
    CHECK(block.Total(TestNeverRegistered) == 0);
}

// 작업이 센 것을 모은다. 옮긴 것은 비고, 다시 옮겨도 두 번 세지 않는다.
TEST(NetStat_TakenCountsMoveOnce) {
    REQUIRE(RegisterTestStats());
    NetStatBlock all;
    NetStatBlock job;
    REQUIRE((all.TryInitialize(NetStatScope::Connection) &&
             job.TryInitialize(NetStatScope::Connection)));
    all.Add(TestBytes, 5);
    all.Set(TestRtt, 12.0);
    job.Add(TestBytes, 3);
    job.Add(TestDetailed, 2);
    all.Take(job);
    all.Take(job);
    CHECK((all.Total(TestBytes) == 8 && all.Total(TestDetailed) == 2));
    CHECK((job.Total(TestBytes) == 0 && job.Total(TestDetailed) == 0));
    CHECK(all.Value(TestRtt) == 12.0);

    // 받는 쪽이 세지 않는 단계의 것은 버린다. 나중에 켜도 나타나지 않는다.
    all.SetDetail(NetStatAlways);
    job.Add(TestDetailed, 7);
    job.Add(TestBytes);
    all.Take(job);
    all.SetDetail(NetStatDetailed);
    all.Take(job);
    CHECK((all.Total(TestBytes) == 9 && all.Total(TestDetailed) == 2));

    // 초기화하지 않은 블록은 어느 쪽이든 세지 않는다.
    NetStatBlock empty;
    all.Take(empty);
    job.Add(TestBytes, 4);
    empty.Take(job);
    CHECK((all.Total(TestBytes) == 9 && empty.Total(TestBytes) == 0));
}

// Counter가 아닌 것을 조용히 잃지 않는다.
TEST(NetStat_TakingOtherKindsIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(TakeProbesRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    for (const char* mode : {TakeCounterProbe, TakeGaugeProbe, TakeHistogramProbe}) {
        const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                       {mode, strlen(mode)}};
        platform::ProcessStartInfo info;
        info.executable = executable;
        info.executableBytes = executableBytes;
        info.arguments = arguments;
        info.argumentCount = 2;
        info.output = platform::ProcessStreamMode::Null;
        info.error = platform::ProcessStreamMode::Pipe;
        char error[4096] = {};
        platform::ProcessRunOptions options;
        options.error = error;
        options.errorCapacity = sizeof(error) - 1;
        const platform::ProcessRunResult run = platform::RunProcess(info, options);
        REQUIRE((run.status && !run.timedOut));
        const bool finished = run.exit.kind == platform::ProcessExitKind::Exited &&
                              run.exit.code == TakeProbeFinished;
        const bool reported = strstr(error, "can only take counters") != nullptr;
        CHECK((finished == (mode == TakeCounterProbe) && reported != finished));
    }
}

TEST(NetStat_PublisherAggregatesRatesAndDistributions) {
    REQUIRE(RegisterTestStats());
    NetStatPublisher publisher;
    REQUIRE(publisher.TryInitialize({.role = NetStatRole::Server}));
    NetStatBlock first;
    NetStatBlock second;
    NetStatBlock unmeasured;
    REQUIRE(first.TryInitialize(NetStatScope::Connection));
    REQUIRE(second.TryInitialize(NetStatScope::Connection));
    REQUIRE(unmeasured.TryInitialize(NetStatScope::Connection));
    REQUIRE(publisher.TryAttach(first) && publisher.TryAttach(second) &&
            publisher.TryAttach(unmeasured));
    CHECK(publisher.TryAttach(first).Error() == ErrorCode::AlreadyExists);

    const int64 tracedBefore =
        NetStatRegistry::ValueTrace(TestBytes.Index(), NetStatRole::Server).Value();
    CHECK(!publisher.Update(5 * Second));
    publisher.Host().Add(TestHostEvents, 10);
    first.Add(TestBytes, 100);
    second.Add(TestBytes, 300);
    first.Set(TestRtt, 20.0);
    second.Set(TestRtt, 80.0);
    first.Record(TestSize, 64.0);
    CHECK(!publisher.Update(5 * Second + Second / 2));
    CHECK(publisher.Total(TestBytes) == 400 && publisher.Read(TestBytes).total == 0);
    REQUIRE(publisher.Update(7 * Second)); // 2초가 지났다

    CHECK(publisher.Read(TestBytes).total == 400 && publisher.Read(TestBytes).value == 200.0);
    CHECK(publisher.Read(TestHostEvents).value == 5.0);
    const NetStatReading rtt = publisher.Read(TestRtt);
    CHECK(rtt.instances == 2 && rtt.maximum == 80.0 && rtt.high == 80.0);
    CHECK(publisher.Read(TestSize).total == 1 && publisher.Read(TestSize).value == 64.0);
    CHECK(NetStatRegistry::ValueTrace(TestBytes.Index(), NetStatRole::Server).Value() ==
          tracedBefore + 400);

    // 뗀 블록의 누적값은 남는다.
    publisher.Detach(second);
    publisher.Detach(second);
    first.Add(TestBytes, 50);
    REQUIRE(publisher.Update(8 * Second));
    CHECK(publisher.Read(TestBytes).total == 450 && publisher.Read(TestBytes).value == 50.0);
    CHECK(publisher.Read(TestRtt).instances == 1);
    CHECK(publisher.SampleCount() == 2);

    // 다시 붙인 블록을 두 번 세지 않는다. 붙은 블록은 다시 만들 수 없다.
    CHECK(second.Total(TestBytes) == 0 && !second.HasValue(TestRtt));
    REQUIRE(publisher.TryAttach(second));
    CHECK(publisher.Total(TestBytes) == 450);
    CHECK(second.TryInitialize(NetStatScope::Connection).Error() == ErrorCode::Busy);
    publisher.Detach(second);
    CHECK(publisher.Sample(TestBytes, 0).value == 50.0F);
    CHECK(publisher.Sample(TestBytes, 1).value == 200.0F);
    CHECK(publisher.Sample(TestBytes, 2).value == 0.0F);
    CHECK(publisher.Read(TestSize).value == 0.0 && publisher.Distribution(TestSize).Count() == 1);

    publisher.Reset();
    CHECK(publisher.Total(TestBytes) == 0 && publisher.Read(TestBytes).total == 0);
    CHECK(publisher.Distribution(TestSize).Count() == 0);
    first.Add(TestBytes, 7);
    first.Record(TestSize, 9.0);
    CHECK(publisher.Total(TestBytes) == 7 && publisher.Distribution(TestSize).Count() == 1);
    // Reset 앞의 것과 뗀 블록의 것도 든 누적이다.
    CHECK(publisher.LifetimeTotal(TestBytes) == 457);
    CHECK(publisher.LifetimeDistribution(TestSize).Count() == 2);
    publisher.Detach(first);
    publisher.Detach(unmeasured);
    publisher.Reset();
    CHECK(publisher.LifetimeTotal(TestBytes) == 457);
    CHECK((publisher.LifetimeDistribution(TestSize).Count() == 2 &&
           publisher.LifetimeDistribution(TestSize).sum == 73.0));
    // 종류가 다르거나 등록하지 않은 것은 0이다.
    CHECK((publisher.LifetimeTotal(TestSize) == 0 && publisher.LifetimeTotal(TestRtt) == 0));
    CHECK(publisher.LifetimeTotal(TestNeverRegistered) == 0);
    CHECK(publisher.LifetimeDistribution(TestBytes).Count() == 0);
}

TEST(NetStat_PublisherHistoryWraps) {
    REQUIRE(RegisterTestStats());
    NetStatPublisher publisher;
    REQUIRE(publisher.TryInitialize({}));
    (void)publisher.Update(Second);
    for (uint32 round = 0; round < NetStatHistoryCount + 5; ++round) {
        publisher.Host().Set(TestHostGauge, round);
        REQUIRE(publisher.Update((round + 2) * Second));
    }

    CHECK(publisher.SampleCount() == NetStatHistoryCount);
    CHECK(publisher.Sample(TestHostGauge, 0).value == NetStatHistoryCount + 4.0F);
    CHECK(publisher.Sample(TestHostGauge, NetStatHistoryCount - 1).value == 5.0F);
    CHECK(publisher.Sample(TestHostGauge, NetStatHistoryCount).value == 0.0F);
}

// 이력의 길이는 publisher마다 정한다. 없어도 합계와 마지막 값은 그대로다.
TEST(NetStat_PublisherHistoryIsOptional) {
    REQUIRE(RegisterTestStats());
    for (const uint32 history : {0u, 1u, 3u}) {
        NetStatPublisher publisher;
        REQUIRE(publisher.TryInitialize({.historyCount = history}));
        (void)publisher.Update(Second);
        for (uint32 round = 1; round <= 5; ++round) {
            publisher.Host().Set(TestHostGauge, round);
            publisher.Host().Add(TestHostEvents);
            REQUIRE(publisher.Update((round + 1) * Second));
        }

        CHECK(publisher.SampleCount() == history);
        for (uint32 age = 0; age < 6; ++age) {
            const float expected = age < history ? 5.0F - static_cast<float>(age) : 0.0F;
            CHECK(publisher.Sample(TestHostGauge, age).value == expected);
        }

        CHECK(publisher.Read(TestHostGauge).value == 5.0 && publisher.Total(TestHostEvents) == 5);
    }
}

// Trace를 쓰지 않는 publisher는 같은 역할의 카운터를 건드리지 않는다.
TEST(NetStat_PublisherLeavesTraceAlone) {
    REQUIRE(RegisterTestStats());
    const auto trace = [](const NetStat& stat) noexcept -> TraceCounter& {
        return NetStatRegistry::ValueTrace(stat.Index(), NetStatRole::Client);
    };
    for (const bool usesTrace : {true, false}) {
        const int64 events = trace(TestHostEvents).Value();
        trace(TestRtt).SetFloat(-1.0);
        trace(TestSize).SetFloat(-1.0);
        const double gauge = trace(TestHostGauge).FloatValue();
        NetStatPublisher publisher;
        NetStatBlock block;
        REQUIRE(publisher.TryInitialize({.role = NetStatRole::Client, .usesTrace = usesTrace}));
        REQUIRE(block.TryInitialize(NetStatScope::Connection));
        REQUIRE(publisher.TryAttach(block));
        (void)publisher.Update(Second);
        publisher.Host().Add(TestHostEvents, 2);
        publisher.Host().Set(TestHostGauge, 3.0);
        block.Set(TestRtt, 40.0);
        block.Record(TestSize, 100.0);
        REQUIRE(publisher.Update(2 * Second));
        CHECK((trace(TestHostEvents).Value() == events + 2) == usesTrace);
        CHECK((trace(TestHostEvents).Value() == events) != usesTrace);
        CHECK(trace(TestHostGauge).FloatValue() == gauge + (usesTrace ? 3.0 : 0.0));
        CHECK((trace(TestRtt).FloatValue() != -1.0) == usesTrace);
        CHECK((trace(TestSize).FloatValue() != -1.0) == usesTrace);
        CHECK(publisher.Read(TestRtt).value == 40.0 && publisher.Total(TestHostEvents) == 2);
        publisher.Detach(block);
    }
}

TEST(NetStat_HostGaugesOfTheSameRoleAddUpInTrace) {
    REQUIRE(RegisterTestStats());
    TraceCounter& traced = NetStatRegistry::ValueTrace(TestHostGauge.Index(), NetStatRole::Client);
    const double before = traced.FloatValue();
    {
        NetStatPublisher first;
        NetStatPublisher second;
        REQUIRE(first.TryInitialize({.role = NetStatRole::Client}));
        REQUIRE(second.TryInitialize({.role = NetStatRole::Client}));
        first.Host().Set(TestHostGauge, 3.0);
        second.Host().Set(TestHostGauge, 4.0);
        for (NetStatPublisher* publisher : {&first, &second}) {
            (void)publisher->Update(Second);
            (void)publisher->Update(2 * Second);
        }

        CHECK(traced.FloatValue() == before + 7.0);
    }

    CHECK(traced.FloatValue() == before);
    CHECK(StringView(traced.Name()) == StringView("net.cl.test.host_gauge"));
}

TEST(NetStat_PublisherRejectsScopesWithDynamicNames) {
    REQUIRE(RegisterTestStats());
    NetStatPublisher publisher;
    REQUIRE(publisher.TryInitialize({}));
    CHECK(publisher.TryInitialize({}).Error() == ErrorCode::AlreadyExists);
    NetStatBlock schema;
    REQUIRE(schema.TryInitialize(NetStatScope::Schema));
    CHECK(publisher.TryAttach(schema).Error() == ErrorCode::InvalidArgument);
    CHECK(publisher.Read(TestSchema).total == 0 && publisher.Total(TestSchema) == 0);
}

TEST(NetStat_AllocationFailuresAreReported) {
    REQUIRE(RegisterTestStats());
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    // 할당 k번째가 실패해도 다시 부르면 된다. 실패가 없을 때까지 k를 늘린다.
    bool finished = false;
    for (uint64 attempt = 1; attempt < 64 && !finished; ++attempt) {
        NetStatPublisher publisher;
        NetStatBlock block;
        failing.FailOnAttempt(attempt);
        const Result<void> ready = publisher.TryInitialize({});
        const Result<void> made = block.TryInitialize(NetStatScope::Connection);
        const Result<void> attached =
            ready && made ? publisher.TryAttach(block) : Result<void>::Success();
        finished = failing.Attempts() < attempt;
        CHECK(finished == (ready && made && attached));
        failing.DisableFailure();
        if (!ready) {
            CHECK(ready.Error() == ErrorCode::OutOfMemory && publisher.TryInitialize({}));
        }

        if (!attached) {
            CHECK(publisher.TryAttach(block));
        }

        publisher.Detach(block);
    }

    CHECK(finished);
}

} // namespace net_stat_tests_file
} // namespace rocks::net::test
