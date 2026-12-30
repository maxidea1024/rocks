#pragma once

#include <Core/Containers/Array.h>
#include <RenderData/RenderSplineMeshDesc.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Polyte 자기 시험이 반지름 100 cm 구를 휘는 값이다(Docs/Design/Renderer 56.10절).
namespace sandbox {

// 활처럼 휘고 비틀며 끝이 가늘어진다. 구의 상자로 잰 Polyte culling 값이 들어 있다. mirrored면
// 단면과 구간을 뒤집고 진행 축이 y인 다른 곡선이다. 시작이 거울상이다.
rocks::render::RenderSplineMeshDesc BendPolyteTestSphere(bool mirrored) noexcept;

// 구를 x축에서 휘지 않고 그대로 두는 값이다. 고쳐서 쓴다.
rocks::render::RenderSplineMeshDesc StraightPolyteTestSphere() noexcept;

// scene의 마지막 항목을 current로 휘고 상자를 휜 구의 것으로 바꾼다. 이전 프레임은 previous다.
// 실패(할당)하면 거짓이다.
//
// 사용 예:
//   ok = AppendPolyteInstance(scene, linear, place, mesh) &&
//        AppendPolyteSpline(scene, custom, spline, spline);
//   inputs.instanceCustomData = ...custom을 올린 view...;
bool AppendPolyteSpline(rocks::Array<rocks::shader::ShaderFloat4>& scene,
                        rocks::Array<rocks::shader::ShaderFloat4>& custom,
                        const rocks::render::RenderSplineMeshDesc& current,
                        const rocks::render::RenderSplineMeshDesc& previous) noexcept;

} // namespace sandbox
