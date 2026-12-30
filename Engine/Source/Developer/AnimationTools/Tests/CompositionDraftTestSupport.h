#pragma once

#include <AnimationTools/AnimationCompositionDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 컴포지션 초안 시험의 공용 도우미다(Docs/Design/AnimationComposition 13.13절). 에셋 없이 배열로
// 컴포지션을 만든다. 시간은 모두 float로 정확한 값이라 ==로 비교한다.
namespace rocks::composition_draft_test {

#if ROCKS_WITH_EDITOR_DATA

using Edge = AnimationCompositionSegmentEdge;

// 눈금 한 프레임(초)이다.
inline constexpr double Frame = 1.0 / 32.0;

// 클립 번호(가짜 에셋 id)다.
inline constexpr uint64 Swing = 0xA1;
inline constexpr uint64 Recover = 0xA2;
inline constexpr uint64 Aim = 0xA3;
inline constexpr uint64 Fresh = 0xA4;

inline AnimationCompositionDraftClip MakeClip(uint64 id, double length,
                                              float rateScale = 1.0f) noexcept {
    AnimationCompositionDraftClip clip;
    clip.asset.value = Guid{0, id};
    clip.length = length;
    clip.rateScale = rateScale;
    return clip;
}

inline AnimationCompositionSegment MakeSegment(uint32 clip, float start, float end,
                                               float playRate = 1.0f,
                                               uint32 loopCount = 1) noexcept {
    AnimationCompositionSegment segment;
    segment.clip = clip;
    segment.clipStartTime = start;
    segment.clipEndTime = end;
    segment.playRate = playRate;
    segment.loopCount = loopCount;
    return segment;
}

// 초안의 입력을 갖는다. 기본은 두 트랙이다: Default에 Swing 0–1초와 Recover 1–1.5초, Upper에 Aim
// 0–1초(클립 2초를 두 배로). 섹션은 0초의 Intro 하나다.
struct DraftScene {
    DraftScene() noexcept
        : names(allocator), clips(allocator), tracks(allocator), sections(allocator),
          events(allocator), eventTracks(allocator), curves(allocator) {
        ready = names.Initialize().IsOk() && Build();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    bool AddTrack(StringView slot) noexcept {
        AnimationCompositionSlotTrack track(allocator);
        track.slot = N(slot);
        return tracks.TryPushBack(Move(track)).IsOk();
    }

    bool Build() noexcept {
        return clips.TryPushBack(MakeClip(Swing, 1.0)).IsOk() &&
               clips.TryPushBack(MakeClip(Recover, 0.5)).IsOk() &&
               clips.TryPushBack(MakeClip(Aim, 2.0, 2.0f)).IsOk() && AddTrack("Default") &&
               AddTrack("Upper") &&
               tracks[0].segments.TryPushBack(MakeSegment(0, 0.0f, 1.0f)).IsOk() &&
               tracks[0].segments.TryPushBack(MakeSegment(1, 0.0f, 0.5f)).IsOk() &&
               tracks[1].segments.TryPushBack(MakeSegment(2, 0.0f, 2.0f)).IsOk() &&
               AddSection("Intro", 0.0f);
    }

    bool AddSection(StringView name, float time,
                    AnimationLinkMethod method = AnimationLinkMethod::Absolute,
                    Name slot = {}) noexcept {
        AnimationCompositionSection section;
        section.name = N(name);
        section.startTime = time;
        section.linkMethod = method;
        section.linkSlot = slot;
        return sections.TryPushBack(section).IsOk();
    }

    bool AddEvent(float time, float duration,
                  AnimationLinkMethod method = AnimationLinkMethod::Absolute,
                  Name slot = {}) noexcept {
        ClipEvent event;
        event.name = N("Hit");
        event.time = time;
        event.duration = duration;
        event.linkMethod = method;
        event.linkSlot = slot;
        return events.TryPushBack(Move(event)).IsOk();
    }

    // 0초에 값이 value인 키 하나를 둔다.
    bool AddCurve(StringView name, float value) noexcept {
        ClipCurve curve(allocator);
        curve.name = N(name);
        return curve.curve.TryAddKey(0.0f, value).IsOk() && curves.TryPushBack(Move(curve)).IsOk();
    }

    Result<void> Read(AnimationCompositionDraft& draft) noexcept {
        AnimationCompositionDraftInput input;
        input.clips = clips.View();
        input.slotTracks = tracks.View();
        input.sections = sections.View();
        input.events = events.View();
        input.eventTracks = eventTracks.View();
        input.curves = curves.View();
        input.syncSlot = syncSlot;
        input.timeStretchCurve = timeStretchCurve;
        input.frame = Frame;
        input.defaultSection = N("Default");
        return draft.Read(input);
    }

    SystemAllocator allocator;
    NamePool names;
    Array<AnimationCompositionDraftClip> clips;
    Array<AnimationCompositionSlotTrack> tracks;
    Array<AnimationCompositionSection> sections;
    Array<ClipEvent> events;
    Array<Name> eventTracks;
    Array<ClipCurve> curves;
    Name syncSlot{};
    Name timeStretchCurve{};
    bool ready = false;
};

inline bool Near(double a, double b) noexcept {
    return math::Abs(a - b) <= 1.0e-5;
}

// 번호 목록을 span으로 만든다.
template <usize Count>
Span<const uint32> Indices(const uint32 (&values)[Count]) noexcept {
    return Span<const uint32>(values, Count);
}

// Finish 뒤에 트랙의 세그먼트가 쓰는 클립의 id다. 없으면 0이다.
inline uint64 ClipAt(const AnimationCompositionDraft& draft, uint32 track,
                     uint32 segment) noexcept {
    if (track >= draft.SlotTracks().Size() ||
        segment >= draft.SlotTracks()[track].segments.Size()) {
        return 0;
    }

    const uint32 clip = draft.SlotTracks()[track].segments[segment].clip;
    return clip < draft.Clips().Size() ? draft.Clips()[clip].asset.value.low : 0;
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::composition_draft_test
