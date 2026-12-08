#pragma once

#include <Audio/BeatTimeline.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 그래프 BeatClock 노드가 읽는 장치 시계 표다(Docs/Design/AudioSystem 3.57.44절 f7e). 엔진이 묶음
// 끝마다 시계 칸(산 표지·generation·실행 여부·시간축)을 seqlock으로 내고, 노드는 블록마다 판이
// 바뀌었으면 사본을 받는다. 이름·scene은 인스턴스 생성 때 시계를 찾는 데만 쓴다(제어 쪽).
//
// 사용 예(엔진 — 묶음 끝):
//   SoundGraphBeatClockState state;
//   state.generation = id.generation;
//   state.running = running;
//   state.timeline = timeline;
//   clocks.Publish(slot, scene, epoch, name, state);
//
// 스레드: Publish·Clear·Find는 제어 쪽 하나, Version·Read는 AudioRT(여럿이어도 된다 — 읽기만).
namespace rocks::soundgraph {

// 장치 시계 칸 수(엔진 MaxBeatClocks와 같다 — 엔진이 static_assert)와 이름 byte 상한이다.
inline constexpr uint32 SoundGraphBeatClockSlots = 32;
inline constexpr uint32 SoundGraphBeatClockNameBytes = 64;

// 푼 시계다(칸 번호·시계 generation — generation 0은 없음).
struct SoundGraphBeatClockRef {
    uint32 slot = 0;
    uint32 generation = 0;

    bool IsValid() const noexcept {
        return generation != 0;
    }
};

// 시계 칸 하나의 내용이다(generation 0이면 산 시계가 없다).
struct SoundGraphBeatClockState {
    uint32 generation = 0;
    bool running = false;
    audio::BeatTimeline timeline;
};

class ROCKS_SOUNDGRAPH_API SoundGraphBeatClocks {
public:
    // slot 칸을 낸다(제어 쪽). 내용이 같으면 판을 올리지 않는다. 범위 밖 slot·긴 이름은 무시한다.
    void Publish(uint32 slot, uint32 scene, uint32 sceneEpoch, StringView name,
                 const SoundGraphBeatClockState& state) noexcept;

    // slot 칸을 비운다(제어 쪽 — 시계가 사라졌다).
    void Clear(uint32 slot) noexcept;

    // scene의 이름 시계를 찾는다(제어 쪽 — 없거나 이름이 비면 무효 ref).
    SoundGraphBeatClockRef Find(uint32 scene, uint32 sceneEpoch, StringView name) const noexcept;

    // slot 칸 판이다(AudioRT — 0이면 아직 낸 적 없음, 홀수면 쓰는 중).
    uint32 Version(uint32 slot) const noexcept;

    // slot 칸을 out에 복사하고 그 판을 version에 둔다(AudioRT). 쓰는 중이거나 복사 중 바뀌었으면
    // 거짓이고 out은 그대로다(재시도하지 않는다 — 다음 블록에 다시 본다).
    bool Read(uint32 slot, SoundGraphBeatClockState& out, uint32& version) const noexcept;

private:
    static constexpr usize StateWords =
        (sizeof(SoundGraphBeatClockState) + sizeof(uint64) - 1) / sizeof(uint64);

    struct Cell {
        uint32 version = 0;
        uint64 words[StateWords] = {};
        // 제어 쪽만 쓰고 읽는다(찾기).
        bool live = false;
        uint32 generation = 0;
        uint32 scene = 0;
        uint32 sceneEpoch = 0;
        uint32 nameBytes = 0;
        char name[SoundGraphBeatClockNameBytes] = {};
    };

    void Store(Cell& cell, const uint64* words) noexcept;

    Cell cells_[SoundGraphBeatClockSlots];
};

} // namespace rocks::soundgraph
