#pragma once

#include <Core/Text/String.h>
#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshIdTable.h>
#include <DynamicMesh/MeshLayerKey.h>
#include <Core/Math/Vector3.h>
#include <DynamicMesh/MeshIndexTriple.h>

namespace rocks {

class DynamicMesh;

// morph target 하나가 정점을 옮기는 거리를 두는 층이다(UE FDynamicMeshMorphTargetAttribute —
// Docs/Design/DynamicMesh 5.5.3절). 새로 더한 정점은 0이다. 나누고 접고 합친 정점은 위치와 같은
// 비율로 섞는다. MeshAttributes에서 얻는다.
class ROCKS_DYNAMICMESH_API MeshMorphLayer {
public:
    MeshMorphLayer(MeshLayerKey, Allocator& allocator) noexcept
        : name_(allocator), values_(allocator) {
    }

    // 층의 이름이다. 이름을 바꾸거나 층이 없어질 때까지 유효하다.
    StringView Name() const noexcept {
        return name_.View();
    }

    // 정하지 않은 값은 0이다. 지운 정점의 값은 정해지지 않는다.
    Vec3 Get(uint32 vertex) const noexcept {
        return values_.Get(vertex);
    }

    // 거부: NotAVertex, InvalidValue(유한하지 않은 값).
    MeshEditStatus Set(uint32 vertex, const Vec3& value) noexcept;

private:
    friend class MeshAttributes;
    friend class MeshChange;

    // from에서 to로 t만큼 간 값을 target에 쓴다.
    void Mix(uint32 target, uint32 from, uint32 to, double t) noexcept;
    // 세 정점의 값을 weights의 비율로 섞어 target에 쓴다.
    void Mix(uint32 target, const MeshIndexTriple& from, const Vec3d& weights) noexcept;

    String name_;
    const DynamicMesh* mesh_ = nullptr;
    detail::MeshIdTable<Vec3> values_;
    uint64 version_ = 0;
};

} // namespace rocks
