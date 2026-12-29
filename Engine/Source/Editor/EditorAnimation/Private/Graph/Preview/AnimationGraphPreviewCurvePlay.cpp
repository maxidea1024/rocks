#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreview.h"

#include "../../EditorAnimationLog.h"

#include <AnimationRuntime/CurveValue.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 캐릭터의 커브를 덮고 읽는 일이다(Docs/Design/AnimationGraph 27.6절).
namespace rocks::editor {

void AnimationGraphPreview::GiveCurves(SkeletalMeshComponent& mesh,
                                       const SkinnedMeshShared& shared) noexcept {
    const bool isNeverUsed = sentCurves_ == 0 && curves_.IsEmpty();
    if (isNeverUsed || (sentCurves_ == curves_.Revision() && curvesMesh_ == shared.generation)) {
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다. 메시마다 이름의 pool이 다를 수 있다.
    sentCurves_ = curves_.Revision();
    curvesMesh_ = shared.generation;
    NamePool* const documentNames = assets_->Packages().Registry().Names();
    NamePool* const meshNames = panel_->NamesOf(mesh);
    Array<CurveValue> given(allocator_);
    Result<void> sent = documentNames != nullptr && meshNames != nullptr
                            ? curves_.Write(*documentNames, *meshNames, given)
                            : Result<void>::Failure(ErrorCode::NotReady);
    if (sent) {
        const Array<CurveValue>& list = given;
        sent = mesh.DebugOverrideCurves(list.View());
    }

    if (!sent) {
        Log::Error(LogEditorAnimation,
                   "The curves of the preview of the animation graph {Asset} could not be "
                   "overridden ({Error})",
                   args_.asset, ErrorCodeName(sent.Error()));
    }
}

void AnimationGraphPreview::OverrideCurve(Name curve, float value) noexcept {
    if (auto set = curves_.Set(curve, value); !set) {
        Log::Error(LogEditorAnimation,
                   "A curve of the preview of the animation graph {Asset} could not be overridden "
                   "({Error})",
                   args_.asset, ErrorCodeName(set.Error()));
        return;
    }

    RequestRedraw();
}

void AnimationGraphPreview::ReleaseCurve(Name curve) noexcept {
    curves_.Remove(curve);
    RequestRedraw();
}

void AnimationGraphPreview::ReleaseCurves() noexcept {
    curves_.Clear();
    RequestRedraw();
}

void AnimationGraphPreview::VisitCharacter(const CharacterVisitor& visitor) const noexcept {
    if (!panel_ || !panel_->HasScene()) {
        return;
    }

    const auto visit = [this, &visitor](const SkeletalMeshComponent& mesh) noexcept {
        if (NamePool* const names = panel_->NamesOf(mesh)) {
            visitor.Execute(mesh, *names);
        }
    };

    // 닿지 못하면 보일 것이 없다. 프레임마다 불리므로 알리지 않는다.
    if (!IsFollowing()) {
        (void)Preview()->Scene()->GetWorld().With<SkeletalMeshComponent>(
            Preview()->Character(),
            [&visit](SkeletalMeshComponent& mesh) noexcept { visit(mesh); });
    } else if (args_.visitFollowed.IsBound()) {
        (void)args_.visitFollowed.Execute(AnimationGraphFollowedVisitor::CreateLambda(
            [&visit](const SkeletalMeshComponent& mesh, StringView) noexcept { visit(mesh); }));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
