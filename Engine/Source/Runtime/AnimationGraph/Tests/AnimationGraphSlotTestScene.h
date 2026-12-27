#pragma once

#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>

// 재생기를 갖고 컴포지션을 재생하는 그래프 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationGraph 15.12절).
namespace animation_graph_play_test {

inline constexpr StringView BodySlot = "Body";
inline constexpr StringView FaceSlot = "Face";
// 가중이 이 시간 동안 고르게 변한다.
inline constexpr float SlotBlendTime = 0.25f;

inline Optional<AnimationCompositionPlayBlend> SlotBlend(float seconds) noexcept {
    AnimationCompositionPlayBlend blend;
    blend.time = seconds;
    blend.easing = BlendEasing::Linear;
    return blend;
}

// 스켈레톤에 Body와 Face 슬롯이 있다. 컴포지션은 장면의 클립 하나를 한 슬롯에 10초 동안 되풀이한다.
struct SlotScene : PlayScene {
    using Data = SharedPtr<AnimationCompositionData>;

    SlotScene() noexcept : player(Memory()) {
        CHECK(slotGroups.TryPushBack(AnimationSlotGroupMember{N(BodySlot), N("Group")}));
        CHECK(slotGroups.TryPushBack(AnimationSlotGroupMember{N(FaceSlot), N("FaceGroup")}));
    }

    uint32 AddSlot(uint32 source, StringView slot = BodySlot,
                   bool alwaysUpdateSource = false) noexcept {
        const uint32 node = t.Pose(AnimationSlotNodeKey, {source});
        Properties<AnimationSlotNodeProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("slot", slot) &&
                   writer.WriteBool("alwaysUpdateSource", alwaysUpdateSource);
        });
        return node;
    }

    // clip을 slot에 놓은 컴포지션이다. 클립을 모두 더하고 Start를 부른 뒤에 만든다.
    Data MakeComposition(uint32 clip, StringView slot = BodySlot) noexcept {
        constexpr uint32 Loops = 10;
        auto made = Data::TryMake(Memory(), Memory());
        if (!made) {
            platform::Fatal("Animation graph test composition was not made");
        }

        AnimationCompositionData& value = *made.Value();
        const SharedAnimationClip& source = clips.data.clips[clip];
        AnimationCompositionPlacedSegment segment;
        segment.loopCount = Loops;
        segment.clipEndTime = source.data->playLength;
        segment.length = static_cast<double>(Loops) * static_cast<double>(source.data->playLength);
        AnimationCompositionTrack track(Memory());
        track.slot = N(slot);
        track.length = segment.length;
        value.slotGroup = slot == BodySlot ? N("Group") : N("FaceGroup");
        value.length = static_cast<float>(segment.length);
        value.blendIn.time = SlotBlendTime;
        value.blendIn.easing = BlendEasing::Linear;
        value.blendOut.time = SlotBlendTime;
        value.blendOut.easing = BlendEasing::Linear;
        AnimationCompositionSection section;
        section.name = N("Default");
        CHECK(value.clips.TryPushBack(source) && track.segments.TryPushBack(segment) &&
              value.tracks.TryPushBack(Move(track)) && value.sections.TryPushBack(section));
        return Move(made.Value());
    }

    // 처음부터 재생한다. 가중은 0에서 SlotBlendTime 동안 1이 된다.
    AnimationCompositionHandle Play(const Data& composition) noexcept {
        auto made = SharedPtr<AnimationCompositionBinding>::TryMake(Memory(), Memory());
        Array<SharedAnimationClipWarning> warnings(Memory());
        CHECK(made &&
              BuildAnimationCompositionBinding(clips.bones, *composition, *made.Value(), warnings));
        AnimationCompositionPlaySource source;
        source.data = composition;
        source.binding = made.Value();
        const auto played = player.Play(source);
        CHECK(played);
        return played ? played.Value() : AnimationCompositionHandle();
    }

    AnimationCompositionHandle PlayInSlot(uint32 clip, StringView slot = BodySlot) noexcept {
        return Play(MakeComposition(clip, slot));
    }

    // 컴포지션만 진행한다.
    void Frame(double seconds) noexcept {
        CHECK(player.BeginFrame(seconds, AnimationCompositionRootMotionScope::All));
        AnimationCompositionEvent event;
        while (player.NextImmediateEvent(event)) {
        }

        CHECK(player.EndFrame(ClipEventFilterContext(), random));
        while (player.NextEvent(event)) {
        }

        AnimationCompositionNotice notice;
        while (player.NextNotice(notice)) {
        }
    }

    AnimationGraphStep SlotStep(double seconds) const noexcept {
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        step.compositions = &player;
        return step;
    }

    // 컴포지션과 그래프를 함께 진행하고 평가한 child의 x다.
    float SlideAll(double seconds) noexcept {
        Frame(seconds);
        CHECK(Update(SlotStep(seconds)) && Evaluate());
        return X();
    }

    AnimationCompositionPlayer player;
};

} // namespace animation_graph_play_test
