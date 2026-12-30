#include <Audio/AudioChunkRelay.h>
#include <Audio/AudioStreamService.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// AU10h1b 청크 전달기 시험이다(Docs/Design/AudioSystem 3.60.4a절): 요청이 서비스 처리 뒤에
// 보이는지, 청크 0이 바로 나오는지, 미리 읽기가 쓰기 시작할 때 사용 pin으로 바뀌는지, 기다리던
// 요청을 버려도 뒤 공급자의 pin이 남지 않는지, 뒤 공급자가 쥐는 수가 칸 수를 넘지 않는지, 디코드
// 서비스가 전달기를 처리하고 뺀 뒤에는 건드리지 않는지 본다. 스레드 시험은 Flush gate로 맞춘다(시간
// 대기 없음).
namespace audio_chunk_relay_tests_file {

using namespace rocks;
using namespace rocks::audio;

namespace {

constexpr uint32 RelayChunks = 16;
constexpr uint32 StressSteps = 20000;

// 뒤 공급자의 상태다(전달기가 공급자를 부순 뒤에도 본다). payload는 청크 번호 한 byte다.
struct ScriptedChunks {
    bool closed[RelayChunks] = {};
    bool failing[RelayChunks] = {};
    bool held[RelayChunks] = {};
    bool prefetched[RelayChunks] = {};
    uint8 bytes[RelayChunks] = {};
    uint32 acquires = 0;
    uint32 prefetches = 0;
    uint32 mostPins = 0;
    // 쥐지 않은 청크를 놓았거나 계약을 어긴 수다.
    uint32 violations = 0;
    AudioChunkUrgency lastUrgency = AudioChunkUrgency::Prepare;

    ScriptedChunks() noexcept {
        for (uint32 index = 0; index < RelayChunks; ++index) {
            bytes[index] = static_cast<uint8>(index);
        }
    }

    uint32 Pins() const noexcept {
        uint32 pins = 0;
        for (uint32 index = 0; index < RelayChunks; ++index) {
            pins += (held[index] ? 1u : 0u) + (prefetched[index] ? 1u : 0u);
        }

        return pins;
    }

    void Track() noexcept {
        mostPins = Pins() > mostPins ? Pins() : mostPins;
    }
};

class ScriptedChunkSource final : public AudioChunkSource {
public:
    explicit ScriptedChunkSource(ScriptedChunks& chunks) noexcept : chunks_(chunks) {
    }

    AudioChunkAcquire TryAcquire(uint32 index, AudioChunkUrgency urgency) noexcept override {
        ++chunks_.acquires;
        chunks_.lastUrgency = urgency;
        chunks_.prefetched[index] = false;
        AudioChunkAcquire got;
        if (chunks_.failing[index]) {
            got.error = ErrorCode::CorruptData;
            return got;
        }

        // 엔진 캐시처럼 기다리는 동안에도 pin을 쥔다.
        chunks_.held[index] = true;
        chunks_.Track();
        got.status = chunks_.closed[index] ? AudioChunkStatus::Pending : AudioChunkStatus::Ready;
        got.payload = chunks_.closed[index] ? Span<const uint8>{}
                                            : Span<const uint8>(&chunks_.bytes[index], 1);
        return got;
    }

    void Release(uint32 index) noexcept override {
        chunks_.violations += chunks_.held[index] ? 0u : 1u;
        chunks_.held[index] = false;
    }

    void Prefetch(uint32 index) noexcept override {
        ++chunks_.prefetches;
        chunks_.violations += chunks_.held[index] ? 1u : 0u;
        chunks_.prefetched[index] = true;
        chunks_.Track();
    }

    void CancelPrefetch(uint32 index) noexcept override {
        chunks_.prefetched[index] = false;
    }

private:
    ScriptedChunks& chunks_;
};

struct RelayFixture {
    // allocator·chunks는 relay보다 오래 산다(선언 순서).
    SystemAllocator allocator;
    ScriptedChunks chunks;
    uint8 first = 0;
    UniquePtr<AudioChunkRelay> relay;

    explicit RelayFixture(platform::RealtimeWakeSignal* wake = nullptr) noexcept {
        auto source = UniquePtr<ScriptedChunkSource>::TryMake(allocator, chunks);
        if (!source) {
            return;
        }

        auto made = UniquePtr<AudioChunkRelay>::TryMake(
            allocator, UniquePtr<AudioChunkSource>(Move(source.Value())), RelayChunks,
            Span<const uint8>(&first, 1), wake);
        if (made) {
            relay = Move(made.Value());
        }
    }

