#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/PolyteDisplacement.h>

// 변위 tessellation의 CPU 기준이다(Docs/Design/Polyte 9.2–9.6절 — 셰이더는
// Polyte/PolyteTessellation.rsh, PolytePatchTable.rsh, PolyteDisplacement.rsh). 나눈 결과는
// 셰이더와 정수까지 같다. 시험과 진단에만 쓴다.
namespace rocks::render::polyte_tessellation {

// 바탕 삼각형 안의 한 점이다. x + y + Z()는 늘 PolytePatchUnit이고, 셋이 차례로 바탕 꼭짓점의
// 무게다.
struct PatchPoint {
    uint32 x = 0;
    uint32 y = 0;

    ROCKS_RENDERER_API uint32 Z() const noexcept;
    // 합이 1인 무게다.
    ROCKS_RENDERER_API Vec3d Weights() const noexcept;
    bool operator==(const PatchPoint&) const noexcept = default;
};

struct PatchTriangle {
    PatchPoint corners[3];

    // 바탕 삼각형 전체다.
    static ROCKS_RENDERER_API PatchTriangle Whole() noexcept;
    // 넓이의 두 배다. 바탕과 같은 방향으로 돌면 양수다.
    ROCKS_RENDERER_API int64 Area() const noexcept;
    bool operator==(const PatchTriangle&) const noexcept = default;
};

// 꼭짓점 0–1, 1–2, 2–0 변의 토막 수다.
struct PatchFactors {
    uint32 edge01 = 1;
    uint32 edge12 = 1;
    uint32 edge20 = 1;

    uint32 Largest() const noexcept {
        const uint32 larger = edge01 > edge12 ? edge01 : edge12;
        return larger > edge20 ? larger : edge20;
    }

    bool operator==(const PatchFactors&) const noexcept = default;
};

// patch를 factors로 나눈 작은 삼각형의 수다. table은 BuildPolytePatchTable의 결과이고 factor는 1
// 이상 PolytePatchTableFactor 이하다.
ROCKS_RENDERER_API uint32 MicroTriangleCount(Span<const uint32> table,
                                             const PatchFactors& factors) noexcept;

// 그 가운데 index번째 삼각형이다. patch와 같은 방향으로 돈다.
ROCKS_RENDERER_API PatchTriangle MicroTriangle(Span<const uint32> table, const PatchTriangle& patch,
                                               const PatchFactors& factors, uint32 index) noexcept;

// 한 단계에서 factor인 변을 나누는 수다.
ROCKS_RENDERER_API uint32 SplitCount(uint32 factor) noexcept;

// 목록이 넘친 프레임을 다시 나눌 때 factor에 곱하는 배율이다. use는 필요한 수 ÷ 용량(1보다
// 크다)이다.
ROCKS_RENDERER_API float RefitScale(float use) noexcept;

// 변 하나를 몇 토막 내는가다. 셰이더 PolyteEdgeFactor와 같은 식이다.
struct EdgeFactorView {
    float nearDepth = 0.0f;
    // 거리 1 cm에 있는 1 cm의 토막 수다.
    float scale = 0.0f;
    float fadeEnd = PolyteNoDisplacementFade;
};

ROCKS_RENDERER_API uint32 EdgeFactor(const EdgeFactorView& view, const Vec3& position0,
                                     const Vec3& position1, float depth0, float depth1) noexcept;

// 다 나눈 patch 하나다. factor는 모두 PolytePatchMaxFactor 이하다.
struct FinalPatch {
    PatchTriangle triangle;
    PatchFactors factors;
};

// 바탕 삼각형 안의 두 점을 잇는 변의 factor를 준다. 두 점을 바꿔도 같은 값이어야 한다.
using EdgeFactorFunction = uint32 (*)(const PatchPoint& from, const PatchPoint& to,
                                      const void* context) noexcept;

// 바탕 삼각형을 끝까지 나눠 patches 뒤에 더한다. table은 위와 같다. 차례는 셰이더와 다를 수 있다.
// 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> TessellateTriangle(Span<const uint32> table,
                                                   EdgeFactorFunction factorOf, const void* context,
                                                   Array<FinalPatch>& patches) noexcept;

// 변위 값의 계산이다. 셰이더의 같은 이름과 같다.
ROCKS_RENDERER_API double DisplacementFade(const PolyteDisplacementRow& row, double depth) noexcept;
ROCKS_RENDERER_API double DisplacementLength(const PolyteDisplacementRow& row, double height,
                                             double fade, bool isShadow) noexcept;

// 꼭짓점의 위치와 정규화하지 않은 법선이다.
struct DisplacedCorner {
    Vec3d position;
    Vec3d normal;
};

struct DisplacedPlace {
    // 바탕 삼각형의 무게(합 1)와 민 길이다.
    Vec3d weights;
    double offset = 0.0;
};

// 무게를 섞은 자리에서 법선을 따라 민 자리다.
ROCKS_RENDERER_API Vec3d Displace(const DisplacedCorner (&corners)[3],
                                  const DisplacedPlace& place) noexcept;

// Displace의 역이다.
ROCKS_RENDERER_API DisplacedPlace FindDisplacedPlace(const DisplacedCorner (&corners)[3],
                                                     const Vec3d& position) noexcept;

} // namespace rocks::render::polyte_tessellation
