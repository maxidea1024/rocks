#pragma once

#include "DynamicMeshAccess.h"

// WriteDynamicMesh와 ReadDynamicMesh가 함께 쓰는 배치다(Docs/Design/DynamicMesh 6.2절). 배치를
// 바꾸면 MeshBytesVersion을 올린다.
//
//   헤더, 번호 표 셋(정점, 모서리, 삼각형), 정점, 모서리, 삼각형, 코너 값 층들, 삼각형 층들, 정점
//   층들
namespace rocks::detail {

// "RDMH"다.
inline constexpr uint32 MeshBytesSignature = 0x484D'4452u;
inline constexpr uint32 MeshBytesVersion = 1;
// 이름이 있는 층(스킨 가중치, morph)이 있을 때만 쓰는 판이다. 헤더 뒤에 두 층의 수가 오고, 맨 끝에
// 그 층들이 온다. 그런 층이 없는 메시의 byte는 판 1 그대로다.
inline constexpr uint32 MeshBytesNamedVersion = 2;

// 식별 값, 버전, UV 층 수(1 byte), 켠 층(1 byte), 0(2 byte), 묶음 층 수, 가중치 층 수다.
inline constexpr usize MeshBytesHeaderSize = 20;
// 판 2의 스킨 층 수와 morph 층 수다.
inline constexpr usize MeshBytesNamedCountsSize = 8;
// 끝 번호와 수다. 빈 번호가 있으면 쓰는 번호의 비트가 뒤에 온다.
inline constexpr usize MeshIdTableSize = 8;

inline constexpr usize MeshPositionBytes = 24;
// 첫 모서리, 모서리 수, 삼각형 수다.
inline constexpr usize MeshVertexLinkBytes = 12;
// 정점 둘, 삼각형 둘, 다음 모서리 둘, 앞 모서리 둘이다.
inline constexpr usize MeshEdgeBytes = 32;
// 정점 셋과 모서리 셋이다.
inline constexpr usize MeshTriangleBytes = 24;
// 정점과 쓰는 삼각형 수다.
inline constexpr usize MeshElementLinkBytes = 8;
// 삼각형 하나의 원소 셋이다.
inline constexpr usize MeshCornerBytes = 12;
// 삼각형 층과 정점 층은 값의 수로 시작한다. 요소가 없는 메시에서도 층 수를 믿을 수 있게 한다.
inline constexpr usize MeshLayerHeaderSize = 4;
inline constexpr usize MeshLayerValueBytes = 4;
// 이름이 있는 층은 이름의 길이, 이름, 값의 수, 값의 차례다.
inline constexpr usize MeshNamedLayerHeaderSize = 8;
// 본 번호와 가중치(u16) 12쌍이다. 쓰지 않는 쌍은 0이다.
inline constexpr usize MeshSkinValueBytes = 48;
inline constexpr usize MeshMorphValueBytes = 12;

// 층은 빈 번호에도 자리를 둔다. byte에는 없는 이 자리의 합이 이보다 크면 쓰지도 읽지도 않는다. 빈
// 번호가 많고 층도 많다고 적힌 작은 byte가 메모리를 모두 잡지 못하게 한다.
inline constexpr uint64 MeshMaxEmptyLayerBytes = uint64{256} << 20;

// 헤더의 켠 층이다.
enum MeshBytesLayerBits : uint8 {
    MeshBytesNormals = 1u << 0,
    MeshBytesTangents = 1u << 1,
    MeshBytesColors = 1u << 2,
    MeshBytesMaterials = 1u << 3,
    MeshBytesAllLayers = (1u << 4) - 1,
};

// 정한 양에서 차례로 뺀다. 모자란 적이 있으면 IsEnough가 거짓이다. 큰 수를 곱해도 넘치지 않는다.
class MeshByteBudget {
public:
    explicit constexpr MeshByteBudget(uint64 left) noexcept : left_(left) {
    }

    constexpr void Spend(uint64 count, uint64 size) noexcept {
        if (count == 0 || size == 0) {
            return;
        }

        if (count > left_ / size) {
            enough_ = false;
            return;
        }

        left_ -= count * size;
    }

    constexpr bool IsEnough() const noexcept {
        return enough_;
    }

private:
    uint64 left_;
    bool enough_ = true;
};

// 켠 층의 수다. 삼각형 층은 머티리얼 번호와 묶음이다.
struct MeshLayerCounts {
    uint32 overlays = 0;
    uint64 triangleLayers = 0;
    uint64 vertexLayers = 0;
    uint64 skinLayers = 0;
    uint64 morphLayers = 0;
};

// 층의 빈 자리가 MeshMaxEmptyLayerBytes 안에 드는지다. 인자는 빈 번호의 수다.
constexpr bool AreEmptyLayerSlotsAllowed(const MeshLayerCounts& layers, uint32 emptyTriangles,
                                         uint32 emptyVertices) noexcept {
    MeshByteBudget budget(MeshMaxEmptyLayerBytes);
    budget.Spend(emptyTriangles, uint64{layers.overlays} * MeshCornerBytes);
    budget.Spend(emptyTriangles, layers.triangleLayers * MeshLayerValueBytes);
    budget.Spend(emptyVertices, layers.vertexLayers * MeshLayerValueBytes);
    budget.Spend(emptyVertices, layers.skinLayers * MeshSkinValueBytes);
    budget.Spend(emptyVertices, layers.morphLayers * MeshMorphValueBytes);
    return budget.IsEnough();
}

constexpr usize MeshIdMaskBytes(uint32 limit) noexcept {
    return (usize{limit} + 7) / 8;
}

} // namespace rocks::detail
