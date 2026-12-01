#include "../Private/AudioChunkCache.h"
#include "../Private/AudioEngineSettingsInternal.h"
#include "SoundPayloadTestSupport.h"

#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 청크 캐시 시험이다(Docs/Design/AudioSystem 3.46.4·3.46.8·3.46.9절 AU6b2a — 가짜 gate payload,
// 시간 대기 없음): 얻기·적중·공유(읽기 한 번), urgency 우선순위와 올리기, 상한·LRU 내보내기·초과
// 할당과 회수·미리 읽기 거부, 읽기 실패와 다시 읽기, Read 즉시 실패, Read가 돌아오기 전 완료,
// Cancel 안 callback이 있는 종료, 청크 공급자(청크 0 상주·미리 읽기 pin 바꾸기·소멸 때 pin 놓기).
using namespace rocks;

namespace audio_chunk_cache_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr uint32 Rate = 48000;
// 청크 하나 목표 byte다(PCM16 mono 1024 frame 단위 = 2048 byte — 청크마다 단위 둘).
constexpr uint32 SmallChunkBytes = 4096;
// 청크 여섯 이상이 되는 길이다.
constexpr uint32 Frames = 1024 * 12;

// mono PCM16 플랫폼 데이터(채널 순음)다.
Array<uint8> MakePlatformBytes(Allocator& allocator) noexcept {
    Array<float> samples(allocator);
    Array<uint8> bytes(allocator);
    if (!samples.TryResize(Frames)) {
        platform::Fatal("Chunk cache test signal allocation failed");
    }

    for (uint32 frame = 0; frame < Frames; ++frame) {
        samples[frame] = static_cast<float>(frame % 97) / 200.0f;
    }

    audio::PlanarConstView view;
    view.channelCount = 1;
    view.frameCount = Frames;
    view.channels[0] = samples.Data();
    audio::Pcm16AudioEncoder encoder;
    audio::EncodedAudio encoded(allocator);
    audio::AudioPlatformDataOptions options;
    options.targetChunkBytes = SmallChunkBytes;
    if (!encoder.Encode(view, Rate, audio::DefaultAudioChannelMask(1), {}, encoded) ||
        !audio::WriteAudioPlatformData(encoded, options, bytes)) {
        platform::Fatal("Chunk cache test encode failed");
    }

    return bytes;
}

struct CacheRig {
    explicit CacheRig(uint64 limitBytes = uint64{1} << 20) noexcept
        : platform(MakePlatformBytes(allocator)) {
        data = MakeSidecarData(allocator, platform.View(), payload);
        auto made = AudioChunkCache::TryCreate(allocator, limitBytes, nullptr);
        if (!data || !made) {
            platform::Fatal("Chunk cache test rig failed");
        }

        cache = Move(made.Value());
    }

    ~CacheRig() noexcept {
        if (cache) {
            cache->Shutdown();
        }
    }

    uint32 ChunkBytes(uint32 index) const noexcept {
        return data->View().Chunk(index).payloadBytes;
    }

    // 청크 index의 원본 byte(플랫폼 데이터 payload 영역)다.
    Span<const uint8> Expected(uint32 index) const noexcept {
        const audio::AudioChunkEntry chunk = data->View().Chunk(index);
        return payload->bytes.View().Slice(static_cast<usize>(chunk.payloadOffset),
                                           chunk.payloadBytes);
    }

    SystemAllocator allocator;
    Array<uint8> platform;
    SharedPtr<GatePayload> payload;
    SharedPtr<const SoundStreamData> data;
    SharedPtr<AudioChunkCache> cache;
};

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

} // namespace

