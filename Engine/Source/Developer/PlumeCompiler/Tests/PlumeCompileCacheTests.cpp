#include "PlumeCompileCacheTestEnv.h"
#include "PlumeCompilerTestLogs.h"

#include <Base/InitializerList.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompileMessageBytes.h>
#include <PlumeCompiler/PlumeMemoryCompileCache.h>

// PU4e4b CompilePlumeSystemCached 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e4b, 시험 목록 06.12.12절): 적중 = 새 컴파일, 즉시 상수 값만 바꾼
// 요청은 적중이고 새 값·앞 값 메시지 없음·빠진 값은 기본값, 값 길이 오류는 실패, 굽기는 값마다
// 키, 실패 컴파일도 적중, Find·Store 실패와 손상 원소·키 실패는 Warning 로그와 같은 결과.
namespace rocks::plume_compiler_test {

namespace {

constexpr float CacheValueOne = 3.0f;
constexpr float CacheValueTwo = 5.0f;
constexpr int32 CacheIntValue = 4;
// 원소 하나도 들지 않는 예산이다.
constexpr usize CacheTinyBudget = 1;
constexpr StringView CacheEntryCorrupt = "Plume compile cache entry is corrupt: {Cause}";

// 모든 호출이 IoError인 캐시다.
class FailingCache final : public PlumeCompileCache {
public:
    Result<Optional<PlumeCompileCacheEntry>> Find(const ContentHash& key) noexcept override {
        (void)key;
        return Result<Optional<PlumeCompileCacheEntry>>::Failure(ErrorCode::IoError);
    }

