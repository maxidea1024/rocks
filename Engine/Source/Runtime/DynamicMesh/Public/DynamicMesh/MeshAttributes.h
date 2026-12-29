#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <DynamicMesh/MeshOverlay.h>
#include <DynamicMesh/MeshTriangleLayer.h>
#include <DynamicMesh/MeshVertexLayer.h>

namespace rocks {

namespace detail {
struct DynamicMeshAccess;
}

struct MeshAppendOffsets;

// DynamicMesh의 속성 층을 모두 갖는다(UE FDynamicMeshAttributeSet — Docs/Design/DynamicMesh 5.5절).
// 처음에는 층이 하나도 없고, 쓸 것만 켠다. DynamicMesh::Attributes()로 얻는다. 메시를 고치면 켜 둔
// 층이 모두 함께 바뀐다.
//
// 오류: 층을 켜는 함수는 할당에 실패하면 아무것도 바꾸지 않는다. 이미 켠 층을 다시 켜면 그대로
// 둔다. 수명: 층을 끄거나 메시를 대입·CopyFrom·ReadDynamicMesh·파괴할 때까지 층의 포인터가
// 유효하다. 다른 층을 켜고 꺼도 된다.
class ROCKS_DYNAMICMESH_API MeshAttributes {
public:
    static constexpr uint32 MaxUvLayers = 8;

    MeshAttributes(const MeshAttributes&) = delete;
    MeshAttributes& operator=(const MeshAttributes&) = delete;

    // UV 층의 수를 정한다. 늘린 층에는 값이 없다. 줄이면 뒤의 층부터 없앤다. 오류: MaxUvLayers보다
    // 크면 InvalidArgument, 그 밖은 allocator 오류다.
    Result<void> SetUvLayerCount(uint32 count) noexcept;
    // 삼각형 묶음 층의 수를 정한다. 오류: allocator 오류.
    Result<void> SetGroupLayerCount(uint32 count) noexcept;
    // 정점 가중치 층의 수를 정한다. 오류: allocator 오류.
    Result<void> SetWeightLayerCount(uint32 count) noexcept;

    Result<void> EnableNormals() noexcept;
    Result<void> EnableTangents() noexcept;
    Result<void> EnableColors() noexcept;
    Result<void> EnableMaterialIds() noexcept;
    void DisableNormals() noexcept;
    void DisableTangents() noexcept;
    void DisableColors() noexcept;
    void DisableMaterialIds() noexcept;

    uint32 UvLayerCount() const noexcept {
        return static_cast<uint32>(uvs_.Size());
    }

    uint32 GroupLayerCount() const noexcept {
        return static_cast<uint32>(groups_.Size());
    }

    uint32 WeightLayerCount() const noexcept {
        return static_cast<uint32>(weights_.Size());
    }

    // 아래는 모두 층이 없으면 nullptr이다.
    MeshUvOverlay* UvLayer(uint32 layer) noexcept {
        return layer < uvs_.Size() ? uvs_[layer].Get() : nullptr;
    }

    const MeshUvOverlay* UvLayer(uint32 layer) const noexcept {
        return layer < uvs_.Size() ? uvs_[layer].Get() : nullptr;
    }

    MeshNormalOverlay* Normals() noexcept {
        return normals_.Get();
    }

    const MeshNormalOverlay* Normals() const noexcept {
        return normals_.Get();
    }

    MeshTangentOverlay* Tangents() noexcept {
        return tangents_.Get();
    }

    const MeshTangentOverlay* Tangents() const noexcept {
        return tangents_.Get();
    }

    MeshColorOverlay* Colors() noexcept {
        return colors_.Get();
    }

    const MeshColorOverlay* Colors() const noexcept {
        return colors_.Get();
    }

    MeshTriangleLayer* MaterialIds() noexcept {
        return materials_.Get();
    }

    const MeshTriangleLayer* MaterialIds() const noexcept {
        return materials_.Get();
    }

    MeshTriangleLayer* GroupLayer(uint32 layer) noexcept {
        return layer < groups_.Size() ? groups_[layer].Get() : nullptr;
    }

    const MeshTriangleLayer* GroupLayer(uint32 layer) const noexcept {
        return layer < groups_.Size() ? groups_[layer].Get() : nullptr;
    }

    MeshVertexLayer* WeightLayer(uint32 layer) noexcept {
        return layer < weights_.Size() ? weights_[layer].Get() : nullptr;
    }

    const MeshVertexLayer* WeightLayer(uint32 layer) const noexcept {
        return layer < weights_.Size() ? weights_[layer].Get() : nullptr;
    }

private:
    friend class DynamicMesh;
    friend class MeshChange;
    friend struct detail::DynamicMeshAccess;

    // 켜 둔 층이다.
    struct LayerSet {
        uint32 uvs = 0;
        uint32 groups = 0;
        uint32 weights = 0;
        bool normals = false;
        bool tangents = false;
        bool colors = false;
        bool materials = false;

        friend bool operator==(const LayerSet&, const LayerSet&) noexcept = default;
    };

    // UV 층 자리 뒤에 법선, 접선, 색이 온다.
    static constexpr uint32 OverlaySlots = MaxUvLayers + 3;

    explicit MeshAttributes(Allocator& allocator) noexcept
        : uvs_(allocator), groups_(allocator), weights_(allocator) {
    }

    MeshAttributes(MeshAttributes&&) noexcept = default;
    MeshAttributes& operator=(MeshAttributes&&) noexcept = default;

