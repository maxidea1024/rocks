#pragma once

#include <Core/Text/String.h>
#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshIdTable.h>
#include <DynamicMesh/MeshLayerKey.h>
#include <Core/Math/Vector3.h>
#include <DynamicMesh/MeshBoneWeights.h>
#include <DynamicMesh/MeshIndexTriple.h>

namespace rocks {

class DynamicMesh;

// 정점마다 따르는 본을 두는 층이다(UE FDynamicMeshVertexSkinWeightsAttribute —
// Docs/Design/DynamicMesh 5.5.3절). 이름이 빈 층이 스킨 메시의 기본 가중치이고 나머지는 프로필이다.
// 새로 더한 정점은 비어 있다. 나누고 접고 합친 정점은 위치와 같은 비율로 섞는다.
// MeshAttributes에서 얻는다.
class ROCKS_DYNAMICMESH_API MeshSkinLayer {
public:
    MeshSkinLayer(MeshLayerKey, Allocator& allocator) noexcept
        : name_(allocator), values_(allocator) {
    }

    // 층의 이름이다. 이름을 바꾸거나 층이 없어질 때까지 유효하다.
    StringView Name() const noexcept {
        return name_.View();
    }

    // 정하지 않은 값은 비어 있다. 지운 정점의 값은 정해지지 않는다.
    MeshBoneWeights Get(uint32 vertex) const noexcept {
        return values_.Get(vertex);
    }

    // 거부: NotAVertex.
    MeshEditStatus Set(uint32 vertex, const MeshBoneWeights& value) noexcept;

private:
    friend class MeshAttributes;
    friend class MeshChange;

    // from에서 to로 t만큼 간 값을 target에 쓴다.
    void Mix(uint32 target, uint32 from, uint32 to, double t) noexcept;
    // 세 정점의 값을 weights의 비율로 섞어 target에 쓴다.
    void Mix(uint32 target, const MeshIndexTriple& from, const Vec3d& weights) noexcept;

    String name_;
    const DynamicMesh* mesh_ = nullptr;
    detail::MeshIdTable<MeshBoneWeights> values_;
    uint64 version_ = 0;
};

} // namespace rocks