// 얻기(3.46.4절): 없으면 읽기 하나(Playback = High) → Pending, 완료 뒤 Poll이 검증된 byte를 준다.
// 다른 재생의 같은 청크는 읽기 없이 적중이고, 기다리는 두 얻기도 읽기 하나를 공유한다.
TEST(EngineAudio_ChunkCacheAcquireAndShare) {
    CacheRig rig;
    REQUIRE(rig.data->View().Header().chunkCount >= 6);
    AudioChunkCache& cache = *rig.cache;
    const SoundStreamData& data = *rig.data;
    audio::AudioChunkAcquire got = cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback);
    CHECK(got.status == audio::AudioChunkStatus::Pending);
    REQUIRE(rig.payload->reads == 1);
    CHECK(rig.payload->priorities[0] == SoundReadPriority::High);
    // 기다리는 두 번째 얻기는 같은 읽기를 쓴다.
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    CHECK(rig.payload->reads == 1);
    rig.payload->CompleteAll();
    got = cache.Poll(data, 1, audio::AudioChunkUrgency::Playback);
    REQUIRE(got.status == audio::AudioChunkStatus::Ready);
    CHECK(SameBytes(got.payload, rig.Expected(1)));
    cache.Release(data, 1);
    cache.Release(data, 1);
    // 적중: 읽기가 늘지 않는다.
    got = cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback);
    CHECK(got.status == audio::AudioChunkStatus::Ready && rig.payload->reads == 1);
    cache.Release(data, 1);
    const AudioChunkCacheStats stats = cache.Stats();
    CHECK(stats.reads == 1 && stats.hits == 1 && stats.entries == 1);
    CHECK(stats.usedBytes == rig.ChunkBytes(1) && stats.overcommitBytes == 0);
    CHECK(rig.payload->pendingDestroyed == 0 && rig.payload->liveRequests == 0);
    // 잘못된 번호: 청크 0(상주)과 청크 수 밖은 InvalidArgument다.
    CHECK(cache.Acquire(rig.data, 0, audio::AudioChunkUrgency::Playback).error ==
          ErrorCode::InvalidArgument);
    CHECK(
        cache.Acquire(rig.data, data.View().Header().chunkCount, audio::AudioChunkUrgency::Playback)
            .error == ErrorCode::InvalidArgument);
}

