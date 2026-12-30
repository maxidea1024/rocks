#pragma once

#include "CompositionClipTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/MathTestSupport.h>

#include <Base/InitializerList.h>

// 컴포지션 재생기 시험이 함께 쓰는 준비 코드다.
namespace rocks::test::composition_player_fixture {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

using Phase = AnimationCompositionEventPhase;
using Kind = AnimationCompositionNoticeKind;
using BlendPhase = AnimationCompositionBlendPhase;
using MutableData = SharedPtr<AnimationCompositionData>;

inline constexpr float Tolerance = 1.0e-4f;
inline constexpr float BlendTime = 0.25f;
inline constexpr uint64 Seed = 7;

struct SeenEvent {
    uint64 handle = 0;
    Phase phase = Phase::Triggered;
    float time = 0.0f;
    bool immediate = false;
    // EventsAre는 비교하지 않는다.
    bool reachedEnd = false;
};

struct SeenNotice {
    uint64 handle = 0;
    Kind kind = Kind::Ended;
    Name section{};
    bool interrupted = false;
};

// 클립 없는 컴포지션을 재생한다. 섹션은 A [0, 1) → B [1, 2], 블렌드는 앞뒤 모두 0.25초 Linear다.
struct PlayerFixture {
    PlayerFixture() noexcept
        : names(allocator), player(allocator), random(Seed), events(allocator), notices(allocator) {
        auto made = SharedPtr<AnimationCompositionBinding>::TryMake(allocator, allocator);
        if (made) {
            binding = made.Value();
        }

        ready = binding && names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddSection(AnimationCompositionData& data, StringView name, float start,
                    StringView next) noexcept {
        AnimationCompositionSection section;
        section.name = N(name);
        section.startTime = start;
        section.nextSection = next.IsEmpty() ? Name{} : N(next);
        return data.sections.TryPushBack(section).IsOk();
    }

    static bool AddEvent(AnimationCompositionData& data, float time, float duration,
                         bool immediate) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        event.immediate = immediate;
        return data.events.TryPushBack(Move(event)).IsOk();
    }

    // 섹션이 없는 자료다. 실패하면 비어 있다.
    MutableData MakeEmpty(StringView group, float length) noexcept {
        auto made = MutableData::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        AnimationCompositionData& data = *made.Value();
        data.slotGroup = N(group);
        data.length = length;
        data.blendIn.time = BlendTime;
        data.blendIn.easing = BlendEasing::Linear;
        data.blendOut.time = BlendTime;
        data.blendOut.easing = BlendEasing::Linear;
        return Move(made.Value());
    }

    MutableData Make(StringView group) noexcept {
        MutableData data = MakeEmpty(group, 2.0f);
        const bool filled =
            data && AddSection(*data, "A", 0.0f, "B") && AddSection(*data, "B", 1.0f, "");
        return filled ? data : MutableData{};
    }

    // 트랙 하나에 클립 하나를 loops번 이어 놓는다. 클립은 [0, clipEnd]만 쓴다. 이벤트는 아직 없다.
    bool AddClipTrack(AnimationCompositionData& data, float clipLength, float clipEnd,
                      uint32 loops) noexcept {
        AnimationCompositionPlacedSegment segment;
        segment.clip = static_cast<uint32>(data.clips.Size());
        segment.loopCount = loops;
        segment.clipEndTime = clipEnd;
        segment.length = static_cast<double>(loops) * static_cast<double>(clipEnd);
        SharedAnimationClip clip = NewCompositionClip(allocator);
        EditClip(clip).playLength = clipLength;
        AnimationCompositionTrack track(allocator);
        track.length = segment.length;
        return data.clips.TryPushBack(Move(clip)).IsOk() &&
               track.segments.TryPushBack(segment).IsOk() &&
               data.tracks.TryPushBack(Move(track)).IsOk();
    }

    static bool AddClipEvent(AnimationCompositionData& data, uint32 clip, float time,
                             float duration) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        event.immediate = true;
        return EditClip(data.clips[clip]).events.TryPushBack(Move(event)).IsOk();
    }

