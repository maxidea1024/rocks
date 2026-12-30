#pragma once

#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

namespace rocks::detail {

// 구간의 모든 값을 비어 있는 to에 복사한다. 실패하면(OutOfMemory) to를 버린다.
inline Result<void> CopyMeshSection(const ProceduralMeshSection& from,
                                    ProceduralMeshSection& to) noexcept {
    if (auto appended = to.vertices.TryAppend(from.vertices.View()); !appended) {
        return appended;
    }

    to.collisionEnabled = from.collisionEnabled;
    to.visible = from.visible;
    return to.indices.TryAppend(from.indices.View());
}

} // namespace rocks::detail
