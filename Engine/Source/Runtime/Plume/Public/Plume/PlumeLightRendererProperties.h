#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeRendererProperties.h>

namespace rocks {

// 이미터 입자마다 점 광원을 내는 렌더러 설정이다(UE UNiagaraLightRendererProperties — Docs/Design/
// Plume/10-Renderers.ko.md 10.6절, 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절). 필드와
// 기본값은 UE 생성자·InitBindings와 같다. 머티리얼이 없다(UE GetUsedMaterials가 빈다). 광원
// 모으기는 PU7c, 렌더러 입자 광원 입력은 PUR16(PU7e)이다.
//
// 사용 예(편집 도구가 이미터 버전에 더함):
//   auto light = registry.NewObject<PlumeLightRendererProperties>(access, type, version,
//                                                                "LightRenderer");
//   // light->radiusScale = 2.0f, light->colorAdd = Vec3(0.1f, 0.0f, 0.0f)
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeLightRendererProperties final : public PlumeRendererProperties {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeLightRendererProperties(Allocator& allocator) noexcept;

    PlumeRendererSourceMode SourceMode() const noexcept override;
    Result<bool> MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                      PlumeBoundsCalculator& out,
                                      PlumeRendererBoundsNames& names) const noexcept override;
    const PlumeLightRendererProperties* AsLight() const noexcept override;
    Result<void> CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                        Array<String>& out) const noexcept override;

    // --- 광원 ---
    ROCKS_PROPERTY() PlumeRendererSourceMode sourceMode = PlumeRendererSourceMode::Particles;
    // 참이면 반경 기준 역제곱 감쇠, 거짓이면 lightExponent 지수 감쇠다.
    ROCKS_PROPERTY() bool useInverseSquaredFalloff = true;
    // 반투명 표면도 비춘다(비용이 큼).
    ROCKS_PROPERTY() bool affectsTranslucency = false;
    // MegaLights로 그린다(PUR4 계약만 — 지원하지 않는 플랫폼 경고는 PU7e).
    ROCKS_PROPERTY() bool allowMegaLights = false;
    ROCKS_PROPERTY() bool megaLightsCastShadows = false;
    // 색 alpha로 밝기를 곱한다.
    ROCKS_PROPERTY() bool alphaScalesBrightness = false;
    // 참이면 inverseExposureBlend, 거짓이면 프로젝트 기본값(PlumeRenderDefaults)이다.
    ROCKS_PROPERTY() bool overrideInverseExposureBlend = false;
    // 입자 반경 배율이다.
    ROCKS_PROPERTY() float radiusScale = 1.0f;
    // 지수 감쇠에서 lightExponent 값이 없을 때의 지수다.
    ROCKS_PROPERTY() float defaultExponent = 1.0f;
    ROCKS_PROPERTY() float specularScale = 1.0f;
    ROCKS_PROPERTY() float diffuseScale = 1.0f;
    // 광원 색에 더하는 값이다(입자가 거의 꺼질 때도 남는 빛 — UE ColorAdd).
    ROCKS_PROPERTY() Vec3 colorAdd = Vec3(0.0f, 0.0f, 0.0f);
    // 노출 보정과 섞는 비율이다(0 = 노출을 따름, 1 = 노출을 거스름).
    ROCKS_PROPERTY() float inverseExposureBlend = 0.0f;
    // 보이기 tag 값이 이것과 같은 입자만 광원을 낸다(UE도 Light만 int32).
    ROCKS_PROPERTY() int32 rendererVisibility = 0;

    // --- binding(UE 기본 이름·타입) ---
    ROCKS_PROPERTY() PlumeAttributeBinding lightRenderingEnabledBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding lightExponentBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding positionBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding colorBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding radiusBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding volumetricScatteringBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding rendererVisibilityTagBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding specularScaleBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding diffuseScaleBinding;
};

} // namespace rocks
