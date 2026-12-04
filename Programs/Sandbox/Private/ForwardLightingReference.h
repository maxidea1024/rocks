#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>

namespace sandbox {

// DefaultLit 표면 값이다(머티리얼 출력 — UE GBuffer 고전 칸).
struct ReferenceSurface {
    rocks::Vec3d baseColor;
    double metallic = 0.0;
    double specular = 0.5;
    double roughness = 0.5;
    rocks::Vec3d emissive;
};

// Forward+ 직접광의 CPU 참조다(Docs/Design/Renderer 24.5절 RS1d — Engine/Shaders/Private/Lighting/
// ForwardLighting.rsh와 같은 식을 double로: UE
// DefaultLitBxDF·SpecularGGX·EnergyNormalization·SphereMaxNoH·
// SphereHorizonCosWrap·GetLocalLightAttenuation). lights는 렌더러에 보낸 desc 그대로(world 위치),
// position은 world 위치, normal·toCamera는 단위 벡터다. lighting channel 0(bit 0)이 없는 광원은
// 빼고 grid는 보지 않는다 (모든 광원 — grid는 보수적이라 같은 결과다). 반환은 직접광만이다(emissive
// 제외).
rocks::Vec3d
ReferenceDirectLighting(const ReferenceSurface& surface, const rocks::Vec3d& position,
                        const rocks::Vec3d& normal, const rocks::Vec3d& toCamera,
                        rocks::Span<const rocks::render::RenderLightDesc> lights) noexcept;

} // namespace sandbox
