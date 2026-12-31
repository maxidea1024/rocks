#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionPlayCheck.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreview.h"
#include "../SelfCheckAssets.h"
#include "../SkeletonAssetCreate.h"
#include "AnimationCompositionCreate.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionWindow.h"
#include "Preview/AnimationCompositionPreview.h"

#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <Object/NativeClass.h>
#include <Platform/Clock.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>

namespace rocks::editor {

namespace animation_composition_play_check {

constexpr StringView EditorName = "Composition editor";
constexpr float BendDegrees = 60.0f;
// 숙였다고 볼 각도다. 클립의 끝에서는 BendDegrees다.
constexpr float BentDegrees = 45.0f;

struct ClipRow {
    StringView path;
    uint32 frames;
    SelfCheckTurn turn;
};

constexpr ClipRow Clips[] = {
    {"/Game/SelfTest/A_SelfTestBend", 24, {.from = 0.0f, .to = BendDegrees}},
    {"/Game/SelfTest/A_SelfTestReturn", 24, {.from = BendDegrees, .to = 0.0f}}};
constexpr uint32 ClipCount = sizeof(Clips) / sizeof(Clips[0]);
constexpr StringView ReturnSection = "Return";
constexpr uint32 SectionCount = 2;
constexpr StringView EventName = "SelfTestHit";
constexpr float EventSeconds = 0.4f;
constexpr StringView TurnedCapture = "AnimationCompositionWindowTurned.ppm";
constexpr StringView ReplayedCapture = "AnimationCompositionWindowReplayed.ppm";
// 재생은 길이를 float로 쓴다.
constexpr double LengthTolerance = 1.0e-3;
// 메시와 클립을 읽고 처음 보는 셰이더를 컴파일하는 시간의 상한이다. 닿으면 실패다.
constexpr uint64 PlayTimeoutSeconds = 300;

class PlayCheck {
public:
    PlayCheck(const AnimationCompositionPlayCheckArgs& args,
              const PanelSelfCheckContext& context) noexcept
        : args_(args), context_(context), window_(args.window) {
    }

    bool Run() noexcept {
        if (!Expect(context_.capture.IsBound() && context_.drawFrames.IsBound(),
                    "the window can be drawn")) {
            return false;
        }

        if (context_.scratchProject) {
            const auto filled = Fill();
            if (!filled) {
                Log::Error(LogEditorAnimation,
                           "The self check could not fill the composition ({Error})",
                           ErrorCodeName(filled.Error()));
                return false;
            }
        }

        if (Expect(IsFilled(), "the composition has two clips, two linked sections and an event")) {
            Play();
        }

        return passed_;
    }

private:
    bool Expect(bool condition, StringView check) noexcept {
        ExpectSelfCheck(condition, EditorName, check, passed_);
        return condition;
    }

    AnimationCompositionPreview& Preview() const noexcept {
        return *window_.Preview();
    }

    // ---- 채우기 ----
    Result<void> Fill() noexcept {
        AnimationCompositionEdits& edits = window_.Edits();
        (void)edits.Revision();
        Array<AnimationCompositionDraftClip> clips(args_.allocator);
        for (const ClipRow& row : Clips) {
            const auto clip = MakeSelfCheckTurnClip(args_.assets, row.path, edits.Skeleton(),
                                                    row.frames, row.turn, args_.allocator);
            if (!clip) {
                return Result<void>::Failure(clip.Error());
            }

            AnimationCompositionDraftClip value;
            AdditiveType additiveType = AdditiveType::None;
            if (edits.ReadClip(clip.Value(), value, additiveType) != AnimationClipProblem::None) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto added = clips.TryPushBack(Move(value)); !added) {
                return added;
            }
        }

        NamePool* const names = edits.Names();
        if (names == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        return edits.Edit("Fill Composition", AnimationCompositionDraftEdit::CreateLambda(
                                                  [&](AnimationCompositionDraft& draft) noexcept {
                                                      return FillDraft(draft, clips.View(), *names);
                                                  }));
    }

