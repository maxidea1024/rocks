#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationBlendGrid.h"
#include "AnimationBlendWindow.h"
#include "Preview/AnimationBlendPreview.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>

// 셸 self-test가 부르는 블렌드 편집기 창의 검사다(Docs/Design/AnimationBlend 10.10절).
namespace rocks::editor {

namespace animation_blend_self_check {

constexpr StringView SkeletonPath = "/Game/SelfTest/SKEL_SelfTestBlend";
constexpr StringView ClipPaths[] = {"/Game/SelfTest/A_SelfTestWalk", "/Game/SelfTest/A_SelfTestJog",
                                    "/Game/SelfTest/A_SelfTestRun"};
constexpr StringView FilledCapture = "AnimationBlendWindowSamples.ppm";
constexpr StringView NamesCapture = "AnimationBlendWindowNames.ppm";
constexpr uint32 ClipFrames = 30;
constexpr float MaxSpeed = 600.0f;
constexpr float MaxDirection = 180.0f;
// 속도마다 왼쪽, 앞, 오른쪽이다.
constexpr uint32 Directions = 3;
constexpr uint32 SampleCount = 9;
// 3×3 격자의 네모 칸 넷을 둘씩 나눈다.
constexpr usize TriangleCount = 8;
// 오른쪽으로 걷는 표본이다.
constexpr uint32 SelectedSample = 2;

void Expect(bool condition, StringView check, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorAnimation, "Blend editor self check failed: {Check}", check);
        passed = false;
    }
}

Result<ObjectHandle> Create(EditorAssetSession& session, StringView path, TypeId type,
                            const AssetCreateInitializer& init, Allocator& allocator) noexcept {
    AssetOperationReport report(allocator);
    const auto created = session.CreateAsset(path, type, init, report);
    return created ? OpenAssetObject(session.Packages(), report.id)
                   : Result<ObjectHandle>::Failure(created.Error());
}

Result<void> FillClip(const AssetCreateInitArgs& args, ObjectHandle skeleton) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    return WriteObject<AnimationClip>(
        registry, access, args.object, [&](AnimationClip& clip) noexcept {
            clip.source.frameCount = ClipFrames;
            return registry.SetReference(access, args.object, clip.skeleton, skeleton);
        });
}

// 가로가 Speed, 세로가 Direction인 축 둘과 스켈레톤을 넣는다.
Result<void> FillAxes(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, ObjectHandle skeleton) noexcept {
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto speed = names->TryIntern("Speed");
    const auto direction = names->TryIntern("Direction");
    if (!speed || !direction) {
        return Result<void>::Failure(!speed ? speed.Error() : direction.Error());
    }

    return WriteObject<AnimationBlend>(
        registry, access, object, [&](AnimationBlend& blend) noexcept {
            blend.axes.Clear();
            if (auto ready = InitializeAnimationBlend(blend, AnimationBlendMaxAxes); !ready) {
                return ready;
            }

            blend.axes[0].name = speed.Value();
            blend.axes[0].min = 0.0f;
            blend.axes[0].max = MaxSpeed;
            blend.axes[1].name = direction.Value();
            blend.axes[1].min = -MaxDirection;
            blend.axes[1].max = MaxDirection;
            return registry.SetReference(access, object, blend.skeleton, skeleton);
        });
}

} // namespace animation_blend_self_check

Result<void> AnimationBlendWindow::FillForSelfCheck() noexcept {
    using namespace animation_blend_self_check;
    const auto skeleton =
        Create(*session_, SkeletonPath, ObjectTypeIdOf<Skeleton>(), {}, allocator_);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    EditorPackageSet& packages = session_->Packages();
    if (auto filled = FillAxes(packages.Registry(), packages.Access(), blend_, skeleton.Value());
        !filled) {
        return filled;
    }

    (void)edits_.Revision();
    uint32 speed = 0;
    for (const StringView path : ClipPaths) {
        const auto clip = Create(*session_, path, ObjectTypeIdOf<AnimationClip>(),
                                 AssetCreateInitializer::CreateLambda(
                                     [&skeleton](const AssetCreateInitArgs& args) noexcept {
                                         return FillClip(args, skeleton.Value());
                                     }),
                                 allocator_);
        if (!clip) {
            return Result<void>::Failure(clip.Error());
        }

        AnimationBlendDraftClip value;
        if (edits_.ReadClip(clip.Value(), value) != AnimationClipProblem::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 direction = 0; direction < Directions; ++direction) {
            AnimationBlendSample sample;
            sample.position = {static_cast<float>(speed) * MaxSpeed * 0.5f,
                               (static_cast<float>(direction) - 1.0f) * MaxDirection};
            auto added = edits_.Edit(
                "Add Sample",
                AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
                    const auto number = draft.AddSample(sample, value);
                    return number ? Result<void>::Success() : Result<void>::Failure(number.Error());
                }));
            if (!added) {
                return added;
            }
        }

        ++speed;
    }

    return Result<void>::Success();
}

bool AnimationBlendWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    using namespace animation_blend_self_check;
    bool passed = true;
    Expect(docks_->IsOpen(AnimationBlendGridTab) && docks_->IsOpen(AnimationBlendDetailsTab),
           "the grid and Asset Details tabs are open", passed);
    Expect(docks_->IsOpen(AnimationBlendViewportTab) &&
               docks_->IsTabWellHidden(AnimationBlendViewportTab) &&
               docks_->IsTabWellHidden(AnimationBlendGridTab),
           "the viewport is open and the tab wells of the viewport and the grid are hidden",
           passed);
    if (!context.scratchProject || !context.capture.IsBound() || !context.drawFrames.IsBound()) {
        return passed;
    }

    Expect(Status().state != AnimationBlendState::Ready, "an empty blend is not ready", passed);
    const auto filled = FillForSelfCheck();
    if (!filled) {
        Log::Error(LogEditorAnimation, "The self check could not fill the blend ({Error})",
                   ErrorCodeName(filled.Error()));
        return false;
    }

    AnimationBlendGridView& view = grid_->View();
    preview_->SetInput(Vec2d{MaxSpeed * 0.4, MaxDirection * 0.3});
    Expect(context.capture.Execute(FilledCapture), "the filled blend is captured", passed);
    Expect(edits_.Samples().Size() == SampleCount && view.TriangleCount() == TriangleCount &&
               Status().state == AnimationBlendState::Ready && shown_ == Status(),
           "nine samples make eight triangles and the tool bar shows that the blend is ready",
           passed);
    // 장면을 만들 수 없는 셸에서는 viewport가 그 까닭을 보인다.
    Expect(
        view.Preview() == preview_->Input() &&
            (!preview_->CanPlay() || preview_->Message() == AnimationBlendPreviewMessage::NoMesh),
        "the grid shows the preview point and the preview asks for a mesh", passed);

    // 이름, 맞춘 비율, 고른 표본의 값 칸이다.
    const AnimationBlendGridOptions before = grid_->Options();
    grid_->SetOptions({.showsTriangles = true, .showsNames = true, .stretches = false});
    view.Select(Optional<uint32>(SelectedSample));
    Expect(context.capture.Execute(NamesCapture) &&
               view.Selected() == Optional<uint32>(SelectedSample),
           "the selected sample and the sample names are captured", passed);
    grid_->SetOptions(before);
    view.Select({});
    return context.drawFrames.Execute() && passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