    Result<void> Store(const ContentHash& key,
                       const PlumeCompileCacheEntry& entry) noexcept override {
        (void)key;
        (void)entry;
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

PlumeCompileCacheEntry CacheEntryOf(Span<const uint8> format, Span<const uint8> messages) noexcept {
    PlumeCompileCacheEntry entry;
    Need(entry.format.TryAppend(format).IsOk() && entry.messages.TryAppend(messages).IsOk(),
         "entry copy failed");
    return entry;
}

} // namespace

TEST(PlumeCompiler_CacheHitMatchesFresh) {
    // 첫 호출은 새 컴파일, 둘째는 적중이고 형식 byte·메시지가 같다. 형식은 캐시 없이 컴파일한
    // byte와 같고(값 입힘 포함) Drag의 이름만 같은 int 값은 LiveConstantTypeMismatch다.
    CacheScene scene;
    const Array<uint8> one = FloatBytes({CacheValueOne});
    const Array<uint8> intValue = IntBytes({CacheIntValue});
    const PlumeCompileConstant values[] = {{CacheGravity, PlumeTypes::Float, one.View()},
                                           {CacheDrag, PlumeTypes::Int, intValue.View()}};
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeSystemCompileRequest request = scene.Request(values);
    const PlumeCachedCompile first = CacheRun(request, cache);
    CHECK(!first.hit);
    CHECK(first.key.HasValue());
    REQUIRE(first.succeeded);
    CHECK(first.messages.Size() == 1);
    CHECK(CacheHas(first.messages, PlumeCompileMessageCode::LiveConstantTypeMismatch, CacheDrag));
    CHECK(CacheSameBytes(first.format.View(), CacheFresh(request).View()));
    CHECK(cache.EntryCount() == 1);

    const PlumeCachedCompile second = CacheRun(request, cache);
    CHECK(second.hit);
    CHECK(second.succeeded);
    CHECK(*second.key == *first.key);
    CHECK(CacheSameBytes(second.format.View(), first.format.View()));
    CHECK(CacheSameMessages(second.messages, first.messages));
    CHECK(cache.EntryCount() == 1);
}

TEST(PlumeCompiler_CacheValueOnlyChange) {
    // 즉시 상수 값만 바꾼 요청은 적중이고 형식의 값은 새 값이다. 앞 요청 값의 메시지(Drag
    // 이름만 같은 값)는 남지 않고, 빠진 이름은 기본값으로 되돌린다.
    CacheScene scene;
    const Array<uint8> one = FloatBytes({CacheValueOne});
    const Array<uint8> two = FloatBytes({CacheValueTwo});
    const Array<uint8> intValue = IntBytes({CacheIntValue});
    const Array<uint8> defaultBytes = FloatBytes({SystemAccelDefault});
    const PlumeCompileConstant firstValues[] = {{CacheGravity, PlumeTypes::Float, one.View()},
                                                {CacheDrag, PlumeTypes::Int, intValue.View()}};
    const PlumeCompileConstant secondValues[] = {{CacheGravity, PlumeTypes::Float, two.View()}};
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeCachedCompile first = CacheRun(scene.Request(firstValues), cache);
    REQUIRE(first.succeeded);
    CHECK(SystemSameBytes(CacheLiveValue(first.format.View(), CacheGravity), one));

    const PlumeSystemCompileRequest secondRequest = scene.Request(secondValues);
    const PlumeCachedCompile second = CacheRun(secondRequest, cache);
    CHECK(second.hit);
    REQUIRE(second.succeeded);
    CHECK(second.messages.IsEmpty());
    CHECK(SystemSameBytes(CacheLiveValue(second.format.View(), CacheGravity), two));
    CHECK(SystemSameBytes(CacheLiveValue(second.format.View(), CacheDrag), defaultBytes));
    CHECK(CacheSameBytes(second.format.View(), CacheFresh(secondRequest).View()));

    const PlumeCachedCompile third = CacheRun(scene.Request({}), cache);
    CHECK(third.hit);
    REQUIRE(third.succeeded);
    CHECK(SystemSameBytes(CacheLiveValue(third.format.View(), CacheGravity), defaultBytes));
    CHECK(cache.EntryCount() == 1);
}

TEST(PlumeCompiler_CacheInvalidValueLength) {
    // 값 길이가 타입 크기와 다르면 적중이어도 InvalidPinValue Error이고 succeeded 거짓·형식 빔이다
    // (캐시 없는 컴파일도 실패다).
    CacheScene scene;
    const Array<uint8> wide = FloatBytes({CacheValueOne, CacheValueTwo});
    const PlumeCompileConstant values[] = {{CacheGravity, PlumeTypes::Float, wide.View()}};
    PlumeMemoryCompileCache cache(CacheBudget);
    REQUIRE(CacheRun(scene.Request({}), cache).succeeded);
    const PlumeSystemCompileRequest request = scene.Request(values);
    const PlumeCachedCompile compiled = CacheRun(request, cache);
    CHECK(compiled.hit);
    CHECK(!compiled.succeeded);
    CHECK(compiled.format.IsEmpty());
    CHECK(CacheHas(compiled.messages, PlumeCompileMessageCode::InvalidPinValue, CacheGravity));
    CHECK(CacheFresh(request).IsEmpty());
}

TEST(PlumeCompiler_CacheBakedKeysPerValue) {
    // 굽기(rapidIteration 거짓)는 값이 키에 있어 값마다 새 컴파일이고 같은 값은 적중이다.
    CacheScene scene;
    const Array<uint8> one = FloatBytes({CacheValueOne});
    const Array<uint8> two = FloatBytes({CacheValueTwo});
    const PlumeCompileConstant firstValues[] = {{CacheGravity, PlumeTypes::Float, one.View()}};
    const PlumeCompileConstant secondValues[] = {{CacheGravity, PlumeTypes::Float, two.View()}};
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeSystemCompileRequest firstRequest = scene.Request(firstValues, false);
    const PlumeCachedCompile first = CacheRun(firstRequest, cache);
    CHECK(!first.hit);
    REQUIRE(first.succeeded);
    CHECK(CacheSameBytes(first.format.View(), CacheFresh(firstRequest).View()));

    const PlumeCachedCompile second = CacheRun(scene.Request(secondValues, false), cache);
    CHECK(!second.hit);
    CHECK(!(*second.key == *first.key));
    CHECK(!CacheSameBytes(second.format.View(), first.format.View()));

    const PlumeCachedCompile again = CacheRun(scene.Request(firstValues, false), cache);
    CHECK(again.hit);
    CHECK(CacheSameBytes(again.format.View(), first.format.View()));
    CHECK(cache.EntryCount() == 2);
}

TEST(PlumeCompiler_CacheFailedCompileHits) {
    // 실패한 컴파일(예약 이미터 이름)도 메시지를 저장하고 적중한다(형식은 빔).
    CacheScene scene;
    scene.emitters[0].name = "Emitter";
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeSystemCompileRequest request = scene.Request({});
    const PlumeCachedCompile first = CacheRun(request, cache);
    CHECK(!first.hit);
    CHECK(!first.succeeded);
    CHECK(first.format.IsEmpty());
    CHECK(CacheHas(first.messages, PlumeCompileMessageCode::InvalidEmitterName, "Emitter"));

    const PlumeCachedCompile second = CacheRun(request, cache);
    CHECK(second.hit);
    CHECK(!second.succeeded);
    CHECK(second.format.IsEmpty());
    CHECK(CacheSameMessages(second.messages, first.messages));
}

TEST(PlumeCompiler_CacheFailuresWarn) {
    // Find·Store 실패와 예산보다 큰 원소는 Warning 로그이고 결과는 캐시 없는 컴파일과 같다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CacheScene scene;
    const PlumeSystemCompileRequest request = scene.Request({});
    const Array<uint8> fresh = CacheFresh(request);
    FailingCache failing;
    const PlumeCachedCompile failed = CacheRun(request, failing);
    CHECK(!failed.hit);
    CHECK(failed.succeeded);
    CHECK(CacheSameBytes(failed.format.View(), fresh.View()));
    CHECK(logs.Count(LogLevel::Warning, "Plume compile cache find failed: {Error}") == 1);
    CHECK(logs.Count(LogLevel::Warning, "Plume compile cache store failed: {Error}") == 1);

    PlumeMemoryCompileCache tiny(CacheTinyBudget);
    const PlumeCachedCompile small = CacheRun(request, tiny);
    CHECK(small.succeeded);
    CHECK(CacheSameBytes(small.format.View(), fresh.View()));
    CHECK(tiny.EntryCount() == 0);
    CHECK(logs.CountWith(LogLevel::Warning, "Plume compile cache store failed: {Error}",
                         "Error=CapacityExceeded;") == 1);
}

TEST(PlumeCompiler_CacheCorruptEntryRecompiles) {
    // 손상 원소(메시지 byte 읽기 실패·형식이 빈 것과 Error가 어긋남·즉시 상수 구역 손상)는
    // Warning 로그와 새 컴파일이고, 새 결과를 다시 저장해 다음 호출은 적중이다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CacheScene scene;
    const PlumeSystemCompileRequest request = scene.Request({});
    const Array<uint8> fresh = CacheFresh(request);
    Array<uint8> noMessages(TestAllocator());
    REQUIRE(
        static_cast<bool>(WritePlumeCompileMessages({}, scene.env.registry.Names(), noMessages)));
    Array<uint8> badType(TestAllocator());
    REQUIRE(static_cast<bool>(badType.TryAppend(fresh.View())));
    badType[CacheFirstTypeNameAt(fresh.View())] = 'Z';
    const uint8 garbage[] = {1, 2, 3};

    struct Corruption {
        Span<const uint8> format;
        Span<const uint8> messages;
        StringView cause;
    };
    const Corruption corruptions[] = {{fresh.View(), Span<const uint8>(garbage, sizeof(garbage)),
                                       "Cause=the message bytes failed the read check;"},
                                      {Span<const uint8>(), noMessages.View(),
                                       "Cause=the format does not match the error messages;"},
                                      {badType.View(), noMessages.View(),
                                       "Cause=the live constant values could not be applied;"}};
    for (const Corruption& corruption : corruptions) {
        PlumeMemoryCompileCache cache(CacheBudget);
        const PlumeCachedCompile first = CacheRun(request, cache);
        REQUIRE(static_cast<bool>(
            cache.Store(*first.key, CacheEntryOf(corruption.format, corruption.messages))));
        const PlumeCachedCompile repaired = CacheRun(request, cache);
        CHECK(!repaired.hit);
        CHECK(repaired.succeeded);
        CHECK(CacheSameBytes(repaired.format.View(), fresh.View()));
        CHECK(logs.CountWith(LogLevel::Warning, CacheEntryCorrupt, corruption.cause) == 1);
        CHECK(CacheRun(request, cache).hit);
    }
}

TEST(PlumeCompiler_CacheKeyFailure) {
    // 키를 만들지 못하면(재경유 순환 — 의미 해시 CycleDetected) Warning 로그와 캐시 없이
    // 컴파일한다. 해석기 할당 실패는 OutOfMemory다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CacheScene scene;
    ScriptDoc& doc = scene.emitterA.doc;
    const Guid first = doc.AddReroute();
    const Guid second = doc.AddReroute();
    doc.Connect(first, nodegraph::ReroutePinOut, second, nodegraph::ReroutePinIn);
    doc.Connect(second, nodegraph::ReroutePinOut, first, nodegraph::ReroutePinIn);
    // 의미 해시는 재경유가 아닌 노드로 들어가는 간선에서 사슬을 거슬러 오르며 순환을 찾는다.
    const Guid sink = doc.MapSet({{"Particles.Loop", "float"}});
    doc.Connect(second, nodegraph::ReroutePinOut, sink, "Source");
    scene.emitters[0] = scene.emitterA.Entry(0, SystemEmitterA);
    PlumeMemoryCompileCache cache(CacheBudget);
    const PlumeCachedCompile compiled = CacheRun(scene.Request({}), cache);
    CHECK(!compiled.key.HasValue());
    CHECK(!compiled.hit);
    CHECK(cache.EntryCount() == 0);
    CHECK(logs.CountWith(LogLevel::Warning,
                         "Plume compile cache key failed: {Error}; compiling without the cache",
                         "Error=CycleDetected;") == 1);

    CacheScene other;
    other.scripts.outOfMemory = true;
    auto failed = CompilePlumeSystemCached(other.Request({}), cache);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
}

} // namespace rocks::plume_compiler_test
