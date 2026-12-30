#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatPublisher.h>
#include <Platform/Memory.h>
#include <TraceCapture/TraceCounter.h>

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
    publisher.Detach(first);
    publisher.Detach(unmeasured);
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
