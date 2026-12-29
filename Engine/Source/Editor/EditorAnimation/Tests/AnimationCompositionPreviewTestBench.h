#pragma once

#include "../Private/Composition/AnimationCompositionRegistration.h"
#include "../Private/Composition/AnimationCompositionWindow.h"
#include "../Private/Composition/Preview/AnimationCompositionPreview.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "../Private/Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEditorTestBench.h"
#include "AnimationPreviewWindowTestBench.h"

#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <WorldIntegration/Components/AnimationCompositionShared.h>

#include <Base/InitializerList.h>

// 컴포지션 창의 미리 보기 시험이 함께 쓰는 장면이다(Docs/Design/AnimationComposition 13.15.10절).
// 미리 보기 World는 에셋을 읽지 않으므로 LoadMesh와 LoadComposition이 로드가 끝난 것을 흉내 낸다.
namespace rocks::editor::animation_composition_preview_test_support {

using namespace animation_composition_editor_test_support;
using namespace animation_preview_window_test_support;

// 줄과 세그먼트마다 arm이 이만큼 떨어져 있다(cm). 무엇이 보이는지가 arm에 나온다.
inline constexpr double TrackArmOffset = 1000.0;
inline constexpr double SegmentArmOffset = 100.0;

// 로드한 컴포지션의 모양이다. 줄, 세그먼트, 섹션은 에셋에 있는 값이다.
struct PlayedCompositionSpec {
    // 첫 줄의 클립에 root motion이 있다. 둘째 줄에는 없다.
    bool hasRootMotion = false;
    // 클립에 step 이벤트가 있다.
    bool hasEvents = false;
    float rateScale = 1.0f;
    StringView slotGroup = "DefaultGroup";
    // 컴포지션의 스켈레톤이다. 메시의 것과 다르면 재생할 수 없다.
    uint64 skeleton = SkeletonId;
};

// 장면은 CompositionBench의 것이다. 창을 열면 첫 사슬(Default → Loop, Loop는 자기로 돌아간다)을
// 재생한다.
struct CompositionPreviewBench : PreviewWindowBench<CompositionEditorBench> {
    CompositionPreviewBench() noexcept
        : PreviewWindowBench(CompositionId), registration(screen.allocator) {
        ready = ready && Register();
    }

    ~CompositionPreviewBench() noexcept override {
        (void)screen.app.SetCommands({}, {});
        CloseContent();
        registration.Release();
    }

    bool Open() noexcept {
        if (!OpenContent(ObjectTypeIdOf<AnimationComposition>())) {
            return false;
        }

        window = registration.FindWindow(content.docks.Get());
        return window && StartWindow(*window);
    }

    // Open 뒤에 메시와 컴포지션의 로드까지 끝난 창이다. 재생 중이고 처음에 있다.
    bool OpenPlaying(const PlayedCompositionSpec& spec = {}) noexcept {
        return ready && Open() && LoadMesh() && LoadComposition(spec);
    }

    void CloseContent() noexcept {
        ReleaseContent();
        window.Reset();
    }

    AnimationPreview& Shown() const noexcept override {
        return *Preview().Preview();
    }

    AnimationCompositionPreview& Preview() const noexcept {
        return *window->Preview();
    }

    AnimationTimelineView& Timeline() const noexcept {
        return window->Timeline();
    }

    AnimationCompositionEdits& Edits() const noexcept {
        return window->Edits();
    }

