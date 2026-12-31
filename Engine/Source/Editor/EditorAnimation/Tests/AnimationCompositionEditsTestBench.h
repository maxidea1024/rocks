#pragma once

#include "../Private/Composition/AnimationCompositionEdits.h"
#include "AnimationEditsTestSupport.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Core/Text/StringBuilder.h>

// 실제 에셋으로 컴포지션 편집 클래스를 시험하는
// 장면이다(Docs/Design/AnimationComposition 13.14.3절).
namespace rocks::editor::animation_composition_edits_test_support {

using namespace animation_edits_test_support;

inline constexpr uint64 CompositionId = 0x9207;

// 두 슬롯 줄이 있다(그룹 DefaultGroup). 클립은 모두 30프레임 1초다.
//   DefaultSlot: Walk 0–1초, Run 1–2초, Jog의 앞 0.5초 2–2.5초
//   UpperBody:   Jog 0–1초
// 섹션은 Default(0초, 다음은 Loop)와 Loop(1초, 다음은 자기)다. 이벤트 Hit가 1.5초에 있다. 문제는
// 없다.
struct CompositionBench : AssetEditsScene {
    CompositionBench() noexcept
        : AssetEditsScene("composition-edits", "composition-edits-engine"), edits(env.allocator) {
        ready = areClipsReady && MakeAssets() && StartEdits(edits);
    }

    ~CompositionBench() noexcept {
        edits.Release();
        editing.Reset();
    }

    Name N(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    bool FillSkeleton(Skeleton& skeleton) noexcept {
        AnimationSlotGroup group(skeleton.slotGroups.GetAllocator());
        group.name = N("DefaultGroup");
        AnimationSlotGroup other(skeleton.slotGroups.GetAllocator());
        other.name = N("FaceGroup");
        return group.slots.TryPushBack(N("DefaultSlot")) &&
               group.slots.TryPushBack(N("UpperBody")) && other.slots.TryPushBack(N("Face")) &&
               skeleton.slotGroups.TryPushBack(Move(group)) &&
               skeleton.slotGroups.TryPushBack(Move(other));
    }

    static AnimationCompositionSegment Segment(uint32 clip, float end) noexcept {
        AnimationCompositionSegment segment;
        segment.clip = clip;
        segment.clipEndTime = end;
        return segment;
    }

    static AnimationCompositionSection Section(Name name, float time, Name next) noexcept {
        AnimationCompositionSection section;
        section.name = name;
        section.startTime = time;
        section.nextSection = next;
        return section;
    }

    // id는 target의 에셋이다.
    bool FillComposition(AnimationComposition& target, uint64 id = CompositionId) noexcept {
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        const ObjectHandle self = Asset(id);
        AnimationCompositionSlotTrack base(target.slotTracks.GetAllocator());
        AnimationCompositionSlotTrack upper(target.slotTracks.GetAllocator());
        base.slot = N("DefaultSlot");
        upper.slot = N("UpperBody");
        ClipEvent hit;
        hit.name = N("Hit");
        hit.time = 1.5f;
        return registry.SetReference(access, self, target.skeleton, Asset(SkeletonId)) &&
               AddAnimationCompositionClip(registry, access, self, Asset(WalkId)) &&
               AddAnimationCompositionClip(registry, access, self, Asset(RunId)) &&
               AddAnimationCompositionClip(registry, access, self, Asset(JogId)) &&
               base.segments.TryPushBack(Segment(0, 1.0f)) &&
               base.segments.TryPushBack(Segment(1, 1.0f)) &&
               base.segments.TryPushBack(Segment(2, 0.5f)) &&
               upper.segments.TryPushBack(Segment(2, 1.0f)) &&
               target.slotTracks.TryPushBack(Move(base)) &&
               target.slotTracks.TryPushBack(Move(upper)) &&
               target.sections.TryPushBack(Section(N("Default"), 0.0f, N("Loop"))) &&
               target.sections.TryPushBack(Section(N("Loop"), 1.0f, N("Loop"))) &&
               target.eventTracks.TryPushBack(N("Combat")) && target.events.TryPushBack(Move(hit));
    }

    bool MakeAssets() noexcept {
        return Change<Skeleton>(
                   Asset(SkeletonId),
                   [&](Skeleton& skeleton) noexcept { return FillSkeleton(skeleton); }) &&
               Save(SkeletonId) && Create<AnimationComposition>("/Game/Attack", CompositionId) &&
               Modify([&](AnimationComposition& target) noexcept {
                   return FillComposition(target);
               }) &&
               Save(CompositionId);
    }

    // 문서는 하나만 연다. 둘째부터는 같은 문서에 붙는다.
    bool StartEdits(AnimationCompositionEdits& target) noexcept {
        return (document != nullptr || OpenDocument(CompositionId)) &&
               target
                   .Start({.document = document,
                           .packages = &Packages(),
                           .composition = Asset(CompositionId),
                           .onFailed = AnimationCompositionEdits::FailedHandler::CreateLambda(
                               [this](const Text& reason) noexcept { CountFailure(reason); })})
                   .IsOk();
    }

    // 컴포지션을 기록 없이 고친다. 다른 곳에서 바꾼 것과 같다. fn은 bool을 준다.
    template <class Fn>
    bool Modify(Fn&& fn) noexcept {
        return Change<AnimationComposition>(Asset(CompositionId), fn);
    }

    // 에셋을 read(const AnimationComposition&)로 본다. read는 bool을 준다.
    template <class Fn>
    bool Reads(Fn&& read) noexcept {
        bool result = false;
        const auto done = ReadObject<AnimationComposition>(
            Packages().Registry(), Packages().Access(), Asset(CompositionId),
            [&](const AnimationComposition& composition) noexcept {
                result = read(composition);
                return Result<void>::Success();
            });
        return done && result;
    }

    // 지금 보일 줄의 클립 이름을 쉼표로 이은 것이 expected인지다(예: "Walk,Run,Jog").
    bool Order(uint32 track, StringView expected) noexcept {
        StringBuilder<> names(env.allocator);
        for (uint32 index = 0; index < edits.Draft().SegmentCount(track); ++index) {
            names.Append(index > 0 ? StringView(",") : StringView());
            names.Append(edits.SegmentName(track, index).SourcePattern());
        }

        return names.View() == expected;
    }

    // 줄의 세그먼트 하나를 offset초만큼 옮기는 편집이다.
    static AnimationCompositionDraftEdit MoveOne(uint32 track, uint32 segment,
                                                 double offset) noexcept {
        return AnimationCompositionDraftEdit::CreateLambda(
            [track, segment, offset](AnimationCompositionDraft& draft) noexcept {
                return draft.MoveSegments(track, Span<const uint32>(&segment, 1), offset);
            });
    }

    AnimationCompositionEdits edits;
    bool ready = false;
};

} // namespace rocks::editor::animation_composition_edits_test_support
