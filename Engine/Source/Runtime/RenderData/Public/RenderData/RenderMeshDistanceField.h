#pragma once

#include <Base/Types.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderStreamSource.h>

// 렌더 메시의 거리장 기술이다(Docs/Design/Renderer 37.5b절 RD2a). 다리 층(WorldIntegration)이
// 쿠킹한 거리장으로 만들고 렌더러가 atlas와 표로 올린다.
//
// 사용 예:
//   render::RenderMeshDistanceFieldDesc field;
//   field.mips = mips;                 // 0이 가장 곱다
//   field.coarsestData = lastMipBytes; // 마지막 mip의 byte
//   field.source = &source;            // part 0..mips − 2
//   mesh.distanceField = &field;
namespace rocks::render {

// 거리장 mip 수 상한, brick 한 변의 voxel 수, 그 가운데 이웃과 겹치지 않는 수, brick byte
// 수다(쿠킹과 같은 값 — Mesh/StaticMesh/MeshDistanceFieldLayout.h).
inline constexpr uint32 RenderMeshDistanceFieldMips = 3;
inline constexpr uint32 RenderMeshDistanceFieldBrickSize = 8;
inline constexpr uint32 RenderMeshDistanceFieldUniqueBrickSize = 7;
inline constexpr uint32 RenderMeshDistanceFieldBrickBytes = 512;
// 축마다의 칸 수 상한과, 표면에서 먼 칸의 값이다.
inline constexpr uint32 RenderMeshDistanceFieldMaxBricks = 1023;
inline constexpr uint32 RenderMeshDistanceFieldEmptyBrick = NumericLimits<uint32>::Max();

// mip 하나다. byte는 칸 값 표(uint32, x가 가장 빠르다)와 그 뒤의 brick이다.
struct RenderMeshDistanceFieldMip {
    // 축마다의 칸 수와 brick 수다.
    uint32 brickCountX = 0;
    uint32 brickCountY = 0;
    uint32 brickCountZ = 0;
    uint32 brickCount = 0;
    // 상자 공간 위치 → 칸 좌표다.
    Vec3 volumeToBrickScale;
    Vec3 volumeToBrickAdd;
    // 상자 공간의 부호화 폭이다(거리 = 값 × 2 × maxDistance − maxDistance, 값은 [0, 1]).
    float maxDistance = 0.0f;

    constexpr uint64 CellCount() const noexcept {
        return static_cast<uint64>(brickCountX) * brickCountY * brickCountZ;
    }

    constexpr uint64 ByteCount() const noexcept {
        return CellCount() * sizeof(uint32) +
               static_cast<uint64>(brickCount) * RenderMeshDistanceFieldBrickBytes;
    }
};

// 거리장 하나다. 상자 공간은 상자의 중심이 원점이고 가장 긴 반 크기가 1인 공간이다.
struct RenderMeshDistanceFieldDesc {
    // 거리장 상자(메시 공간 cm)다.
    Vec3d center;
    Vec3d extent;
    // 삼각형이 거의 양면이면 참이다(안과 밖을 가르지 않은 거리장).
    bool mostlyTwoSided = false;
    // mip 1–3개다. 0이 가장 곱다.
    Span<const RenderMeshDistanceFieldMip> mips;
    // 마지막(가장 거친) mip의 byte다. 렌더러가 복사한다.
    Span<const uint8> coarsestData;
    // 나머지 mip의 byte 소스다(part = mip 번호). mip이 하나면 null이어도 된다. 렌더러가
    // OnRendererReleased를 부를 때까지 산다(메시 추가가 거부돼도 부른다).
    RenderStreamSource* source = nullptr;
};

} // namespace rocks::render
