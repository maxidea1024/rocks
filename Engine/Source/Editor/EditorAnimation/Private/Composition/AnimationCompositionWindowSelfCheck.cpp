#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorAnimationLog.h"
#include "../SelfCheckAssets.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionPlayCheck.h"
#include "AnimationCompositionWindow.h"
#include "Preview/AnimationCompositionPreview.h"
#include "Preview/AnimationCompositionSectionsPanel.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TrackLaneView.h>

// 셸 self-test가 부르는 컴포지션 편집기 창의 검사다(Docs/Design/AnimationComposition 13.14.9절).
namespace rocks::editor {

namespace animation_composition_self_check {

constexpr StringView EditorName = "Composition editor";
constexpr StringView SkeletonPath = "/Game/SelfTest/SKEL_SelfTestComposition";
constexpr StringView UpperSlot = "UpperBody";
constexpr StringView SectionNames[] = {"Attack", "Recover"};
constexpr StringView EmptyCapture = "AnimationCompositionWindowEmpty.ppm";
constexpr StringView FilledCapture = "AnimationCompositionWindowSegments.ppm";
constexpr StringView SectionsCapture = "AnimationCompositionWindowSections.ppm";

struct ClipRow {
    StringView path;
    uint32 frames;
};

constexpr ClipRow Clips[] = {{"/Game/SelfTest/A_SelfTestWindUp", 24},
                             {"/Game/SelfTest/A_SelfTestStrike", 18},
                             {"/Game/SelfTest/A_SelfTestRecover", 36}};
constexpr usize ClipCount = sizeof(Clips) / sizeof(Clips[0]);
// 첫 줄에 클립을 차례로 놓고, 둘째 줄에는 첫 클립만 놓는다.
constexpr usize SegmentCount = ClipCount + 1;

// 둘째 줄이 쓸 슬롯을 스켈레톤에 넣는다. 첫 줄의 DefaultSlot과 그룹이 같아야 한다.
Result<void> AddSlot(EditorPackageSet& packages, ObjectHandle skeleton) noexcept {
    NamePool* const names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto groupName = names->TryIntern(DefaultAnimationSlotGroupName);
    const auto slot = names->TryIntern(UpperSlot);
    if (!groupName || !slot) {
        return Result<void>::Failure(!groupName ? groupName.Error() : slot.Error());
    }

    return WriteObject<Skeleton>(
        packages.Registry(), packages.Access(), skeleton, [&](Skeleton& target) noexcept {
            AnimationSlotGroup group(target.slotGroups.GetAllocator());
            group.name = groupName.Value();
            auto added = group.slots.TryPushBack(slot.Value());
            return added ? target.slotGroups.TryPushBack(Move(group)) : Move(added);
        });
}

// clips를 첫 줄에 차례로 놓고 줄과 섹션을 하나씩 더한다.
Result<void> FillDraft(AnimationCompositionDraft& draft,
                       Span<const AnimationCompositionDraftClip> clips, NamePool& names) noexcept {
    for (const AnimationCompositionDraftClip& clip : clips) {
        if (auto added = draft.InsertSegment(0, draft.Length(), clip); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    const auto slot = names.TryIntern(UpperSlot);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    const auto track = draft.AddTrack(slot.Value());
    if (!track) {
        return Result<void>::Failure(track.Error());
    }

    if (auto added = draft.InsertSegment(track.Value(), 0.0, clips[0]); !added) {
        return Result<void>::Failure(added.Error());
    }

    for (uint32 index = 0; index < 2; ++index) {
        const auto name = names.TryIntern(SectionNames[index]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const auto added = draft.AddSection(name.Value(), draft.SegmentStart(0, index + 1));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return draft.LinkSectionsInOrder();
}

} // namespace animation_composition_self_check

Result<void> AnimationCompositionWindow::FillForSelfCheck() noexcept {
    using namespace animation_composition_self_check;
    const auto skeleton =
        MakeSelfCheckAsset(*session_, SkeletonPath, ObjectTypeIdOf<Skeleton>(), {}, allocator_);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    EditorPackageSet& packages = session_->Packages();
    ObjectRegistry& registry = packages.Registry();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto ready = AddSlot(packages, skeleton.Value());
    if (ready) {
        ready = WriteObject<AnimationComposition>(
            registry, packages.Access(), composition_, [&](AnimationComposition& target) noexcept {
                // 셸 self-test는 빈 에셋을 만들어 연다. 만들기 메뉴처럼 기본 줄과 섹션을 넣는다.
                auto done = target.slotTracks.IsEmpty() && target.sections.IsEmpty()
                                ? InitializeAnimationComposition(target, *names)
                                : Result<void>::Success();
                return done ? registry.SetReference(packages.Access(), composition_,
                                                    target.skeleton, skeleton.Value())
                            : Move(done);
            });
    }

    if (!ready) {
        return ready;
    }

    (void)edits_.Revision();
    Array<AnimationCompositionDraftClip> clips(allocator_);
    for (const ClipRow& row : Clips) {
        const auto clip =
            MakeSelfCheckClip(*session_, row.path, skeleton.Value(), row.frames, allocator_);
        if (!clip) {
            return Result<void>::Failure(clip.Error());
        }

        AnimationCompositionDraftClip value;
        AdditiveType additiveType = AdditiveType::None;
        if (edits_.ReadClip(clip.Value(), value, additiveType) != AnimationClipProblem::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = clips.TryPushBack(Move(value)); !added) {
            return added;
        }
    }

    return edits_.Edit("Fill Composition", AnimationCompositionDraftEdit::CreateLambda(
                                               [&](AnimationCompositionDraft& draft) noexcept {
                                                   return FillDraft(draft, clips.View(), *names);
                                               }));
}

bool AnimationCompositionWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    using namespace animation_composition_self_check;
    bool passed = true;
    ExpectSelfCheck(docks_->IsOpen(AnimationCompositionTimelineTab) &&
                        docks_->IsOpen(AnimationCompositionDetailsTab) &&
                        docks_->IsOpen(AnimationCompositionAssetDetailsTab) &&
                        docks_->IsOpen(AnimationCompositionAssetBrowserTab),
                    EditorName,
                    "the timeline, Details, Asset Details and Asset Browser tabs are open", passed);
    ExpectSelfCheck(docks_->IsOpen(AnimationCompositionViewportTab) &&
                        docks_->IsOpen(AnimationCompositionPreviewSceneTab) &&
                        docks_->IsActiveInGroup(AnimationCompositionDetailsTab),
                    EditorName,
                    "the viewport and Preview Scene Settings tabs are open behind Details", passed);
    ExpectSelfCheck(docks_->IsOpen(AnimationCompositionSectionsTab) &&
                        docks_->IsActiveInGroup(AnimationCompositionAssetBrowserTab),
                    EditorName, "the Composition Sections tab is open behind the Asset Browser",
                    passed);
    ExpectSelfCheck(docks_->IsTabWellHidden(AnimationCompositionTimelineTab) &&
                        docks_->IsTabWellHidden(AnimationCompositionViewportTab),
                    EditorName, "the tab wells of the viewport and the timeline are hidden",
                    passed);
    if (HasAnimationCompositionPreviewMesh(*session_, composition_)) {
        return RunAnimationCompositionPlayCheck({.allocator = allocator_,
                                                 .window = *this,
                                                 .assets = *session_,
                                                 .composition = composition_},
                                                context) &&
               passed;
    }

    if (!context.scratchProject || !context.capture.IsBound() || !context.drawFrames.IsBound()) {
        return passed;
    }

    ExpectSelfCheck(Status().state != AnimationCompositionState::Ready, EditorName,
                    "an empty composition is not ready", passed);
    ExpectSelfCheck(context.capture.Execute(EmptyCapture), EditorName,
                    "the empty composition is captured", passed);
    if (const auto filled = FillForSelfCheck(); !filled) {
        Log::Error(LogEditorAnimation, "The self check could not fill the composition ({Error})",
                   ErrorCodeName(filled.Error()));
        return false;
    }

    Update();
    const auto segment =
        ToTrackItemId(AnimationTimelineItemKind::Segment, edits_.SegmentNumber(0, 1));
    SelectAnimationTimelineItems(*timeline_, rows_, Span<const ui::TrackItemId>(&segment, 1));
    timeline_->ZoomToFit();
    ExpectSelfCheck(context.capture.Execute(FilledCapture), EditorName,
                    "the filled composition is captured", passed);
    ShowTab(AnimationCompositionSectionsTab);
    ExpectSelfCheck(sections_->Items().Size() == edits_.Stored().Sections().Size(), EditorName,
                    "one row shows every section", passed);
    ExpectSelfCheck(context.capture.Execute(SectionsCapture), EditorName,
                    "the Composition Sections tab is captured", passed);
    ShowTab(AnimationCompositionAssetBrowserTab);
    // 둘째 줄이 첫 줄보다 짧아 알림이 있다.
    ExpectSelfCheck(
        edits_.Draft().SegmentCount(0) + edits_.Draft().SegmentCount(1) == SegmentCount &&
            edits_.Draft().TrackCount() == 2 &&
            Status().state == AnimationCompositionState::Notice && shown_ == Status(),
        EditorName, "the tool bar shows that a slot is shorter than the composition", passed);
    ExpectSelfCheck(timeline_->Length() == edits_.Stored().Length() && timeline_->Length() > 0.0,
                    EditorName, "the timeline covers the composition", passed);
    // 이 스켈레톤을 쓰는 메시가 없다. 화면이 그 까닭을 말한다.
    ExpectSelfCheck(!preview_->CanPlay() ||
                        preview_->Message() == AnimationCompositionPreviewMessage::NoMesh,
                    EditorName, "the preview asks for a mesh", passed);
    return context.drawFrames.Execute() && passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
