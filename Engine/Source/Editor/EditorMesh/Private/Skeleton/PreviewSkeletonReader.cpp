#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PreviewSkeletonReader.h"

#include "../Preview/MeshPreview.h"

#include <Core/Move.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonPoseReading.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

Result<void> PreviewSkeletonReader::Read(SkeletonPose& pose) const noexcept {
    auto read = preview_.VisitSkeletalMesh(MeshPreview::SkeletalMeshVisitor::CreateLambda(
        [this, &pose](const SkeletalMeshComponent& component) noexcept {
            return ReadSkeletonPose(component, names_, pose);
        }));
    if (read) {
        return read;
    }

    pose.Clear();
    // 로드 전이다.
    return read.Error() == ErrorCode::NotReady ? Result<void>::Success() : Move(read);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