    static Result<void> FillDraft(AnimationCompositionDraft& draft,
                                  Span<const AnimationCompositionDraftClip> clips,
                                  NamePool& names) noexcept {
        for (const AnimationCompositionDraftClip& clip : clips) {
            if (auto added = draft.InsertSegment(0, draft.Length(), clip); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        const auto section = names.TryIntern(ReturnSection);
        const auto event = names.TryIntern(EventName);
        if (!section || !event) {
            return Result<void>::Failure(!section ? section.Error() : event.Error());
        }

        if (auto added = draft.AddSection(section.Value(), draft.SegmentStart(0, 1)); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto tracks = draft.Events().EnsureTracks(names); !tracks) {
            return tracks;
        }

        ClipEvent hit;
        hit.name = event.Value();
        hit.time = EventSeconds;
        if (auto added = draft.Events().AddEvent(hit); !added) {
            return Result<void>::Failure(added.Error());
        }

        return draft.LinkSectionsInOrder();
    }

    bool IsFilled() noexcept {
        AnimationCompositionEdits& edits = window_.Edits();
        (void)edits.Revision();
        const AnimationCompositionDraft& stored = edits.Stored();
        const Span<const AnimationCompositionSection> sections = stored.Sections();
        return edits.Problems().IsEmpty() && stored.TrackCount() == 1 &&
               stored.SegmentCount(0) == ClipCount && sections.Size() == SectionCount &&
               sections[0].nextSection == sections[1].name &&
               stored.Events().Events().Size() == 1 && stored.Length() > 0.0;
    }

    // ---- 재생 ----
    void Play() noexcept {
        if (!Expect(Preview().Panel() != nullptr && Preview().Panel()->HasScene(),
                    "the preview has a scene")) {
            return;
        }

        const double length = window_.Edits().Stored().Length();
        const double middle = window_.Edits().Stored().SegmentStart(0, 1);
        // 고치기 전의 빈 판이 아니라 지금의 것을 보일 때까지다.
        Preview().SeekTime(0.0);
        if (!Expect(DrawUntil([this, length]() noexcept { return ShowsComposition(length); }),
                    "the preview loads and shows the composition")) {
            return;
        }

        const Optional<Quat> rest = ReadLastBone();
        if (!Expect(rest.HasValue(), "the character has a pose")) {
            return;
        }

        Preview().SeekTime(middle);
        Expect(DrawUntil([this, &rest]() noexcept { return DegreesFrom(*rest) >= BentDegrees; }),
               "the end of the first clip bends the character");
        Expect(context_.capture.Execute(context_.scratchProject ? TurnedCapture : ReplayedCapture),
               "the bent character is captured");

        Preview().SeekTime(0.0);
        Preview().SetLooping(true);
        Preview().SetPlaying(true);
        Expect(DrawUntil([this]() noexcept {
                   const Optional<double> time = Preview().Time();
                   return time && *time > 0.0;
               }),
               "the time of the preview moves");
        Expect(DrawUntil([this]() noexcept { return Preview().State().Place().section == 1; }),
               "the preview goes on to the second section");
        Preview().SetPlaying(false);
        Expect(Preview().Message() == AnimationCompositionPreviewMessage::None,
               "the preview has nothing to report");
    }

    bool ShowsComposition(double length) const noexcept {
        const AnimationCompositionPreview& preview = Preview();
        return preview.CanSeek() && preview.Message() == AnimationCompositionPreviewMessage::None &&
               preview.State().Sections().Size() == SectionCount &&
               math::Abs(static_cast<double>(preview.State().Length()) - length) < LengthTolerance;
    }

    // 캐릭터의 마지막 본이 지금 향하는 쪽이다. 아직 자세가 없으면 비어 있다.
    Optional<Quat> ReadLastBone() const noexcept {
        Optional<Quat> rotation;
        const AnimationPreview* const preview = Preview().Preview();
        (void)preview->Scene()->GetWorld().With<SkeletalMeshComponent>(
            preview->Character(), [&rotation](SkeletalMeshComponent& mesh) noexcept {
                const SkeletalMeshPoseView pose = mesh.PoseView();
                if (pose.IsReady() && !pose.component.IsEmpty()) {
                    rotation = pose.component[pose.component.Size() - 1].rotation;
                }
            });
        return rotation;
    }

    // 마지막 본이 rest에서 돌아간 각도(도)다. 자세가 없으면 0이다.
    float DegreesFrom(const Quat& rest) const noexcept {
        const Optional<Quat> now = ReadLastBone();
        if (!now) {
            return 0.0f;
        }

        const float cosine = math::Min(math::Abs(Dot(*now, rest)), 1.0f);
        return math::RadiansToDegrees(2.0f * math::Acos(cosine));
    }

    // isDone이 참일 때까지 그린다. 기다림의 끝은 화면의 상태가 정하고, 시간은 상한일 뿐이다.
    template <class Condition>
    bool DrawUntil(const Condition& isDone) noexcept {
        const uint64 start = platform::MonotonicTicks();
        const uint64 limit = PlayTimeoutSeconds * platform::MonotonicTickFrequency();
        do {
            if (!context_.drawFrames.Execute()) {
                return false;
            }

            if (isDone()) {
                return true;
            }
        } while (platform::MonotonicTicks() - start < limit);

        return false;
    }

    const AnimationCompositionPlayCheckArgs& args_;
    const PanelSelfCheckContext& context_;
    AnimationCompositionWindow& window_;
    bool passed_ = true;
};

} // namespace animation_composition_play_check

Result<AssetId> MakeAnimationCompositionSample(const SkeletonAssetCreateServices& services,
                                               const AssetEditorSampleArgs& args) noexcept {
    return MakeSelfCheckMeshSample(
        services, args, AnimationCompositionAssetKind(),
        SelfCheckMeshWriter::CreateLambda(
            [](const AssetCreateInitArgs& init, AssetId mesh) noexcept {
                return WriteObject<AnimationComposition>(
                    init.packages.Registry(), init.packages.Access(), init.object,
                    [mesh](AnimationComposition& composition) noexcept {
                        return composition.previewMesh.TryAssign(mesh, {});
                    });
            }));
}

bool HasAnimationCompositionPreviewMesh(EditorAssetSession& assets,
                                        ObjectHandle composition) noexcept {
    AssetId mesh;
    EditorPackageSet& packages = assets.Packages();
    const auto read =
        ReadObject<AnimationComposition>(packages.Registry(), packages.Access(), composition,
                                         [&mesh](const AnimationComposition& value) noexcept {
                                             mesh = value.previewMesh.asset;
                                             return Result<void>::Success();
                                         });
    return read && !mesh.IsNull();
}

bool RunAnimationCompositionPlayCheck(const AnimationCompositionPlayCheckArgs& args,
                                      const PanelSelfCheckContext& context) noexcept {
    return animation_composition_play_check::PlayCheck(args, context).Run();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