    // 에셋에 있는 값의 로드가 끝났다. 새 판의 로드도 같다.
    bool LoadComposition(const PlayedCompositionSpec& spec = {}) noexcept {
        const SharedPtr<const AnimationCompositionShared> shared = MakePlayed(spec);
        const AssetId asset = Preview().PlayedAsset();
        return shared && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedAnimationComposition(asset, shared).IsOk();
               }) &&
               Step(0.0);
    }

    // 편집기의 이름을 World의 이름으로 바꾼다.
    Name WorldName(Name name) noexcept {
        return name.IsNone() ? Name{} : meshes.Intern(Edits().NameText(name).SourcePattern());
    }

    SharedPtr<const AnimationCompositionShared>
    MakePlayed(const PlayedCompositionSpec& spec) noexcept {
        auto made = SharedPtr<AnimationCompositionShared>::TryMake(host.allocator, host.allocator);
        if (!made) {
            return {};
        }

        const AnimationCompositionDraft& draft = Edits().Stored();
        AnimationCompositionShared& data = *made.Value();
        data.skeleton = FixedId(spec.skeleton);
        data.slotGroup = meshes.Intern(spec.slotGroup);
        data.hasRootMotion = spec.hasRootMotion;
        data.rateScale = spec.rateScale;
        data.length = static_cast<float>(draft.Length());
        for (const AnimationCompositionSection& section : draft.Sections()) {
            AnimationCompositionSection shown;
            shown.name = WorldName(section.name);
            shown.nextSection = WorldName(section.nextSection);
            shown.startTime = section.startTime;
            if (!data.sections.TryPushBack(shown)) {
                return {};
            }
        }

        for (uint32 track = 0; track < draft.TrackCount(); ++track) {
            if (!AddTrack(data, draft, track, spec)) {
                return {};
            }
        }

        return SharedPtr<const AnimationCompositionShared>(made.Value());
    }

    // track 줄의 seconds에 있는 자세인지다. 두 세그먼트가 만나는 시간은 뒤의 것이다.
    bool IsPosedAt(double seconds, uint32 track = 0) noexcept {
        const AnimationCompositionDraft& draft = Edits().Stored();
        uint32 segment = 0;
        while (segment + 1 < draft.SegmentCount(track) &&
               draft.SegmentStart(track, segment + 1) <= seconds) {
            ++segment;
        }

        const double inside = seconds - draft.SegmentStart(track, segment);
        return IsNear(Arm(), ArmStart + track * TrackArmOffset + segment * SegmentArmOffset +
                                 ArmSpeed * inside);
    }

    // 미리 보기의 시간, 눈금, 자세가 모두 seconds인지다.
    bool IsAt(double seconds) noexcept {
        const Optional<double> time = Preview().Time();
        return time && IsNear(*time, seconds) && IsNear(Timeline().CurrentTime(), seconds) &&
               IsPosedAt(seconds);
    }

    // 재생을 멈추고 seconds로 간다.
    bool SeekTo(double seconds) noexcept {
        Preview().SeekTime(seconds);
        return Step(0.0);
    }

    uint32 PlayedSection() const noexcept {
        return Preview().State().Place().section;
    }

    static constexpr Guid CommandId(AnimationPreviewCommand command) noexcept {
        return AnimationPreviewCommandId(AnimationCompositionEditorCommandDomain, command);
    }

    bool IsEnabled(AnimationPreviewCommand command) const noexcept {
        return content.commands->IsEnabled(CommandId(command));
    }

    bool Run(AnimationPreviewCommand command) noexcept {
        return IsEnabled(command) && content.commands->Execute(CommandId(command));
    }

    // 창의 편집 하나를 하고 미리 보기 에셋에 쓰게 한다. 로드는 LoadComposition이 한다.
    template <class Fn>
    bool Change(StringView title, Fn&& fn) noexcept {
        return Edits().Edit(title, AnimationCompositionDraftEdit::CreateLambda(fn)).IsOk() &&
               Settle();
    }

    AnimationCompositionRegistration registration;
    SharedPtr<AnimationCompositionWindow> window;

private:
    bool Register() noexcept {
        return registration
            .Register({.extensions = extensions,
                       .kinds = kinds,
                       .commands = shell.commands,
                       .menus = menus,
                       .notifications = notifications,
                       .preferences = preferences,
                       .skeletons = skeletons,
                       .platform = BlendWindowBench::Clipboard(),
                       .viewports = &viewports},
                      {})
            .IsOk();
    }

    // 세그먼트마다 클립이 하나다.
    bool AddTrack(AnimationCompositionShared& data, const AnimationCompositionDraft& draft,
                  uint32 track, const PlayedCompositionSpec& spec) noexcept {
        AnimationCompositionTrack shown(host.allocator);
        shown.slot = WorldName(draft.TrackSlot(track));
        for (uint32 index = 0; index < draft.SegmentCount(track); ++index) {
            const SharedPtr<const AnimationClipShared> clip =
                MakePlayedClip(spec.hasEvents, spec.hasRootMotion && track == 0,
                               track * TrackArmOffset + index * SegmentArmOffset);
            AnimationCompositionPlacedSegment segment;
            segment.clip = static_cast<uint32>(data.clips.Size());
            segment.start = draft.SegmentStart(track, index);
            segment.length = draft.SegmentLength(track, index);
            segment.clipEndTime = static_cast<float>(segment.length);
            shown.length = segment.start + segment.length;
            if (!clip ||
                !data.clips.TryPushBack(SharedAnimationClip{
                    .data = SharedPtr<const AnimationClipData>(clip, clip.Get())}) ||
                !shown.segments.TryPushBack(segment)) {
                return false;
            }
        }

        return data.tracks.TryPushBack(Move(shown)).IsOk();
    }
};

} // namespace rocks::editor::animation_composition_preview_test_support
