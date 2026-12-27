#pragma once

#include "SkeletonPoseSource.h"

namespace rocks {

class NamePool;
class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::editor {

class MeshPreview;

// 스킨 메시 미리보기의 자세를 읽는다(Docs/Design/MeshEditor 17.5절 2). 관절의 이름은 names의
// 것이다. preview와 names는 이 객체보다 오래 산다.
class PreviewSkeletonReader final : public SkeletonPoseSource {
public:
    PreviewSkeletonReader(const MeshPreview& preview, NamePool& names) noexcept
        : preview_(preview), names_(names) {
    }

    Result<void> Read(SkeletonPose& pose) const noexcept override;

private:
    Result<void> ReadFrom(const SkeletalMeshComponent& component,
                          SkeletonPose& pose) const noexcept;
    // 자세를 더한 본의 기준 자리까지 읽는다. pose에는 component의 관절이 이미 있다.
    static Result<void> ReadPlaces(const SkeletalMeshComponent& component,
                                   SkeletonPose& pose) noexcept;

    const MeshPreview& preview_;
    NamePool& names_;
};

} // namespace rocks::editor
