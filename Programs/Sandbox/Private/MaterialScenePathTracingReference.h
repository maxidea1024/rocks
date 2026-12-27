#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 PA의 CPU 답이다(Docs/Design/RayScene 10.12절). 셰이더와 다른 방법으로 구한다: 광원은 입체각
// 대신 면의 넓이를 고르게 나눠 더하고, 튕긴 방향은 lobe를 고르지 않고 언제나 cosine 분포로 고른다.
//
// 사용 예:
//   const PathReferenceSurface surface{position, normal, toViewer};
//   const Vec3d light = PathReferenceLight(surface, desc);
namespace sandbox {

// DefaultLit인 표면의 한 점이다. 색과 거칠기를 정하지 않으면 M_LitConstant다. toViewer는 표면에서
// 눈으로 가는 단위 벡터다.
struct PathReferenceSurface {
    rocks::Vec3d position;
    rocks::Vec3d normal;
    rocks::Vec3d toViewer;
    rocks::Vec3d diffuse = radia_test::LitConstantDiffuse();
    rocks::Vec3d specular = radia_test::LitConstantSpecular();
    double roughness = radia_test::RadiaSceneRoughness;
    // 반사에 곱한다. 0이면 확산만 본다.
    double specularShare = 1.0;
};

// 방의 답에 담을 몫이다: 바로 보이는 표면의 것, 튕긴 뒤의 것, 튕긴 뒤에 만난 자체발광.
struct PathReferenceParts {
    bool direct = true;
    bool indirect = true;
    bool bouncedEmission = true;
};

// 산란하는 넓은 판에 cosine 분포로 들어간 빛 가운데 들어온 쪽과 반대쪽으로 나오는 비율이다.
struct PathReferenceSlab {
    rocks::Vec3d returned;
    rocks::Vec3d through;
};

// color는 표면 색, radius는 평균 자유 경로, depth는 판의 두께(cm)다. 굴절률은 1.4이고 고르게
// 산란한다. 채널마다 따로, 이끌지 않고 걷는다. 부를 때마다 값이 같다.
PathReferenceSlab PathReferenceSlabOf(const rocks::Vec3d& color, const rocks::Vec3d& radius,
                                      double depth) noexcept;

// 고르게 밝은(sky) 반구가 비추는 밝기다.
rocks::Vec3d PathReferenceSky(const PathReferenceSurface& surface,
                              const rocks::Vec3d& sky) noexcept;

// 천정에 놓인 밝은 네모가 더하는 밝기다. added는 네모의 밝기에서 둘레의 하늘을 뺀 것이다. 네모는
// PathTracingSceneSun이 놓인 텍셀 2 × 2를 bilinear로 읽은 모양이다.
rocks::Vec3d PathReferenceZenithSun(const PathReferenceSurface& surface,
                                    const rocks::Vec3d& added) noexcept;

// 가려지지 않은 광원 하나가 비추는 밝기다. 크기가 있는 광원만 받는다.
rocks::Vec3d PathReferenceLight(const PathReferenceSurface& surface,
                                const rocks::render::RenderLightDesc& light) noexcept;

// 장면 RG의 방에서 surface가 눈으로 보내는 밝기다. 자체발광과 해, 하늘과 튕긴 빛을 모두 담는다.
// 셰이더처럼 bounces번째 히트는 자체발광만 더한다. 처음 튕긴 광선이 바로 닿은 하늘은 직접광이다.
// seed가 같으면 값이 같다.
rocks::Vec3d PathReferenceRoom(const PathReferenceSurface& surface, rocks::uint32 bounces,
                               const rocks::Vec3d& sky, rocks::uint32 seed,
                               const PathReferenceParts& parts = {}) noexcept;

} // namespace sandbox