    // 층을 내준 뒤 남은 값을 비운다. 그대로 두면 빈 메시가 새 층에 옛 메시만큼 자리를 잡는다.
    void OnMovedFrom() noexcept {
        vertexCapacity_ = 0;
        triangleCapacity_ = 0;
    }

    // 층과 값이 바뀔 때마다 는다.
    uint64 Version() const noexcept;
    void SetMesh(const DynamicMesh* mesh) noexcept;

    // 번호가 이 값 미만인 정점과 삼각형의 자리를 모든 층에 잡는다. 나중에 켜는 층도 이만큼 잡는다.
    MeshEditStatus Reserve(usize vertexCapacity, usize triangleCapacity) noexcept;
    // 코너 값 층마다 원소를 count개 더할 자리를 잡는다.
    MeshEditStatus ReserveElements(uint32 count) noexcept;

    bool CanFlip(uint32 edge) const noexcept;
    bool CanCollapse(uint32 edge) const noexcept;

    // 아래는 메시를 고친 바로 뒤에 부른다. OnCollapseEdge와 OnMergeVertex만 없어질 정점의 둘레를
    // 보므로 고치기 직전에 부른다. 자리를 잡아 두었으므로 실패하지 않는다.
    void OnAddVertex(uint32 vertex) noexcept;
    void OnAddTriangle(uint32 triangle) noexcept;
    void OnRemoveTriangle(uint32 triangle) noexcept;
    // 정점이 바뀐 삼각형이다. 코너 값만 없앤다.
    void OnSetTriangle(uint32 triangle) noexcept;
    void OnReverseTriangle(uint32 triangle) noexcept;
    void OnSplitEdge(const MeshEdgeSplit& split) noexcept;
    void OnFlipEdge(const MeshEdgeFlip& flip) noexcept;
    void OnPokeTriangle(const MeshTrianglePoke& poke) noexcept;
    void OnCollapseEdge(const MeshEdgeCollapse& collapse) noexcept;
    void OnMergeVertex(uint32 keep, uint32 remove, double t) noexcept;
    void OnSplitVertex(uint32 vertex, uint32 newVertex) noexcept;
    void OnClear() noexcept;
    void OnCompact(const MeshCompactMap& map) noexcept;

    LayerSet Layers() const noexcept;
    // slot은 OverlaySlots 미만이다. 층이 없으면 nullptr이다.
    MeshOverlayBase* OverlayAt(uint32 slot) const noexcept;
    // 0은 머티리얼 번호이고 그 뒤가 묶음 층이다. 층이 없으면 nullptr이다.
    MeshTriangleLayer* TriangleLayerAt(uint32 slot) const noexcept;
    // wanted에 있고 여기 없는 층을 added에 만들고, AdoptLayers가 옮길 자리를 잡는다. 이 층들은
    // 그대로다.
    MeshEditStatus PrepareLayers(const LayerSet& wanted, MeshAttributes& added) noexcept;
    // PrepareLayers 뒤 AdoptLayers가 slot에 둘 층이다. 이미 있던 층이면 그 층이다.
    MeshOverlayBase* PreparedOverlayAt(uint32 slot, const MeshAttributes& added) const noexcept;
    // kept에 없는 층을 끈다. kept의 층은 모두 켜져 있어야 한다.
    void DropLayers(const LayerSet& kept) noexcept;

    // other를 붙일 자리를 잡고, 여기 없는 층을 added에 만든다. 이 층들은 그대로다.
    MeshEditStatus PrepareAppend(const MeshAttributes& other, MeshAttributes& added) noexcept;
    void AdoptLayers(MeshAttributes& added) noexcept;
    void OnAppend(const MeshAttributes& other, const MeshAppendOffsets& offsets, uint32 vertexLimit,
                  uint32 triangleLimit) noexcept;

    template <typename Visit>
    void ForEachOverlay(Visit&& visit) const noexcept;
    template <typename Visit>
    void ForEachTriangleLayer(Visit&& visit) const noexcept;
    template <typename Visit>
    void ForEachVertexLayer(Visit&& visit) const noexcept;

    // 층 하나를 만들고 자리를 잡는다.
    template <typename Layer, typename... Args>
    Result<UniquePtr<Layer>> MakeLayer(Args&&... args) noexcept;
    template <typename Layer, typename... Args>
    Result<void> Enable(UniquePtr<Layer>& slot, Args&&... args) noexcept;
    template <typename Layer>
    void Disable(UniquePtr<Layer>& slot) noexcept;
    template <typename Layer, typename... Args>
    Result<void> SetLayerCount(Array<UniquePtr<Layer>>& layers, uint32 count,
                               Args&&... args) noexcept;

    const DynamicMesh* mesh_ = nullptr;
    Array<UniquePtr<MeshUvOverlay>> uvs_;
    UniquePtr<MeshNormalOverlay> normals_;
    UniquePtr<MeshTangentOverlay> tangents_;
    UniquePtr<MeshColorOverlay> colors_;
    UniquePtr<MeshTriangleLayer> materials_;
    Array<UniquePtr<MeshTriangleLayer>> groups_;
    Array<UniquePtr<MeshVertexLayer>> weights_;
    usize vertexCapacity_ = 0;
    usize triangleCapacity_ = 0;
    // 켜고 끈 횟수와 없앤 층의 버전을 더한 값이다.
    uint64 version_ = 0;
};

} // namespace rocks
