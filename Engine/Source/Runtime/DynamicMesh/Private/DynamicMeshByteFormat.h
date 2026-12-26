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

// 식별 값, 버전, UV 층 수(1 byte), 켠 층(1 byte), 0(2 byte), 묶음 층 수, 가중치 층 수다.
inline constexpr usize MeshBytesHeaderSize = 20;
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

// 헤더의 켠 층이다.
enum MeshBytesLayerBits : uint8 {
    MeshBytesNormals = 1u << 0,
    MeshBytesTangents = 1u << 1,
    MeshBytesColors = 1u << 2,
    MeshBytesMaterials = 1u << 3,
    MeshBytesAllLayers = (1u << 4) - 1,
};

constexpr usize MeshIdMaskBytes(uint32 limit) noexcept {
    return (usize{limit} + 7) / 8;
}

} // namespace rocks::detail