// 우선순위(3.46.4절 표): 미리 읽기 Normal, Playback High, Starving Critical. 기다리는 동안 더 급한
// 얻기는 SetPriority로 올린다(내리지는 않는다).
TEST(EngineAudio_ChunkCachePriorities) {
    CacheRig rig;
    AudioChunkCache& cache = *rig.cache;
    const SoundStreamData& data = *rig.data;
    CHECK(cache.Prefetch(rig.data, 2, true));
    CHECK(rig.payload->priorities[0] == SoundReadPriority::Normal);
    CHECK(cache.ConvertPrefetch(data, 2, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    CHECK(cache.Poll(data, 2, audio::AudioChunkUrgency::Starving).status ==
          audio::AudioChunkStatus::Pending);
    CHECK(cache.Poll(data, 2, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    REQUIRE(rig.payload->raised.Size() == 2);
    CHECK(rig.payload->raised[0] == SoundReadPriority::High &&
          rig.payload->raised[1] == SoundReadPriority::Critical);
    CHECK(cache.Acquire(rig.data, 3, audio::AudioChunkUrgency::Starving).status ==
          audio::AudioChunkStatus::Pending);
    CHECK(rig.payload->priorities[1] == SoundReadPriority::Critical);
    rig.payload->CompleteAll();
    cache.Release(data, 2);
    cache.Release(data, 3);
}

// 상한(3.46.4절): pin 없는 Ready는 LRU 순으로 내보낸다. 모두 pin이면 재생 얻기는 상한을 넘어
// 할당하고(초과 byte), 미리 읽기는 거부한다(denials). pin을 놓으면 상한 밑으로 다시 내보낸다.
TEST(EngineAudio_ChunkCacheLimitAndOvercommit) {
    // 청크 둘 크기의 상한이다.
    CacheRig sizing;
    const uint64 limit = uint64{sizing.ChunkBytes(1)} * 2;
    CacheRig rig(limit);
    AudioChunkCache& cache = *rig.cache;
    const SoundStreamData& data = *rig.data;
    for (uint32 index = 1; index <= 3; ++index) {
        (void)cache.Acquire(rig.data, index, audio::AudioChunkUrgency::Playback);
        rig.payload->CompleteAll();
        cache.Release(data, index);
    }

    AudioChunkCacheStats stats = cache.Stats();
    CHECK(stats.usedBytes <= limit && stats.evictions == 1 && stats.entries == 2);
    // 1이 가장 오래돼 내보내졌고 3은 남아 있다 — 3은 읽기 없이 적중이다.
    const uint32 readsBefore = rig.payload->reads;
    (void)cache.Acquire(rig.data, 3, audio::AudioChunkUrgency::Playback);
    CHECK(rig.payload->reads == readsBefore);
    cache.Release(data, 3);

    // 모두 pin: 2·3을 쥐고 4를 얻으면 상한을 넘는다.
    CHECK(cache.Acquire(rig.data, 2, audio::AudioChunkUrgency::Playback).status !=
          audio::AudioChunkStatus::Failed);
    CHECK(cache.Acquire(rig.data, 3, audio::AudioChunkUrgency::Playback).status !=
          audio::AudioChunkStatus::Failed);
    CHECK(cache.Acquire(rig.data, 4, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    stats = cache.Stats();
    CHECK(stats.overcommitBytes > 0 && stats.usedBytes > limit);
    // 미리 읽기는 넘지 않는다.
    CHECK(!cache.Prefetch(rig.data, 5, true));
    CHECK(cache.Stats().denials == 1);
    rig.payload->CompleteAll();
    cache.Release(data, 2);
    cache.Release(data, 3);
    cache.Release(data, 4);
    stats = cache.Stats();
    CHECK(stats.overcommitBytes == 0 && stats.usedBytes <= limit);
    CHECK(rig.payload->pendingDestroyed == 0);
}

// 읽기 실패(3.46.4절): 기다리던 얻기는 Failed(그 오류)를 보고 readFailures가 오른다. pin을 놓으면
// 항목이 지워지고 다음 얻기는 다시 읽는다. Read 즉시 실패는 pin 없는 Failed이고 항목이 남지 않는다.
TEST(EngineAudio_ChunkCacheReadFailures) {
    CacheRig rig;
    AudioChunkCache& cache = *rig.cache;
    const SoundStreamData& data = *rig.data;
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    rig.payload->CompleteAll(ErrorCode::CorruptData);
    audio::AudioChunkAcquire got = cache.Poll(data, 1, audio::AudioChunkUrgency::Playback);
    CHECK(got.status == audio::AudioChunkStatus::Failed && got.error == ErrorCode::CorruptData);
    CHECK(cache.Stats().readFailures == 1 && cache.Stats().entries == 1);
    cache.Release(data, 1);
    CHECK(cache.Stats().entries == 0 && cache.Stats().usedBytes == 0);
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    CHECK(rig.payload->reads == 2);
    rig.payload->CompleteAll();
    cache.Release(data, 1);

    rig.payload->failRead = ErrorCode::ShuttingDown;
    got = cache.Acquire(rig.data, 2, audio::AudioChunkUrgency::Playback);
    CHECK(got.status == audio::AudioChunkStatus::Failed && got.error == ErrorCode::ShuttingDown);
    CHECK(cache.Stats().entries == 1 && cache.Stats().usedBytes == rig.ChunkBytes(1));
    rig.payload->failRead = ErrorCode::None;
}

// Read가 돌아오기 전 완료(3.46.3절 계약): 얻기가 곧바로 Ready이고 손잡이는 한 번 놓인다.
TEST(EngineAudio_ChunkCacheInlineCompletion) {
    CacheRig rig;
    AudioChunkCache& cache = *rig.cache;
    const SoundStreamData& data = *rig.data;
    rig.payload->completeInline = true;
    const audio::AudioChunkAcquire got =
        cache.Acquire(rig.data, 2, audio::AudioChunkUrgency::Playback);
    REQUIRE(got.status == audio::AudioChunkStatus::Ready);
    CHECK(SameBytes(got.payload, rig.Expected(2)));
    CHECK(rig.payload->liveRequests == 0 && rig.payload->pendingDestroyed == 0);
    cache.Release(data, 2);
    CHECK(cache.Prefetch(rig.data, 3, true));
    CHECK(cache.ConvertPrefetch(data, 3, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Ready);
    cache.Release(data, 3);
}

// 종료(3.46.6절 5단계): Loading 항목은 Cancel(그 자리 callback)로 회수되고, 버퍼·payload 참조를
// 모두 놓는다. 종료 뒤 얻기·미리 읽기는 ShuttingDown·거짓이다.
TEST(EngineAudio_ChunkCacheShutdownCancels) {
    CacheRig rig;
    AudioChunkCache& cache = *rig.cache;
    (void)cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback);
    (void)cache.Prefetch(rig.data, 2, false);
    (void)cache.Acquire(rig.data, 3, audio::AudioChunkUrgency::Playback);
    rig.payload->CompleteAt(rig.data->View().Chunk(3).payloadOffset);
    const auto useCount = rig.payload.UseCount();
    cache.Shutdown();
    CHECK(rig.payload->cancels == 2 && rig.payload->liveRequests == 0);
    CHECK(rig.payload->pendingDestroyed == 0);
    // 캐시 항목 셋이 쥐던 참조가 풀렸다.
    CHECK(rig.payload.UseCount() == useCount - 3);
    CHECK(cache.Stats().entries == 0 && cache.Stats().usedBytes == 0);
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).error ==
          ErrorCode::ShuttingDown);
    CHECK(!cache.Prefetch(rig.data, 4, true));
}

// 청크 공급자(3.46.4절): 청크 0은 IO 없이 상주 byte다. 미리 읽기 pin을 쥔 청크를 얻으면 사용
// pin으로 바뀌고(읽기 한 번), 작업마다 미리 읽기는 하나다. 소멸이 남은 pin을 모두 놓는다(Ready는
// 남는다).
TEST(EngineAudio_CachedChunkSourcePins) {
    CacheRig rig;
    const SoundStreamData& data = *rig.data;
    {
        CachedAudioChunkSource source(rig.cache, rig.data);
        const audio::AudioChunkAcquire first =
            source.TryAcquire(0, audio::AudioChunkUrgency::Playback);
        CHECK(first.status == audio::AudioChunkStatus::Ready &&
              SameBytes(first.payload, data.Chunk0()) && rig.payload->reads == 0);
        source.Prefetch(1);
        source.Prefetch(2);
        // 앞 미리 읽기 pin은 놓였다(읽기는 둘).
        CHECK(rig.payload->reads == 2);
        CHECK(source.TryAcquire(2, audio::AudioChunkUrgency::Playback).status ==
              audio::AudioChunkStatus::Pending);
        rig.payload->CompleteAll();
        CHECK(source.TryAcquire(2, audio::AudioChunkUrgency::Playback).status ==
              audio::AudioChunkStatus::Ready);
        CHECK(rig.payload->reads == 2);
        // 기다리는 청크를 쥔 채 소멸한다.
        CHECK(source.TryAcquire(3, audio::AudioChunkUrgency::Playback).status ==
              audio::AudioChunkStatus::Pending);
        rig.payload->CompleteAll();
    }

    // pin이 모두 풀렸고 Ready 항목은 캐시에 남는다(LRU 내보내기 대상).
    const AudioChunkCacheStats stats = rig.cache->Stats();
    CHECK(stats.entries == 3);
    CHECK(rig.payload->pendingDestroyed == 0 && rig.payload->liveRequests == 0);
}

// Retain(3.46.10절): 고정은 Normal 우선순위로 읽고, 고정한 청크는 상한 압박에도 남는다(다시 얻으면
// 읽기 없이 적중). 토큰을 놓으면 내보낼 수 있다. 고정은 상한을 넘어 할당한다. 즉시·나중 실패는 그
// error이거나 항목을 지워 고정이 남지 않는다.
TEST(EngineAudio_ChunkCacheRetain) {
    uint64 limit = 0;
    {
        CacheRig sizing;
        limit = uint64{sizing.ChunkBytes(1)} + sizing.ChunkBytes(2);
    }

    CacheRig rig(limit);
    AudioChunkCache& cache = *rig.cache;
    rig.payload->completeInline = true;
    const uint32 chunks = rig.data->View().Header().chunkCount;
    REQUIRE(chunks > 5);
    auto token = cache.Retain(rig.data, 1);
    REQUIRE(token);
    CHECK(cache.Stats().retainedEntries == 1 && rig.payload->reads == 1);
    CHECK(rig.payload->priorities[0] == SoundReadPriority::Normal);
    const auto press = [&]() noexcept {
        for (uint32 index = 2; index < chunks; ++index) {
            CHECK(cache.Acquire(rig.data, index, audio::AudioChunkUrgency::Playback).status ==
                  audio::AudioChunkStatus::Ready);
            cache.Release(*rig.data, index);
        }
    };
    press();
    CHECK(cache.Stats().evictions > 0);
    uint32 reads = rig.payload->reads;
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Ready);
    cache.Release(*rig.data, 1);
    CHECK(rig.payload->reads == reads);
    // 같은 청크를 두 번 고정하면 둘 다 놓아야 풀린다.
    auto second = cache.Retain(rig.data, 1);
    REQUIRE(second);
    CHECK(rig.payload->reads == reads && cache.Stats().retainedEntries == 1);
    token.Value() = SharedPtr<SoundStreamRetention>{};
    CHECK(cache.Stats().retainedEntries == 1);
    second.Value() = SharedPtr<SoundStreamRetention>{};
    CHECK(cache.Stats().retainedEntries == 0);
    press();
    reads = rig.payload->reads;
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Ready);
    cache.Release(*rig.data, 1);
    CHECK(rig.payload->reads == reads + 1);

    // 고정은 상한을 넘어 할당한다(재생과 같다).
    {
        CacheRig tiny(1);
        tiny.payload->completeInline = true;
        auto held = tiny.cache->Retain(tiny.data, 1);
        REQUIRE(held);
        CHECK(tiny.cache->Stats().overcommitBytes > 0 && tiny.cache->Stats().denials == 0);
    }

    // 즉시 실패는 그 error이고 항목이 없다. 나중 실패(완료 CorruptData)는 pin이 없어 항목을 지운다
    // — 토큰 소멸은 아무 일도 하지 않는다.
    {
        CacheRig failing;
        failing.payload->failRead = ErrorCode::CorruptData;
        CHECK(failing.cache->Retain(failing.data, 1).Error() == ErrorCode::CorruptData);
        CHECK(failing.cache->Stats().entries == 0 && failing.cache->Stats().retainedEntries == 0);
        failing.payload->failRead = ErrorCode::None;
        auto late = failing.cache->Retain(failing.data, 2);
        REQUIRE(late);
        failing.payload->CompleteAll(ErrorCode::CorruptData);
        CHECK(failing.cache->Stats().entries == 0 && failing.cache->Stats().retainedEntries == 0);
        CHECK(failing.cache->Stats().readFailures == 2);
        // 같은 키를 다시 고정하면 새 항목이다. 옛 토큰의 소멸은 새 항목의 고정을 내리지 않는다
        // (생성 번호 — 3.46.10절).
        auto again = failing.cache->Retain(failing.data, 2);
        REQUIRE(again);
        CHECK(failing.cache->Stats().retainedEntries == 1);
        late.Value() = SharedPtr<SoundStreamRetention>{};
        CHECK(failing.cache->Stats().retainedEntries == 1);
        again.Value() = SharedPtr<SoundStreamRetention>{};
        CHECK(failing.cache->Stats().retainedEntries == 0);
    }

    // 범위 밖·null·청크 0은 InvalidArgument다.
    CHECK(cache.Retain(rig.data, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Retain(rig.data, chunks).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Retain(SharedPtr<const SoundStreamData>{}, 1).Error() ==
          ErrorCode::InvalidArgument);
}

// 종료 뒤 토큰(3.46.10절): Shutdown이 고정을 모두 풀고, 그 뒤 Retain은 ShuttingDown이다. 토큰은
// 캐시 객체를 쥐어 캐시 참조를 모두 놓아도 살아 있고, 토큰 소멸은 아무 일도 하지 않은 채 캐시를
// 놓는다.
TEST(EngineAudio_ChunkCacheRetainAfterShutdown) {
    CacheRig rig;
    rig.payload->completeInline = true;
    auto token = rig.cache->Retain(rig.data, 1);
    REQUIRE(token);
    WeakPtr<AudioChunkCache> watch(rig.cache);
    rig.cache->Shutdown();
    CHECK(rig.cache->Stats().retainedEntries == 0 && rig.cache->Stats().entries == 0);
    CHECK(rig.cache->Retain(rig.data, 2).Error() == ErrorCode::ShuttingDown);
    rig.cache = SharedPtr<AudioChunkCache>{};
    CHECK(!watch.IsExpired());
    token.Value() = SharedPtr<SoundStreamRetention>{};
    CHECK(watch.IsExpired());
}

// Trim(3.46.10절): 데이터가 살아 있으면 지우지 않는다. 데이터를 놓으면 pin·고정·IO가 없는 Ready만
// 지우고(trimmed) 가짜 payload 참조가 그만큼 준다. 읽는 중·고정 항목은 끝나거나 풀린 뒤 지운다.
TEST(EngineAudio_ChunkCacheTrim) {
    CacheRig rig;
    AudioChunkCache& cache = *rig.cache;
    rig.payload->completeInline = true;
    for (uint32 index = 1; index <= 2; ++index) {
        CHECK(cache.Acquire(rig.data, index, audio::AudioChunkUrgency::Playback).status ==
              audio::AudioChunkStatus::Ready);
        cache.Release(*rig.data, index);
    }

    cache.Trim();
    CHECK(cache.Stats().entries == 2 && cache.Stats().trimmed == 0);
    auto token = cache.Retain(rig.data, 3);
    REQUIRE(token);
    rig.payload->completeInline = false;
    (void)cache.Prefetch(rig.data, 4, false);
    rig.data = SharedPtr<const SoundStreamData>{};
    cache.Trim();
    CHECK(cache.Stats().trimmed == 2 && cache.Stats().entries == 2);
    // 남은 참조는 시험 것 하나와 항목 둘이다.
    CHECK(rig.payload.UseCount() == 1 + cache.Stats().entries);
    rig.payload->CompleteAll();
    cache.Trim();
    CHECK(cache.Stats().trimmed == 3 && cache.Stats().entries == 1);
    token.Value() = SharedPtr<SoundStreamRetention>{};
    cache.Trim();
    CHECK(cache.Stats().trimmed == 4 && cache.Stats().entries == 0);
    CHECK(rig.payload.UseCount() == 1 && cache.Stats().usedBytes == 0);
}

// Boot 상한 검사(3.46.4절): 설정 KB가 재생마다 청크 둘을 두지 못하면 maxStreams × 2 × 목표 청크
// byte로 오른다. 넉넉하면 그대로이고 음수는 0으로 본다.
TEST(EngineAudio_ChunkCacheLimitBytes) {
    constexpr uint32 Streams = 32;
    const uint64 minimum = uint64{Streams} * ChunksPerStream * audio::AudioTargetChunkBytes;
    bool raised = false;
    CHECK(ChunkCacheLimitBytes(1024, Streams, raised) == minimum && raised);
    CHECK(ChunkCacheLimitBytes(-5, Streams, raised) == minimum && raised);
    CHECK(ChunkCacheLimitBytes(DefaultStreamCacheKilobytes, Streams, raised) ==
              uint64{DefaultStreamCacheKilobytes} * BytesPerKilobyte &&
          !raised);
    const int32 exact = static_cast<int32>(minimum / BytesPerKilobyte);
    CHECK(ChunkCacheLimitBytes(exact, Streams, raised) == minimum && !raised);
}

namespace {

class ThreadedPayload;

// 완료 스레드 payload의 읽기 손잡이다.
class ThreadedRequest final : public SoundPayloadRequest {
public:
    ThreadedRequest(ThreadedPayload& owner, uint32 id) noexcept : owner_(owner), id_(id) {
    }

    ~ThreadedRequest() override;

    SoundReadState State() const noexcept override;
    void Cancel() noexcept override;
    void SetPriority(SoundReadPriority priority) noexcept override;

private:
    ThreadedPayload& owner_;
    uint32 id_ = 0;
};

// 완료를 다른 스레드(완료 스레드)가 내는 가짜 payload다(실제 BulkReadHandle처럼 Cancel은 표시만
// 하고 callback은 나중에 완료 스레드에서 온다). 시간 대기 없이 조건 변수로만 기다린다.
// cancelledOnly면 취소된 읽기만 끝낸다(종료 대기 시험).
class ThreadedPayload final : public SoundStreamedPayload {
public:
    // 시험 하나가 내는 읽기 수 상한이다(상태 배열을 미리 잡아 재할당이 없다).
    static constexpr uint32 MaxReads = 8192;

    explicit ThreadedPayload(Allocator& allocator) noexcept
        : bytes(allocator), pending_(allocator), states_(allocator) {
        if (!pending_.TryReserve(MaxReads) || !states_.TryResize(MaxReads)) {
            platform::Fatal("Threaded payload test allocation failed");
        }
    }

    uint64 Bytes() const noexcept override {
        return bytes.Size();
    }

    Result<SoundPayloadRead> Read(uint64 offset, Span<uint8> destination,
                                  SoundReadPriority priority, SoundReadCallback callback,
                                  void* context) noexcept override {
        (void)priority;
        using Started = Result<SoundPayloadRead>;
        if (callback == nullptr || offset + destination.Size() > bytes.Size()) {
            return Started::Failure(ErrorCode::InvalidArgument);
        }

        platform::LockGuard lock(mutex_);
        if (reads_ == MaxReads) {
            return Started::Failure(ErrorCode::CapacityExceeded);
        }

        const uint32 id = reads_;
        auto request = UniquePtr<ThreadedRequest>::TryMake(bytes.GetAllocator(), *this, id);
        if (!request || !pending_.TryPushBack(Entry{id, offset, destination, callback, context})) {
            return Started::Failure(ErrorCode::OutOfMemory);
        }

        ++reads_;
        ++live_;
        states_[id] = SoundReadState::Pending;
        changed_.NotifyAll();
        return Started::Success(SoundPayloadRead(Move(request.Value())));
    }

    // 완료 스레드 몸체다: 끝낼 읽기를 하나씩 꺼내 잠금 밖에서 byte를 채우고 callback을 부른다.
    void RunCompleter() noexcept {
        while (true) {
            Entry entry;
            ErrorCode error = ErrorCode::None;
            {
                platform::LockGuard lock(mutex_);
                usize index = 0;
                while (!FindCompletable(index)) {
                    if (stop_) {
                        return;
                    }

                    (void)changed_.Wait(mutex_);
                }

                entry = pending_[index];
                (void)pending_.TryRemoveAt(index);
                error = cancelled_[entry.id] ? ErrorCode::Cancelled : ErrorCode::None;
            }

            if (error == ErrorCode::None) {
                memcpy(entry.destination.Data(), bytes.Data() + entry.offset,
                       entry.destination.Size());
            }

            {
                platform::LockGuard lock(mutex_);
                states_[entry.id] =
                    error == ErrorCode::None ? SoundReadState::Done : SoundReadState::Cancelled;
            }

            entry.callback(entry.context, error);
        }
    }

    void Stop() noexcept {
        {
            platform::LockGuard lock(mutex_);
            stop_ = true;
        }

        changed_.NotifyAll();
    }

    void MarkCancelled(uint32 id) noexcept {
        {
            platform::LockGuard lock(mutex_);
            cancelled_[id] = true;
            ++cancels_;
        }

        changed_.NotifyAll();
    }

    void Raised() noexcept {
        platform::LockGuard lock(mutex_);
        ++raises_;
    }

    SoundReadState StateOf(uint32 id) noexcept {
        platform::LockGuard lock(mutex_);
        return states_[id];
    }

    void Destroyed(uint32 id) noexcept {
        platform::LockGuard lock(mutex_);
        if (states_[id] == SoundReadState::Pending) {
            ++pendingDestroyed_;
        }

        --live_;
    }

    struct Counts {
        uint32 reads = 0;
        uint32 cancels = 0;
        uint32 raises = 0;
        uint32 live = 0;
        uint32 pendingDestroyed = 0;
    };

    Counts Snapshot() noexcept {
        platform::LockGuard lock(mutex_);
        return Counts{reads_, cancels_, raises_, live_, pendingDestroyed_};
    }

    Array<uint8> bytes;
    // 참이면 취소된 읽기만 끝낸다(Start 전에 정한다).
    bool cancelledOnly = false;

private:
    struct Entry {
        uint32 id = 0;
        uint64 offset = 0;
        Span<uint8> destination{};
        SoundReadCallback callback = nullptr;
        void* context = nullptr;
    };

    bool FindCompletable(usize& index) const noexcept {
        for (index = 0; index < pending_.Size(); ++index) {
            if (!cancelledOnly || cancelled_[pending_[index].id]) {
                return true;
            }
        }

        return false;
    }

    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Array<Entry> pending_;
    Array<SoundReadState> states_;
    bool cancelled_[MaxReads] = {};
    uint32 reads_ = 0;
    uint32 cancels_ = 0;
    uint32 raises_ = 0;
    uint32 live_ = 0;
    uint32 pendingDestroyed_ = 0;
    bool stop_ = false;
};

ThreadedRequest::~ThreadedRequest() {
    owner_.Destroyed(id_);
}

SoundReadState ThreadedRequest::State() const noexcept {
    return owner_.StateOf(id_);
}

void ThreadedRequest::Cancel() noexcept {
    owner_.MarkCancelled(id_);
}

void ThreadedRequest::SetPriority(SoundReadPriority priority) noexcept {
    (void)priority;
    owner_.Raised();
}

// 완료 스레드를 둔 캐시 준비다. 소멸 순서: 캐시 Shutdown → 완료 스레드 정지·Join.
struct ThreadedRig {
    explicit ThreadedRig(uint64 limitBytes, bool cancelledOnly) noexcept
        : platform(MakePlatformBytes(allocator)) {
        data = MakeSidecarData(allocator, platform.View(), payload);
        auto made = AudioChunkCache::TryCreate(allocator, limitBytes, nullptr);
        if (!data || !made) {
            platform::Fatal("Threaded chunk cache test rig failed");
        }

        cache = Move(made.Value());
        payload->cancelledOnly = cancelledOnly;
        auto entry = [](void* context) noexcept {
            static_cast<ThreadedPayload*>(context)->RunCompleter();
        };
        REQUIRE(completer.Start(entry, payload.Get()) == platform::ThreadStatus::Success);
    }

    // 캐시를 내리고 완료 스레드를 멈춘다(두 번 불러도 된다).
    void Finish() noexcept {
        if (finished) {
            return;
        }

        finished = true;
        cache->Shutdown();
        payload->Stop();
        REQUIRE(completer.Join() == platform::ThreadStatus::Success);
    }

    ~ThreadedRig() noexcept {
        Finish();
    }

    Span<const uint8> Expected(uint32 index) const noexcept {
        const audio::AudioChunkEntry chunk = data->View().Chunk(index);
        return payload->bytes.View().Slice(static_cast<usize>(chunk.payloadOffset),
                                           chunk.payloadBytes);
    }

    SystemAllocator allocator;
    Array<uint8> platform;
    SharedPtr<ThreadedPayload> payload;
    SharedPtr<const SoundStreamData> data;
    SharedPtr<AudioChunkCache> cache;
    platform::Thread completer;
    bool finished = false;
};

} // namespace

// 종료 대기(3.46.6절 — 실제 BulkReadHandle처럼 Cancel이 callback을 미룬다): 진행 읽기를 Cancel한 뒤
// Shutdown이 조건 변수로 기다리고, 완료 스레드가 낸 Cancelled callback으로 깨어난다. 끝나면 손잡이·
// 항목이 없고 취소는 읽기 실패로 세지 않는다.
TEST(EngineAudio_ChunkCacheShutdownWaitsForWorker) {
    ThreadedRig rig(uint64{1} << 20, true);
    AudioChunkCache& cache = *rig.cache;
    CHECK(cache.Acquire(rig.data, 1, audio::AudioChunkUrgency::Playback).status ==
          audio::AudioChunkStatus::Pending);
    (void)cache.Prefetch(rig.data, 2, false);
    rig.Finish();
    const ThreadedPayload::Counts counts = rig.payload->Snapshot();
    CHECK(counts.reads == 2 && counts.cancels == 2);
    CHECK(counts.live == 0 && counts.pendingDestroyed == 0);
    const AudioChunkCacheStats stats = cache.Stats();
    CHECK(stats.entries == 0 && stats.usedBytes == 0 && stats.readFailures == 0);
}

// 다중 스레드(3.46.4절): 완료 스레드가 읽기를 끝내는 동안 시험 스레드가 얻기·Poll(굶음 올리기)·미리
// 읽기·놓기를 겹쳐 돈다(상한이 작아 내보내기·초과 할당이 계속 일어난다). 모든 Ready byte가 원본과
// 같고, pin을 모두 놓으면 사용 byte가 상한 밑이며, 끝나면 손잡이가 남지 않는다.
TEST(EngineAudio_ChunkCacheConcurrentCompletion) {
    constexpr uint32 Rounds = 40;
    SystemAllocator sizing;
    const Array<uint8> sizingBytes = MakePlatformBytes(sizing);
    auto sizingView = audio::AudioPlatformDataView::Parse(sizingBytes.View());
    REQUIRE(sizingView);
    // 청크 셋 크기 상한이다(얻기 + 미리 읽기 + 직전 청크가 서로 내보낸다).
    const uint64 limit = uint64{sizingView.Value().Chunk(1).payloadBytes} * 3;
    ThreadedRig rig(limit, false);
    AudioChunkCache& cache = *rig.cache;
    const SoundStreamData& data = *rig.data;
    const uint32 chunks = data.View().Header().chunkCount;
    REQUIRE(chunks > 3);
    bool same = true;
    uint32 failures = 0;
    for (uint32 round = 0; round < Rounds; ++round) {
        for (uint32 index = 1; index < chunks; ++index) {
            const uint32 next = index + 1 < chunks ? index + 1 : 1;
            const bool prefetched = cache.Prefetch(rig.data, next, true);
            audio::AudioChunkAcquire got =
                cache.Acquire(rig.data, index, audio::AudioChunkUrgency::Playback);
            // 완료 스레드가 끝낼 때까지 상태만 본다(시간 대기 없이 상태로 끝난다).
            while (got.status == audio::AudioChunkStatus::Pending) {
                got = cache.Poll(data, index, audio::AudioChunkUrgency::Starving);
            }

            if (got.status == audio::AudioChunkStatus::Ready) {
                same = same && SameBytes(got.payload, rig.Expected(index));
                cache.Release(data, index);
            } else {
                ++failures;
            }

            if (prefetched) {
                cache.ReleasePrefetch(data, next);
            }
        }
    }

    CHECK(same && failures == 0);
    const AudioChunkCacheStats stats = cache.Stats();
    CHECK(stats.readFailures == 0 && stats.usedBytes <= limit && stats.overcommitBytes == 0);
    rig.Finish();
    const ThreadedPayload::Counts counts = rig.payload->Snapshot();
    CHECK(counts.reads == stats.reads);
    CHECK(counts.live == 0 && counts.pendingDestroyed == 0);
}

} // namespace audio_chunk_cache_tests_file
