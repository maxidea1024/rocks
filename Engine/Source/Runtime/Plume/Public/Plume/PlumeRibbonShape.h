#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeRibbonShapeMode.h>
#include <Plume/PlumeRibbonShapeVertex.h>

namespace rocks {

// Ribbon 렌더러 하나의 단면이다(UE FNiagaraRibbonShapeGeometryData의 CPU 값 — Docs/Design/Plume/
// 10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.3절). PlumeBuildRibbonShape가 채운다.
// - shape: 실제로 만든 단면(범위 밖 자산은 Plane).
// - sliceVertices: 단면 정점(UE NumVerticesInSlice = Size()).
// - slicePairs: 이웃 단면을 잇는 사각형마다 단면 정점 번호 둘(UE SliceTriangleToVertexIds —
//   짝수 길이).
// - trianglesPerSegment: 구간 하나의 삼각형 수(= slicePairs.Size()).
// - disableBackfaceCulling: 뒷면도 그린다(파이프라인 상태 — FU13b drawBackFaces).
// - flipNormalToView: 카메라 반대쪽 법선을 뒤집는다(정밀하지 않은 MultiPlane).
//
// 사용 예:
//   PlumeRibbonShape shape(allocator);
//   if (auto built = PlumeBuildRibbonShape(ribbon, shape); !built) { return built.Error(); }
//
// 수명: 배열은 allocator에서 빌린다. 이동만 된다.
struct ROCKS_PLUME_API PlumeRibbonShape {
    explicit PlumeRibbonShape(Allocator& allocator) noexcept
        : sliceVertices(allocator), slicePairs(allocator) {
    }

    PlumeRibbonShapeMode shape = PlumeRibbonShapeMode::Plane;
    Array<PlumeRibbonShapeVertex> sliceVertices;
    Array<uint32> slicePairs;
    int32 trianglesPerSegment = 0;
    bool disableBackfaceCulling = false;
    bool flipNormalToView = false;

    // 배열을 비우고 칸을 기본값으로 둔다(용량은 둔다).
    void Clear() noexcept;
};

} // namespace rocks
