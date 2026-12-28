#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SparseArray.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshIdRange.h>
#include <DynamicMesh/MeshIdTable.h>
#include <DynamicMesh/MeshIndexPair.h>
#include <DynamicMesh/MeshIndexTriple.h>
#include <DynamicMesh/MeshLayerKey.h>
#include <DynamicMesh/MeshOverlayBlend.h>

namespace rocks {

namespace detail {
struct DynamicMeshAccess;
}

class DynamicMesh;
struct MeshCompactMap;
struct MeshEdgeCollapse;
struct MeshEdgeFlip;
struct MeshEdgeSplit;
struct MeshTrianglePoke;

// 코너 값 층에서 값의 타입과 상관없는 부분이다. 값은 MeshOverlay<Value>로 읽고 쓴다.
//
// 값은 원소(element)에 담고, 삼각형마다 원소 번호 셋을 둔다. 한 정점을 쓰는 삼각형들이 같은 원소를
// 쓰면 값이 이어지고, 모서리의 두 삼각형이 다른 원소를 쓰면 그 모서리가 이음매다. 원소는 쓰이는
// 동안 정점 하나에만 속한다. 쓰는 삼각형이 없어지면 원소도 없어진다. AddElement로 더하고 아직 쓰지
// 않은 원소는 남는다. 삼각형은 원소 셋을 모두 갖거나 하나도 갖지 않는다.
//
// 메시를 고치면 층도 함께 바뀐다(Docs/Design/DynamicMesh 5.5.1절).
// 수명: 층은 MeshAttributes가 갖는다. 그 층을 없애거나 메시를 대입·CopyFrom·ReadDynamicMesh·파괴할
// 때까지 포인터가 유효하다.
class ROCKS_DYNAMICMESH_API MeshOverlayBase {
    struct Element {
        // 쓰는 삼각형이 없으면 InvalidMeshId다.
        uint32 vertex = InvalidMeshId;
        uint32 useCount = 0;
        // 정점을 나누는 동안만 쓴다. 원래 원소와 그 사본이 서로를 가리킨다.
        uint32 link = InvalidMeshId;
    };

    // 두 삼각형이 vertex의 원소를 함께 쓸지 묻는 함수다. context는 부르는 쪽의 함수 객체다.
    using ShareTest = bool (*)(const void* context, uint32 vertex, uint32 first,
                               uint32 second) noexcept;

public:
    using ElementIdRange = MeshIdRange<Element>;

    MeshOverlayBase(const MeshOverlayBase&) = delete;
    MeshOverlayBase& operator=(const MeshOverlayBase&) = delete;

    // ---- 원소 ----

    uint32 ElementCount() const noexcept {
        return static_cast<uint32>(elements_.Size());
    }

    uint32 ElementIdLimit() const noexcept {
        return static_cast<uint32>(elements_.MaxIndex());
    }

    bool IsElement(uint32 element) const noexcept {
        return elements_.IsValidIndex(element);
    }

    ElementIdRange Elements() const noexcept {
        return ElementIdRange(elements_);
    }

    // 원소가 속한 정점이다. 아직 쓰지 않은 원소면 InvalidMeshId다.
    uint32 ElementVertex(uint32 element) const noexcept {
        return elements_[element].vertex;
    }

    uint32 ElementUseCount(uint32 element) const noexcept {
        return elements_[element].useCount;
    }

    // 아직 쓰지 않은 원소를 지우고 그 수를 준다.
    uint32 RemoveUnusedElements() noexcept;

    // ---- 삼각형 ----

    bool IsTriangleSet(uint32 triangle) const noexcept {
        return corners_.Get(triangle)[0] != InvalidMeshId;
    }

    // 삼각형의 정점과 같은 차례의 원소 셋이다. 값이 없으면 모두 InvalidMeshId다.
    MeshIndexTriple TriangleElements(uint32 triangle) const noexcept {
        return corners_.Get(triangle);
    }

    // 삼각형이 vertex에서 쓰는 원소다. 값이 없거나 vertex가 이 삼각형에 없으면 InvalidMeshId다.
    uint32 ElementAt(uint32 triangle, uint32 vertex) const noexcept;

    // 삼각형이 쓸 원소를 정한다. 할당하지 않는다. 거부: NotATriangle, NotAnElement,
    // ElementOfOtherVertex(다른 정점에서 이미 쓰거나 같은 원소를 두 번 주었다).
    MeshEditStatus SetTriangle(uint32 triangle, const MeshIndexTriple& elements) noexcept;