    // index를 청해 바로 받은 상태다. Ready면 payload가 그 청크인지도 본다.
    AudioChunkStatus Ask(uint32 index,
                         AudioChunkUrgency urgency = AudioChunkUrgency::Playback) noexcept {
        const AudioChunkAcquire got = relay->TryAcquire(index, urgency);
        if (got.status == AudioChunkStatus::Ready) {
            CHECK(got.payload.Size() == 1 && got.payload[0] == static_cast<uint8>(index));
        }

        return got.status;
    }
};

// 시험이 중간에 끝나도 전달기가 부서지기 전에 디코드 스레드를 멈추고 전달기를 뺀다.
struct RelayServiceGuard {
    AudioStreamService& service;
    AudioChunkRelay& relay;

    ~RelayServiceGuard() noexcept {
        service.Shutdown();
        service.RemoveRelay(relay);
    }
};

} // namespace

// 요청은 서비스가 처리한 뒤에 Ready다. 청크 0은 뒤 공급자를 거치지 않고, 범위 밖은
// InvalidArgument다.
TEST(Audio_ChunkRelay_RequestAndRelease) {
    RelayFixture fixture;
    REQUIRE(fixture.relay);
    CHECK(fixture.Ask(0) == AudioChunkStatus::Ready);
    CHECK(fixture.relay->TryAcquire(RelayChunks, AudioChunkUrgency::Playback).error ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.relay->HeldSlots() == 0);

    CHECK(fixture.Ask(3, AudioChunkUrgency::Starving) == AudioChunkStatus::Pending);
    CHECK(fixture.chunks.acquires == 0);
    fixture.relay->Service();
    CHECK(fixture.chunks.acquires == 1);
    CHECK(fixture.chunks.lastUrgency == AudioChunkUrgency::Starving);
    CHECK(fixture.Ask(3) == AudioChunkStatus::Ready);
    // 할 일이 없으면 뒤 공급자를 부르지 않는다.
    fixture.relay->Service();
    CHECK(fixture.chunks.acquires == 1);

    // 놓아도 칸은 남아 바로 다시 연다. ReleaseUnused가 돌려준다.
    fixture.relay->Release(3);
    CHECK(fixture.Ask(3) == AudioChunkStatus::Ready);
    fixture.relay->ReleaseUnused();
    CHECK(fixture.relay->HeldSlots() == 1);
    fixture.relay->Release(3);
    fixture.relay->ReleaseUnused();
    fixture.relay->Service();
    CHECK(fixture.relay->HeldSlots() == 0);
    CHECK(fixture.chunks.Pins() == 0 && fixture.chunks.violations == 0);
}

// 미리 읽기는 뒤 공급자의 Prefetch로 가고, 쓰기 시작하면 사용 pin으로 바뀐다. 다음 미리 읽기가 쓰지
// 않는 앞 칸을 놓는다.
TEST(Audio_ChunkRelay_PrefetchConverts) {
    RelayFixture fixture;
    REQUIRE(fixture.relay);
    fixture.relay->Prefetch(1);
    fixture.relay->Service();
    CHECK(fixture.chunks.prefetches == 1 && fixture.chunks.acquires == 0);
    CHECK(fixture.chunks.prefetched[1]);
    CHECK(fixture.Ask(1) == AudioChunkStatus::Pending);
    fixture.relay->Service();
    CHECK(fixture.Ask(1) == AudioChunkStatus::Ready);
    CHECK(!fixture.chunks.prefetched[1] && fixture.chunks.held[1]);

    // 청크 차례 재생: 다음 청크를 얻고 앞 청크를 놓고 그다음을 미리 읽는다.
    for (uint32 index = 2; index + 1 < RelayChunks; ++index) {
        fixture.relay->Prefetch(index);
        fixture.relay->Service();
        CHECK(fixture.Ask(index) == AudioChunkStatus::Pending);
        fixture.relay->Service();
        CHECK(fixture.Ask(index) == AudioChunkStatus::Ready);
        fixture.relay->Release(index - 1);
    }

    fixture.relay->Prefetch(0);
    fixture.relay->Service();
    CHECK(fixture.relay->HeldSlots() == 1);
    CHECK(fixture.chunks.mostPins <= AudioChunkRelay::SlotCount);
    CHECK(fixture.chunks.violations == 0);

    // 쓰지 않은 미리 읽기도 돌려준다.
    fixture.relay->Prefetch(5);
    fixture.relay->Service();
    CHECK(fixture.chunks.prefetched[5]);
    fixture.relay->CancelPrefetch(5);
    fixture.relay->Service();
    CHECK(!fixture.chunks.prefetched[5]);

    // 쓰려고 기다리는 요청과 이미 받은 청크는 미리 읽기 취소로 놓지 않는다.
    fixture.relay->Prefetch(6);
    CHECK(fixture.Ask(6) == AudioChunkStatus::Pending);
    fixture.relay->CancelPrefetch(6);
    fixture.relay->Service();
    fixture.relay->CancelPrefetch(6);
    CHECK(fixture.Ask(6) == AudioChunkStatus::Ready);
}

// 기다리던 요청을 버리면 결과가 온 뒤에도 pin이 남지 않는다. 놓는 중인 같은 청크는 다시 청할 때까지
// Pending이다.
TEST(Audio_ChunkRelay_AbandonedRequest) {
    RelayFixture fixture;
    REQUIRE(fixture.relay);
    fixture.chunks.closed[4] = true;
    CHECK(fixture.Ask(4) == AudioChunkStatus::Pending);
    CHECK(fixture.relay->Service());
    CHECK(fixture.chunks.held[4]);
    // 기다리는 칸이 있으면 바뀐 것이 없어도 다시 묻고, 또 불러 달라고 알린다.
    CHECK(fixture.relay->Service());
    CHECK(fixture.chunks.acquires == 2);

    fixture.relay->ReleaseUnused();
    CHECK(fixture.Ask(4) == AudioChunkStatus::Pending);
    fixture.chunks.closed[4] = false;
    CHECK(!fixture.relay->Service());
    CHECK(fixture.relay->HeldSlots() == 0 && fixture.chunks.Pins() == 0);
    CHECK(fixture.Ask(4) == AudioChunkStatus::Pending);
    fixture.relay->Service();
    CHECK(fixture.Ask(4) == AudioChunkStatus::Ready);
    CHECK(fixture.chunks.violations == 0);
}

// 실패는 뒤 공급자의 오류로 한 번 보이고 칸을 돌려준다. 다시 청하면 다시 읽는다. 기다리다 실패해도
// pin이 남지 않는다.
TEST(Audio_ChunkRelay_Failure) {
    RelayFixture fixture;
    REQUIRE(fixture.relay);
    fixture.chunks.closed[2] = true;
    CHECK(fixture.Ask(2) == AudioChunkStatus::Pending);
    fixture.relay->Service();
    fixture.chunks.failing[2] = true;
    fixture.relay->Service();
    const AudioChunkAcquire got = fixture.relay->TryAcquire(2, AudioChunkUrgency::Playback);
    CHECK(got.status == AudioChunkStatus::Failed && got.error == ErrorCode::CorruptData);
    fixture.relay->Service();
    CHECK(fixture.relay->HeldSlots() == 0 && fixture.chunks.Pins() == 0);

    fixture.chunks.failing[2] = false;
    fixture.chunks.closed[2] = false;
    CHECK(fixture.Ask(2) == AudioChunkStatus::Pending);
    fixture.relay->Service();
    CHECK(fixture.Ask(2) == AudioChunkStatus::Ready);
    CHECK(fixture.chunks.violations == 0);
}

// 칸이 모두 차면 쓰지 않는 칸을 돌려주고, 서비스가 비운 뒤의 물음이 칸을 얻는다. 전달기를 부수면
// 쥔 것을 모두 놓는다.
TEST(Audio_ChunkRelay_FullSlots) {
    RelayFixture fixture;
    REQUIRE(fixture.relay);
    for (uint32 index = 1; index <= AudioChunkRelay::SlotCount; ++index) {
        fixture.chunks.closed[index] = true;
        CHECK(fixture.Ask(index) == AudioChunkStatus::Pending);
    }

    fixture.relay->Service();
    CHECK(fixture.chunks.Pins() == AudioChunkRelay::SlotCount);
    CHECK(fixture.Ask(9) == AudioChunkStatus::Pending);
    fixture.relay->Service();
    CHECK(fixture.chunks.Pins() == 0);
    CHECK(fixture.Ask(9) == AudioChunkStatus::Pending);
    fixture.relay->Service();
    CHECK(fixture.Ask(9) == AudioChunkStatus::Ready);
    CHECK(fixture.chunks.mostPins <= AudioChunkRelay::SlotCount);

    fixture.relay->Prefetch(10);
    fixture.relay->Service();
    CHECK(fixture.chunks.Pins() == 2);
    fixture.relay.Reset();
    CHECK(fixture.chunks.Pins() == 0 && fixture.chunks.violations == 0);
}

// Inline 서비스는 PumpAll마다 전달기를 처리하고, 뺀 전달기는 건드리지 않는다. 같은 전달기를 두 번
// 넣을 수 없다.
TEST(Audio_ChunkRelay_InlineService) {
    RelayFixture fixture;
    REQUIRE(fixture.relay);
    AudioStreamServiceConfig config;
    config.maxStreams = 1;
    config.wideStreams = 0;
    config.mode = AudioStreamServiceMode::Inline;
    auto service = AudioStreamService::TryCreate(fixture.allocator, config);
    REQUIRE(service);
    REQUIRE(service.Value()->AddRelay(*fixture.relay));
    CHECK(service.Value()->AddRelay(*fixture.relay).Error() == ErrorCode::InvalidArgument);
    CHECK(service.Value()->RelayCount() == 1);
    CHECK(fixture.Ask(1) == AudioChunkStatus::Pending);
    service.Value()->PumpAll();
    CHECK(fixture.Ask(1) == AudioChunkStatus::Ready);

    CHECK(fixture.Ask(2) == AudioChunkStatus::Pending);
    service.Value()->RemoveRelay(*fixture.relay);
    CHECK(service.Value()->RelayCount() == 0);
    const uint32 acquires = fixture.chunks.acquires;
    service.Value()->PumpAll();
    CHECK(fixture.chunks.acquires == acquires);
    // 넣지 않은 전달기를 빼도 아무 일이 없다.
    service.Value()->RemoveRelay(*fixture.relay);
}

// 디코드 스레드와 맞물려도 계약이 지켜진다: 얻기·버리기·미리 읽기를 섞은 뒤 모두 놓으면 칸과 뒤
// 공급자의 pin이 남지 않는다.
TEST(Audio_ChunkRelay_DecodeThread) {
    SystemAllocator allocator;
    AudioStreamServiceConfig config;
    config.maxStreams = 1;
    config.wideStreams = 0;
    auto service = AudioStreamService::TryCreate(allocator, config);
    REQUIRE(service);
    RelayFixture fixture(&service.Value()->WakeSignal());
    REQUIRE(fixture.relay);
    const RelayServiceGuard guard{*service.Value(), *fixture.relay};
    REQUIRE(service.Value()->Start());
    REQUIRE(service.Value()->AddRelay(*fixture.relay));

    CHECK(fixture.Ask(7) == AudioChunkStatus::Pending);
    REQUIRE(service.Value()->Flush());
    CHECK(fixture.Ask(7) == AudioChunkStatus::Ready);
    fixture.relay->Release(7);

    uint32 random = 1;
    uint32 open = 0;
    uint32 wrong = 0;
    for (uint32 step = 0; step < StressSteps; ++step) {
        random = random * 1664525u + 1013904223u;
        const uint32 index = 1 + (random >> 16) % (RelayChunks - 1);
        switch ((random >> 8) % 4) {
        case 0:
        case 1: {
            const AudioChunkAcquire got =
                fixture.relay->TryAcquire(index, AudioChunkUrgency::Playback);
            if (got.status == AudioChunkStatus::Ready) {
                wrong += got.payload.Size() == 1 && got.payload[0] == index ? 0u : 1u;
                if (open != 0 && open != index) {
                    fixture.relay->Release(open);
                }

                open = index;
            }

            wrong += got.status == AudioChunkStatus::Failed ? 1u : 0u;
            break;
        }
        case 2:
            fixture.relay->Prefetch(index);
            break;
        default:
            fixture.relay->ReleaseUnused();
            break;
        }
    }

    CHECK(wrong == 0);
    if (open != 0) {
        fixture.relay->Release(open);
    }

    fixture.relay->ReleaseUnused();
    REQUIRE(service.Value()->Flush());
    CHECK(fixture.relay->HeldSlots() == 0);
    service.Value()->RemoveRelay(*fixture.relay);
    // 뺀 뒤에는 디코드 스레드가 요청을 처리하지 않는다.
    const uint32 acquires = fixture.chunks.acquires;
    CHECK(fixture.Ask(8) == AudioChunkStatus::Pending);
    REQUIRE(service.Value()->Flush());
    CHECK(fixture.Ask(8) == AudioChunkStatus::Pending);
    service.Value()->Shutdown();
    CHECK(fixture.chunks.acquires == acquires);
    CHECK(fixture.chunks.Pins() == 0);
    CHECK(fixture.chunks.violations == 0);
    CHECK(fixture.chunks.mostPins <= AudioChunkRelay::SlotCount);
}

} // namespace audio_chunk_relay_tests_file
