#pragma once

#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshIdTable.h>
#include <DynamicMesh/MeshLayerKey.h>

namespace rocks {

class DynamicMesh;

namespace detail {
struct DynamicMeshAccess;
}

// 삼각형마다 번호 하나를 두는 층이다: 머티리얼 번호, 다각형이나 고른 면의 묶음(UE
// FDynamicMeshMaterialAttribute, FDynamicMeshPolygroupAttribute). 새로 더한 삼각형은 0이고, 나눈
// 삼각형은 원래 삼각형의 값을 물려받는다. MeshAttributes에서 얻는다.
class ROCKS_DYNAMICMESH_API MeshTriangleLayer {
public:
    MeshTriangleLayer(MeshLayerKey, Allocator& allocator) noexcept : values_(allocator) {
    }

    // 정하지 않은 값은 0이다. 지운 삼각형의 값은 정해지지 않는다.
    uint32 Get(uint32 triangle) const noexcept {
        return values_.Get(triangle);
    }

    // 거부: NotATriangle.
    MeshEditStatus Set(uint32 triangle, uint32 value) noexcept;

private:
    friend class MeshAttributes;
    friend class MeshChange;
    friend struct detail::DynamicMeshAccess;

    const DynamicMesh* mesh_ = nullptr;
    detail::MeshIdTable<uint32> values_;
    uint64 version_ = 0;
};

} // namespace rocks
