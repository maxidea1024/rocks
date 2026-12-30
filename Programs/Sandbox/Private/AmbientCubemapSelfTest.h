#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>

namespace sandbox {

// ambient cubemap 합성 self-test(Docs/Design/Renderer 52.9절 TLV4b, Sandbox
// --renderer-self-test)다. 렌더러 없이 그래프에 합성 pass(AmbientCubemapCompositePixel)를 넣고 장면
// 색을 readback해 CPU 참조와 대조한다: 알려진 GBuffer 4 × 3 픽셀(하늘·Unlit·DefaultLit
// 거칠기·metallic·AO·F0 0 갈래, SubsurfaceProfile, ClearCoat 둘(NoV 1·0.8), Subsurface, Hair), 산란
// 켬·끔 view 둘, 시험 cube 둘(mip마다 고른 색 — 확산 mip·specular mip 보간을 드러낸다), 항목 둘의
// 가산(앞 장면 색 위 One·One), 빈 cube 항목 InvalidArgument. PreintegratedGF는 고른 상수
// 표다(bilinear 표본이 정확하다). 반투명 조명 볼륨 주입은 TranslucencyLightingVolumeSelfTest가 같은
// 시험 cube로 본다. 활성 엔진 셰이더 집합 (shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunAmbientCubemapChecks(const char* name, rocks::graphics::Device& device,
                                      rocks::Allocator& allocator) noexcept;

// 시험 cube(RGBA16Float)의 폭과 mip 수(64 → 7)다.
inline constexpr rocks::uint32 AmbientTestCubeWidth = 64;
inline constexpr rocks::uint32 AmbientTestCubeMips = 7;

// 시험 cube의 색이다: mip 0–5는 mip마다 모든 texel이 같은 색, 마지막 1×1 mip은 face마다 다른
// 색(+X, −X, +Y, −Y, +Z, −Z)이다. 값은 half로 정확한 값이다.
struct AmbientTestCube {
    rocks::Vec3d mipColors[AmbientTestCubeMips - 1];
    rocks::Vec3d faceColors[6];
};

// scale배 시험 cube 색이다(scale은 2의 거듭제곱이라 half로 정확하다).
AmbientTestCube MakeAmbientTestCube(double scale) noexcept;

// 마지막 mip 여섯 face의 평균(UE ComputeAmbientCubemapAvgColor의 CPU 참조)이다.
rocks::Vec3d AmbientTestCubeAverage(const AmbientTestCube& cube) noexcept;

// 시험 cube를 그래프에 만들고 mip 사슬을 올린다. 오류: 그래프·할당 오류.
rocks::Result<rocks::render::GraphTexture>
UploadAmbientTestCube(rocks::render::RenderGraph& graph, rocks::Allocator& allocator,
                      const AmbientTestCube& cube) noexcept;

} // namespace sandbox
