#pragma once

#include <Core/Math/Vector3.h>
#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshIdTable.h>
#include <DynamicMesh/MeshIndexTriple.h>
#include <DynamicMesh/MeshLayerKey.h>

namespace rocks {

class DynamicMesh;

namespace detail {
struct DynamicMeshAccess;
}

// 정점마다 수 하나를 두는 층이다. 붓의 세기나 마스크에 쓴다(UE FDynamicMeshWeightAttribute). 새로
// 더한 정점은 0이고, 나누고 접고 합친 정점은 위치와 같은 비율로 섞는다. MeshAttributes에서 얻는다.
class ROCKS_DYNAMICMESH_API MeshVertexLayer {
public:
    MeshVertexLayer(MeshLayerKey, Allocator& allocator) noexcept : values_(allocator) {
    }

    // 정하지 않은 값은 0이다. 지운 정점의 값은 정해지지 않는다.
    float Get(uint32 vertex) const noexcept {
        return values_.Get(vertex);
    }

    // 거부: NotAVertex, InvalidValue(유한하지 않은 값).
    MeshEditStatus Set(uint32 vertex, float value) noexcept;

private:
    friend class MeshAttributes;
    friend class MeshChange;
    friend struct detail::DynamicMeshAccess;

    // from에서 to로 t만큼 간 값을 target에 쓴다.
    void Mix(uint32 target, uint32 from, uint32 to, double t) noexcept;
    // 세 정점의 값을 weights의 비율로 섞어 target에 쓴다.
    void Mix(uint32 target, const MeshIndexTriple& from, const Vec3d& weights) noexcept;

    const DynamicMesh* mesh_ = nullptr;
    detail::MeshIdTable<float> values_;
    uint64 version_ = 0;
};

} // namespace rocks
