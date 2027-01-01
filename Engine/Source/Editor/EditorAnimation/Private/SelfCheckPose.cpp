#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SelfCheckPose.h"

#include "Preview/AnimationPreview.h"

#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <Object/NativeClass.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>

namespace rocks::editor {

Optional<Quat> ReadSelfCheckLastBone(const AnimationPreview& preview) noexcept {
    Optional<Quat> rotation;
    EditorPreviewScene* const scene = preview.Scene();
    if (scene == nullptr) {
        return rotation;
    }

    (void)scene->GetWorld().With<SkeletalMeshComponent>(
        preview.Character(), [&rotation](SkeletalMeshComponent& mesh) noexcept {
            const SkeletalMeshPoseView pose = mesh.PoseView();
            if (pose.IsReady() && !pose.component.IsEmpty()) {
                rotation = pose.component[pose.component.Size() - 1].rotation;
            }
        });
    return rotation;
}

float SelfCheckTurnDegrees(const AnimationPreview& preview, const Quat& rest) noexcept {
    const Optional<Quat> now = ReadSelfCheckLastBone(preview);
    if (!now) {
        return 0.0f;
    }

    const float cosine = math::Min(math::Abs(Dot(*now, rest)), 1.0f);
    return math::RadiansToDegrees(2.0f * math::Acos(cosine));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