    // 삼각형의 값을 없앤다. 거부: NotATriangle.
    MeshEditStatus UnsetTriangle(uint32 triangle) noexcept;

    // 원소와 삼각형의 값을 모두 없앤다.
    void Clear() noexcept;

    // ---- 이음매 ----

    // 두 삼각형이 다른 원소를 쓰거나 한쪽에만 값이 있는지다. 경계 모서리와 양쪽 모두 값이 없는
    // 모서리는 아니다(UE는 경계도 이음매로 본다).
    bool IsSeamEdge(uint32 edge) const noexcept;

    // 이음매인데 한쪽 끝에서는 두 삼각형이 같은 원소를 쓰는지다. 이음매가 끝나는 모서리다.
    bool IsSeamEndEdge(uint32 edge) const noexcept;

    // 이음매 모서리에 닿거나, 원소를 둘 이상 갖는지다.
    bool IsSeamVertex(uint32 vertex) const noexcept;

    // vertex에 속한 원소를 겹치지 않게 번호 차례로 준다. elements를 비우고 채운다. 오류: allocator
    // 오류.
    Result<void> VertexElements(uint32 vertex, Array<uint32>& elements) const noexcept;

    // ---- 만들기. 실패하면 층은 그대로다 ----

    // 모든 원소를 버리고 정점마다 하나씩 다시 만든다(UE CreatePerVertex). 값은 모두 0이므로 이어서
    // SetValue로 채운다. 삼각형이 없는 정점에는 만들지 않는다. 오류: allocator 오류.
    //
    // 사용 예(위에서 내려다본 UV):
    //   if (auto created = uv.CreatePerVertex(); !created) { return created; }
    //   for (uint32 element : uv.Elements()) {
    //       const Vec3d& position = mesh.Position(uv.ElementVertex(element));
    //       (void)uv.SetValue(element, Vec2(position.x / size, position.y / size));
    //   }
    Result<void> CreatePerVertex() noexcept;

    // 모든 원소를 버리고, 정점 둘레에서 이웃한 두 삼각형이 원소를 함께 쓸지 물어 다시 만든다(UE
    // CreateFromPredicate). canShare는 bool(uint32 vertex, uint32 first, uint32 second) noexcept다.
    // 모서리로 이어지지 않은 부채꼴은 함께 쓰지 않는다. 값은 모두 0이다. 오류: allocator 오류.
    template <typename CanShare>
    Result<void> CreateFromPredicate(const CanShare& canShare) noexcept {
        static_assert(noexcept(canShare(0u, 0u, 0u)));
        return CreateShared(
            &canShare,
            [](const void* context, uint32 vertex, uint32 first, uint32 second) noexcept -> bool {
                return (*static_cast<const CanShare*>(context))(vertex, first, second);
            });
    }

    // 모든 원소를 버리고 코너마다 준 묶음대로 다시 만든다. 다른 층이나 파일에서 이음매를 옮길 때
    // 쓴다. groups[triangle * 3 + corner]가 원소의 번호가 된다. 값을 주지 않을 삼각형은 셋 모두
    // InvalidMeshId다. 값은 모두 0이다. 오류: groups의 크기가 삼각형 끝 번호의 세 배가 아니거나,
    // 없는 삼각형이나 세 코너의 일부에만 묶음이 있거나, 묶음 번호가 groupCount 이상이거나, 한
    // 묶음을 두 정점이 쓰거나, 쓰지 않는 묶음이 있으면 InvalidArgument, 그 밖은 allocator 오류다.
    Result<void> CreateFromCorners(Span<const uint32> groups, uint32 groupCount) noexcept;

    // element를 쓰는 삼각형 가운데 준 것만 값이 같은 새 원소로 옮긴다. 모두 옮기면 element는
    // 없어진다. 거부: NotAnElement, NotATriangle, InvalidValue(비어 있거나 element를 쓰지 않는
    // 삼각형이 있다).
    MeshEditStatus SplitElement(uint32 element, Span<const uint32> triangles,
                                uint32& created) noexcept;

    // remove를 쓰는 삼각형이 모두 keep을 쓴다. 할당하지 않는다. 거부: NotAnElement,
    // InvalidValue(같은 원소다), ElementOfOtherVertex(정점이 다르거나 쓰지 않는 원소다).
    MeshEditStatus MergeElements(uint32 keep, uint32 remove) noexcept;

