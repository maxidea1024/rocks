#pragma once

#include <Audio/BeatClockMath.h>
#include <Base/Compiler.h>
#include <Base/Types.h>

// 박자 시계의 시간축이다(Docs/Design/AudioSystem 3.52.2·3.57.44절 f7e). mix frame 위의 tempo 구간
// (멈춤 = framesPerTick 0)과 박자표 구간을 들고, 그 위에서 tick·transport·다음 경계 frame을
// 해석적으로 구한다. 제어 쪽 BeatScheduler가 시간축을 고치고, SoundGraph BeatClock 노드는 엔진이
// 낸 사본으로 같은 계산을 한다. 순수 값·함수다(할당·스레드와 무관).
//
// 사용 예:
//   BeatTimeline timeline;   // 스케줄러가 채운 사본
//   uint64 frame = 0;
//   BeatBoundary beat;
//   beat.quantization = BeatQuantization::Beat;
//   if (BeatTimelineNextBoundary(timeline, beat, blockStart, frame) && frame < blockEnd) { ... }
namespace rocks::audio {

// 시계 하나의 tempo 구간 상한(지금 구간 + 확정된 미래 tempo 변경)과 박자표 구간 상한이다.
inline constexpr uint32 MaxBeatTimelineSegments = 8;
inline constexpr uint32 MaxBeatTimelineSections = 4;

// tempo 구간이다. framesPerTick 0은 멈춤(hold — 일시정지: tick 고정)이다.
struct BeatTimelineSegment {
    uint64 startFrame = 0;
    double startTicks = 0.0;
    double framesPerTick = 0.0;
    // transport 시작(Start·TransportReset)으로 연 구간이다(그 frame에서 transport 0).
    bool transportStart = false;
    // 구간 시작까지의 실행 frame 누계(초 계산)다.
    uint64 elapsedFrames = 0;
};

// 박자표 구간이다(startFrame부터 info — 기준점 anchorTicks·anchorBar는 그 구간의 첫 bar).
struct BeatTimelineSection {
    uint64 startFrame = 0;
    BeatSignatureInfo info;
    BeatTimeSignature signature;
};

// 시간축이다. 구간은 startFrame 순이다(첫 구간 앞 frame은 첫 구간 값).
struct BeatTimeline {
    BeatTimelineSegment segments[MaxBeatTimelineSegments];
    uint32 segmentCount = 0;
    BeatTimelineSection sections[MaxBeatTimelineSections];
    uint32 sectionCount = 0;
};

// 멈춤 구간 tempo인지다(0 이하·NaN).
ROCKS_AUDIO_API bool IsBeatHold(double framesPerTick) noexcept;

// frame을 포함하는 tempo 구간 번호다(구간이 없으면 0).
ROCKS_AUDIO_API uint32 BeatTimelineSegmentAt(const BeatTimeline& timeline, uint64 frame) noexcept;

// frame에서 효력이 있는 박자표 구간이다(sectionCount ≥ 1이어야 한다).
ROCKS_AUDIO_API const BeatTimelineSection& BeatTimelineSectionAt(const BeatTimeline& timeline,
                                                                 uint64 frame) noexcept;

// frame의 transport tick이다(구간이 없으면 0, 멈춤 구간은 그 시작 tick).
ROCKS_AUDIO_API double BeatTimelineTicksAt(const BeatTimeline& timeline, uint64 frame) noexcept;

// frame까지의 실행 frame 누계다(멈춤 구간은 늘지 않는다).
ROCKS_AUDIO_API uint64 BeatTimelineElapsedAt(const BeatTimeline& timeline, uint64 frame) noexcept;

// frame에서 효력이 있는 tempo(멈춤 구간은 그 앞 실행 구간의 값, 실행 구간이 없으면 fallback)다.
ROCKS_AUDIO_API double BeatTimelineFramesPerTickAt(const BeatTimeline& timeline, uint64 frame,
                                                   double fallback) noexcept;

// fromFrame 이상에서 transport가 ticks에 닿는 frame이다(멈춤 구간은 건너뛴다). 없으면 거짓이다.
ROCKS_AUDIO_API bool BeatTimelineFrameAtTicks(const BeatTimeline& timeline, double ticks,
                                              uint64 fromFrame, uint64& out) noexcept;

// fromFrame 이상의 첫 경계 frame이다. 구간을 넘으면 다음 구간에서 다시 찾고 멈춤 구간은 건너뛴다.
// 박자표 구간 시작은 경계 하나로 세고 남은 multiplier를 새 박자표로 잇는다. transport 재설정
// frame을 넘으면 그 frame에서 transport 0 규칙으로 다시 센다. 첫 구간 앞(미래 시작)이면 그 시작에서
// 찾는다. 시계 실행 여부는 보지 않는다(부르는 쪽이 본다). 없으면 거짓이다.
ROCKS_AUDIO_API bool BeatTimelineNextBoundary(const BeatTimeline& timeline,
                                              const BeatBoundary& boundary, uint64 fromFrame,
                                              uint64& out) noexcept;

// frame의 transport 위치다(박자표 구간이 없으면 1·1).
ROCKS_AUDIO_API BeatTransport BeatTimelineTransportAt(const BeatTimeline& timeline,
                                                      uint64 frame) noexcept;

} // namespace rocks::audio
