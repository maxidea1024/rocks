#pragma once

#include "MeshDrawSource.h"

namespace rocks::editor {

class MeshPreview;

// 정적 메시 미리보기가 그리는 메시를 읽는다(Docs/Design/MeshEditor 16.6절 2). preview는 이 객체보다
// 오래 산다.
class PreviewMeshReader final : public MeshDrawSource {
public:
    explicit PreviewMeshReader(const MeshPreview& preview) noexcept : preview_(preview) {
    }

    Optional<MeshDrawInfo> Info() const noexcept override;
    Result<void> ReadGeometry(MeshDrawGeometry& out) const noexcept override;
    Result<void> ReadCollision(MeshCollisionTriangles& out) const noexcept override;
    bool IsTwoSided(uint32 material) const noexcept override;

private:
    const MeshPreview& preview_;
};

} // namespace rocks::editor
