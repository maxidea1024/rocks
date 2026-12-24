#include "SoundNodeList.h"

#include <Audio/BeatTimeline.h>
#include <SoundGraph/SoundGraphBeatClocks.h>

// BeatClock 노드다(Docs/Design/AudioSystem 3.57.44절 f7e — UE Quartz 시계를 그래프 시간으로). 설정
// ints[0]은 프로그램 시계 이름 번호(−1 = 없음)다. 블록마다 장치 시계 칸 판이 바뀌었으면 시간축
// 사본을 받고, 블록 [m, m + B)의 Beat·Bar 경계에 trigger를 둔다. Beat·Bar는 블록 시작 transport,
// Beat Position은 bar 안 위치 (beat − 1) + 소수다. 시계가 없거나 멈췄거나 믹스 frame을 모르면
// trigger 없음·값 0이다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr int32 NoBeatClock = -1;

enum BeatClockOutput : uint32 {
    OnBeatOutput,
    OnBarOutput,
    BeatOutput,
    BarOutput,
    PositionOutput
};

struct BeatClockState {
    const SoundGraphBeatClocks* clocks = nullptr;
    SoundGraphBeatClockRef ref;
    // 마지막으로 받은 칸 판(0 = 아직 없음)과 그 사본이다.
    uint32 version = 0;
    SoundGraphBeatClockState clock;
};

Result<void> DescribeBeatClock(const SoundNodeSettings& settings,
                               SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] < NoBeatClock) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddOutput("On Beat", SoundPinType::Trigger);
    layout.AddOutput("On Bar", SoundPinType::Trigger);
    layout.AddOutput("Beat", SoundPinType::Int);
    layout.AddOutput("Bar", SoundPinType::Int);
    layout.AddOutput("Beat Position", SoundPinType::Float);
    return Result<void>::Success();
}

usize BeatClockStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(BeatClockState);
}

void InitBeatClock(void* state, const SoundNodeSettings& settings,
                   const SoundNodeEnvironment& environment) noexcept {
    BeatClockState& beat = *ConstructAt<BeatClockState>(state);
    const int32 index = settings.ints[0];
    if (environment.beatClocks != nullptr && index >= 0 &&
        static_cast<uint32>(index) < environment.beatClockCount) {
        beat.clocks = environment.beatClocks;
        beat.ref = environment.beatClockRefs[index];
    }
}

// 블록 [m, m + frames)의 boundary 경계마다 trigger를 둔다.
void AddBoundaries(const audio::BeatTimeline& timeline, audio::BeatQuantization quantization,
                   uint64 blockStart, uint32 frames, TriggerBuffer& out) noexcept {
    // transport 시작부터 매 격자점이다(기본 BarRelative는 bar 안 첫 칸 = bar 시작뿐이다).
    audio::BeatBoundary boundary;
    boundary.quantization = quantization;
    boundary.reference = audio::BeatReference::TransportRelative;
    uint64 from = blockStart;
    for (uint32 guard = 0; guard < frames; ++guard) {
        uint64 frame = 0;
        if (!audio::BeatTimelineNextBoundary(timeline, boundary, from, frame) ||
            frame >= blockStart + frames) {
            return;
        }

        out.Add(static_cast<uint32>(frame - blockStart));
        from = frame + 1;
    }
}

void ExecuteBeatClock(void* state, const SoundNodeContext& context) noexcept {
    BeatClockState& beat = *static_cast<BeatClockState*>(state);
    TriggerBuffer& onBeat = context.TriggerOut(OnBeatOutput);
    TriggerBuffer& onBar = context.TriggerOut(OnBarOutput);
    onBeat.Clear();
    onBar.Clear();
    context.IntOut(BeatOutput) = 0;
    context.IntOut(BarOutput) = 0;
    context.FloatOut(PositionOutput) = 0.0f;
    if (beat.clocks == nullptr || !beat.ref.IsValid()) {
        return;
    }

    // 판이 바뀌었으면 사본을 받는다(못 받으면 앞 사본 — 다음 블록에 다시 본다).
    const uint32 version = beat.clocks->Version(beat.ref.slot);
    if (version != beat.version) {
        uint32 read = 0;
        if (beat.clocks->Read(beat.ref.slot, beat.clock, read)) {
            beat.version = read;
        }
    }

    if (beat.version == 0 || beat.clock.generation != beat.ref.generation || !beat.clock.running ||
        context.mixFrame == NoSoundMixFrame) {
        return;
    }

    const audio::BeatTimeline& timeline = beat.clock.timeline;
    AddBoundaries(timeline, audio::BeatQuantization::Beat, context.mixFrame, context.frames,
                  onBeat);
    AddBoundaries(timeline, audio::BeatQuantization::Bar, context.mixFrame, context.frames, onBar);
    const audio::BeatTransport transport =
        audio::BeatTimelineTransportAt(timeline, context.mixFrame);
    context.IntOut(BeatOutput) = static_cast<int32>(transport.beat);
    context.IntOut(BarOutput) = static_cast<int32>(transport.bars);
    context.FloatOut(PositionOutput) =
        static_cast<float>(transport.beat - 1) + transport.beatFraction;
}

// 시계 테이블과 ref는 새 인스턴스 것을 둔다(같은 이름이라 같은 시계다 — 3.60b절).
void CarryBeatClock(SoundNodeCarry& carry) noexcept {
    BeatClockState& to = carry.To<BeatClockState>();
    const SoundGraphBeatClocks* clocks = to.clocks;
    const SoundGraphBeatClockRef ref = to.ref;
    carry.CopyState();
    to.clocks = clocks;
    to.ref = ref;
}

} // namespace

const SoundNodeType BeatClockNode{"Sound.BeatClock",  1,
                                  &DescribeBeatClock, &BeatClockStateBytes,
                                  &InitBeatClock,     &ExecuteBeatClock,
                                  &CarryBeatClock};

} // namespace rocks::soundgraph::nodes
