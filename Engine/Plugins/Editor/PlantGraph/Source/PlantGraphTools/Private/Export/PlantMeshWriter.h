#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshSource/MeshSource.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBoneWeights.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>
#include <PlantGraphTools/Export/PlantLeafMesh.h>

namespace rocks::plant {

// 줄기와 펼친 잎을 원본 메시에 쓴다(Docs/Design/Foliage 19.3절). 정점마다 코너 하나이고 번호가
// 같다.
class PlantMeshWriter {
public:
    // slots는 이 값을 쓰는 동안 바뀌지 않는다.
    PlantMeshWriter(Span<const PlantExportSlot> slots, MeshSource& mesh) noexcept
        : slots_(slots), mesh_(mesh), groups_(mesh.GetAllocator()), edges_(mesh.GetAllocator()),
          edgeList_(mesh.GetAllocator()) {
    }

    // 정점을 쓰기 전에 한 번 부른다. 오류: 할당 실패.
    Result<void> Begin(uint32 uvChannels, bool hasColors, bool hasWeights) noexcept;

    // 가지들을 쓴다. slots는 body.materials의 차례로 이 메시의 슬롯이다. weights는 정점마다의
    // 것이고 정적 메시면 비었다. 오류: 할당 실패.
    Result<void> AddTrunk(const PlantBody& body, Span<const uint32> slots,
                          Span<const PlantBoneWeights> weights) noexcept;

    // geometry를 지금부터 더할 잎으로 삼는다. slots는 그 메시의 슬롯마다 이 메시의 슬롯이다. 둘은
    // 다음 BeginLeaves까지 산다. 오류: 할당 실패.
    Result<void> BeginLeaves(const PlantLeafGeometry& geometry, Span<const uint32> slots) noexcept;

    // 정적 메시면 bone은 쓰지 않는다. 오류: 할당 실패.
    Result<void> AddLeaf(const PlantLeaf& leaf, uint32 bone) noexcept;

private:
    Result<uint32> GroupOf(uint32 slot) noexcept;
    Result<void> AddVertex(const Vec3& position, const Vec3& normal) noexcept;
    // 삼각형들의 변을 겹치지 않게 edgeList_에 모은다.
    Result<void> CollectEdges(Span<const uint32> indices) noexcept;
    // edgeList_의 변을 더한다. first는 색인 0의 정점이다.
    Result<void> AddEdges(uint32 first) noexcept;
    Result<void> AddTriangles(Span<const uint32> indices, uint32 first, uint32 group) noexcept;

    Span<const PlantExportSlot> slots_;
    MeshSource& mesh_;
    // 슬롯마다의 다각형 묶음이다. 아직 없으면 MeshNoIndex다.
    Array<uint32> groups_;
    HashSet<uint64> edges_;
    Array<MeshEdgeVertices> edgeList_;
    const PlantLeafGeometry* leaf_ = nullptr;
    Span<const uint32> leafSlots_;
    uint32 uvChannels_ = 0;
    uint32 normal_ = 0;
    uint32 texCoord_ = 0;
    uint32 color_ = MeshNoAttribute;
    uint32 weight_ = MeshNoAttribute;
    uint32 slotName_ = 0;
};

} // namespace rocks::plant