    // 한 정점에서 서로 이어지지 않은 삼각형들이 원소를 나눠 쓰면 묶음마다 하나로 나눈다(UE
    // SplitBowties). 오류: allocator 오류.
    Result<void> SplitBowties() noexcept;

protected:
    MeshOverlayBase(Allocator& allocator, uint32 componentCount, MeshOverlayBlend blend) noexcept;
    ~MeshOverlayBase() noexcept = default;

    const float* Components(uint32 element) const noexcept;
    Result<uint32> AddComponents(const float* values) noexcept;
    MeshEditStatus SetComponents(uint32 element, const float* values) noexcept;

private:
    friend class MeshAttributes;
    friend class MeshChange;
    friend struct detail::DynamicMeshAccess;

    // ---- 메시가 부르는 것(MeshOverlayEdit.cpp). 자리는 미리 잡아 두었으므로 실패하지 않는다 ----

    Result<void> ReserveTriangles(usize capacity) noexcept;
    MeshEditStatus ReserveElements(uint32 count) noexcept;
    // 번호가 이 값 미만인 원소의 자리를 모두 잡는다.
    MeshEditStatus ReserveElementIds(usize limit) noexcept;
    bool CanFlip(uint32 edge) const noexcept;
    bool CanCollapse(uint32 edge) const noexcept;
    void OnRemoveTriangle(uint32 triangle) noexcept;
    void OnReverseTriangle(uint32 triangle) noexcept;
    void OnSplitEdge(const MeshEdgeSplit& split) noexcept;
    void OnFlipEdge(const MeshEdgeFlip& flip) noexcept;
    void OnPokeTriangle(const MeshTrianglePoke& poke) noexcept;
    void OnCollapseEdge(const MeshEdgeCollapse& collapse) noexcept;
    void OnSplitVertex(uint32 vertex, uint32 newVertex) noexcept;
    // remove에 속한 원소를 keep에 넘긴다. from에 든 원소는 to의 것으로 바꾼다. 메시가 두 정점을
    // 합치기 전에 부른다.
    void OnMergeVertex(uint32 keep, uint32 remove, const MeshIndexPair& from = {},
                       const MeshIndexPair& to = {}) noexcept;
    void OnCompact(const MeshCompactMap& map) noexcept;
    MeshEditStatus ReserveAppend(const MeshOverlayBase& other) noexcept;
    void OnAppend(const MeshOverlayBase& other, uint32 vertexStart, uint32 triangleStart,
                  uint32 triangleLimit) noexcept;

    // ---- 안쪽 도구 ----

    Result<void> CreateShared(const void* context, ShareTest canShare) noexcept;
    // 삼각형이 없는 같은 꼴의 층에서 원소를 모두 가져온다.
    void Adopt(MeshOverlayBase& built) noexcept;
    // 모서리의 두 끝에서 두 삼각형이 같은 원소를 쓰는지다. 두 삼각형에 모두 값이 있을 때만 부른다.
    void CompareSides(uint32 edge, bool& sameFirst, bool& sameSecond) const noexcept;
    uint32 SlotOf(const MeshIndexTriple& corners, uint32 vertex) const noexcept;
    // 자리를 잡아 둔 원소를 더한다. 값은 정해지지 않는다.
    uint32 AddReservedElement(uint32 vertex) noexcept;
    void ReplaceCorner(uint32 triangle, uint32 slot, uint32 element) noexcept;
    void Release(uint32 element) noexcept;
    float* MutableComponents(uint32 element) noexcept;
    void CopyComponents(uint32 target, uint32 source) noexcept;
    // sources를 weights대로 섞어 target에 쓴다. target이 sources에 들어 있어도 된다.
    void Mix(uint32 target, Span<const uint32> sources, Span<const double> weights) noexcept;

    const DynamicMesh* mesh_ = nullptr;
    SparseArray<Element> elements_;
    // 원소마다 componentCount_개다. 길이는 원소의 용량을 따른다.
    Array<float> components_;
    detail::MeshIdTable<MeshIndexTriple> corners_;
    usize triangleCapacity_ = 0;
    uint64 version_ = 0;
    uint32 componentCount_ = 0;
    MeshOverlayBlend blend_ = MeshOverlayBlend::Linear;
};

} // namespace rocks