    AnimationCompositionHandle Play(const MutableData& data,
                                    const AnimationCompositionPlaySettings& settings = {},
                                    AnimationCompositionPlayer* target = nullptr) noexcept {
        if (!data || !binding) {
            return {};
        }

        AnimationCompositionPlaySource source;
        source.data = data;
        source.binding = binding;
        auto played = (target != nullptr ? *target : player).Play(source, settings);
        return played ? played.Value() : AnimationCompositionHandle{};
    }

    void See(const AnimationCompositionEvent& event) noexcept {
        SeenEvent seen;
        seen.handle = event.handle.id;
        seen.phase = event.phase;
        seen.time = event.event->time;
        seen.immediate = event.immediate;
        seen.reachedEnd = event.reachedEnd;
        ready = events.TryPushBack(seen).IsOk() && ready;
    }

    void DrainNotices() noexcept {
        AnimationCompositionNotice notice;
        while (player.NextNotice(notice)) {
            SeenNotice seen;
            seen.handle = notice.handle.id;
            seen.kind = notice.kind;
            seen.section = notice.section;
            seen.interrupted = notice.interrupted;
            ready = notices.TryPushBack(seen).IsOk() && ready;
        }
    }

    // 한 프레임을 돌린다. 즉시 이벤트마다 handler를 부른다.
    template <typename Handler>
    bool Frame(double delta, Handler&& handler,
               AnimationCompositionRootMotionScope scope =
                   AnimationCompositionRootMotionScope::ActiveOnly) noexcept {
        if (!player.BeginFrame(delta, scope)) {
            return false;
        }

        AnimationCompositionEvent event;
        while (player.NextImmediateEvent(event)) {
            See(event);
            handler(event);
        }

        const auto ended = player.EndFrame(ClipEventFilterContext{}, random);
        while (player.NextEvent(event)) {
            See(event);
        }

        DrainNotices();
        return ended.IsOk() && ready;
    }

    bool Frame(double delta) noexcept {
        return Frame(delta, [](const AnimationCompositionEvent&) noexcept {});
    }

    void Forget() noexcept {
        events.Clear();
        notices.Clear();
    }

    bool NoticesAre(std::initializer_list<SeenNotice> expected) const noexcept {
        if (notices.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const SeenNotice& entry : expected) {
            const SeenNotice& seen = notices[index];
            if (seen.handle != entry.handle || seen.kind != entry.kind ||
                seen.section != entry.section || seen.interrupted != entry.interrupted) {
                return false;
            }

            ++index;
        }

        return true;
    }

    bool EventsAre(std::initializer_list<SeenEvent> expected) const noexcept {
        if (events.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const SeenEvent& entry : expected) {
            const SeenEvent& seen = events[index];
            if (seen.handle != entry.handle || seen.phase != entry.phase ||
                seen.time != entry.time || seen.immediate != entry.immediate) {
                return false;
            }

            ++index;
        }

        return true;
    }

    bool IsAt(AnimationCompositionHandle handle, StringView section, float position) noexcept {
        const auto status = player.Find(handle);
        return status && status->section == N(section) &&
               Near(status->position, position, Tolerance);
    }

    bool HasWeight(AnimationCompositionHandle handle, float weight) const noexcept {
        const auto status = player.Find(handle);
        return status && Near(status->weight, weight, Tolerance);
    }

    bool IsIn(AnimationCompositionHandle handle, BlendPhase phase) const noexcept {
        const auto status = player.Find(handle);
        return status && status->phase == phase;
    }

    SystemAllocator allocator;
    NamePool names;
    // 클립이 없는 자료의 연결이라 비어 있다.
    SharedPtr<AnimationCompositionBinding> binding;
    AnimationCompositionPlayer player;
    RandomStream random;
    Array<SeenEvent> events;
    Array<SeenNotice> notices;
    bool ready = false;
};

inline Optional<AnimationCompositionPlayBlend> LinearBlend(float time) noexcept {
    AnimationCompositionPlayBlend blend;
    blend.time = time;
    blend.easing = BlendEasing::Linear;
    return blend;
}

} // namespace rocks::test::composition_player_fixture
