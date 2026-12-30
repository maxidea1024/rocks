#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeRibbonDrawDirection.h>
#include <Plume/PlumeRibbonFacingMode.h>
#include <Plume/PlumeRibbonShapeCustomVertex.h>
#include <Plume/PlumeRibbonShapeMode.h>
#include <Plume/PlumeRibbonTessellationMode.h>
#include <Plume/PlumeRibbonUvSettings.h>
#include <Plume/PlumeUserParameterBinding.h>

namespace rocks {

// 이미터 입자를 이어 띠(ribbon)로 그리는 렌더러 설정이다(UE UNiagaraRibbonRendererProperties —
// Docs/Design/Plume/10-Renderers.ko.md 10.4절, 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md
// 10.14.2절). 필드와 기본값은 UE 생성자·InitBindings와 같다. 소스 모드가 없다(늘 Particles). 이전
// 프레임 binding 넷은 저장하지 않고 원 binding에서 만든다(PUD198).
//
// 사용 예(편집 도구가 이미터 버전에 더함):
//   auto ribbon = registry.NewObject<PlumeRibbonRendererProperties>(access, type, version,
//                                                                  "RibbonRenderer");
//   // ribbon->material = 꼬리 머티리얼, ribbon->shape = PlumeRibbonShapeMode::Tube
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeRibbonRendererProperties final : public PlumeRendererProperties {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeRibbonRendererProperties(Allocator& allocator) noexcept;

    Result<bool> MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                      PlumeBoundsCalculator& out,
                                      PlumeRendererBoundsNames& names) const noexcept override;
    const PlumeRibbonRendererProperties* AsRibbon() const noexcept override;
    Result<void> CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                        Array<String>& out) const noexcept override;
    Result<void> CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                           Array<String>& out) const noexcept override;

    // 이전 프레임 값을 읽는 원 binding 넷이다(UE ENiagaraRibbonVFLayout Prev* 순서 — Position·
    // RibbonWidth·RibbonFacing·RibbonTwist).
    static constexpr usize PreviousBindingCount = 4;
    // 너비 나눔 수 범위다(UE GetWidthSegmentationCount).
    static constexpr int32 MinWidthSegmentationCount = 1;
    static constexpr int32 MaxWidthSegmentationCount = 16;
    const PlumeAttributeBinding* PreviousSource(usize index) const noexcept;

    // 쓸 때의 너비 나눔 수다([1, 16]로 자름 — UE GetWidthSegmentationCount).
    int32 WidthSegmentationCountClamped() const noexcept;

    // --- 머티리얼 ---
    // 그릴 머티리얼이다(사용 대상 PlumeRibbon이 있어야 한다 — 검사는 PU7e).
    ROCKS_PROPERTY() ObjectRef<MaterialBase> material;
    // 유효한 User 머티리얼 값이 있으면 material보다 먼저 쓴다(UE MaterialUserParamBinding).
    ROCKS_PROPERTY() PlumeUserParameterBinding materialUserParamBinding;
    ROCKS_PROPERTY() PlumeRendererMaterialParameters materialParameters;

    // --- UV ---
    ROCKS_PROPERTY() PlumeRibbonUvSettings uv0Settings;
    ROCKS_PROPERTY() PlumeRibbonUvSettings uv1Settings;

    // --- 그리기 ---
    ROCKS_PROPERTY() PlumeRibbonFacingMode facingMode = PlumeRibbonFacingMode::Screen;
    // 그릴 리본 수 상한이다(0이면 상한 없음 — PU7b).
    ROCKS_PROPERTY() int32 maxNumRibbons = 0;
    ROCKS_PROPERTY() PlumeRibbonDrawDirection drawDirection = PlumeRibbonDrawDirection::FrontToBack;
    // GPU 시뮬레이션이 리본 초기 자료를 만든다(UE bUseGPUInit — PU9).
    ROCKS_PROPERTY() bool useGpuInit = false;
    // 잇기 순서가 없으면 Particles.UniqueID로 잇는다(UE bLinkOrderUseUniqueID — 편집 칸 없는 저장
    // 필드).
    ROCKS_PROPERTY() bool linkOrderUseUniqueId = true;
    ROCKS_PROPERTY() bool castShadows = true;
#if ROCKS_WITH_EDITOR_DATA
    // 거짓이면 편집기 선택(hit proxy)에 그리지 않는다.
    ROCKS_PROPERTY(EditorOnly) bool includeInHitProxy = true;
#endif

    // --- 모양 ---
    ROCKS_PROPERTY() PlumeRibbonShapeMode shape = PlumeRibbonShapeMode::Plane;
    // 접는 곳에서 단면을 정확히 돌린다(UE bEnableAccurateGeometry).
    ROCKS_PROPERTY() bool enableAccurateGeometry = false;
    ROCKS_PROPERTY() bool useMaterialBackfaceCulling = false;
    ROCKS_PROPERTY() bool useGeometryNormals = true;
    // Plane 단면의 너비 나눔 수다(쓸 때 [1, 16] — WidthSegmentationCountClamped).
    ROCKS_PROPERTY() int32 widthSegmentationCount = 1;
    ROCKS_PROPERTY() int32 multiPlaneCount = 2;
    ROCKS_PROPERTY() int32 tubeSubdivisions = 3;
    ROCKS_PROPERTY() Array<PlumeRibbonShapeCustomVertex> customVertices;

    // --- tessellation ---
    ROCKS_PROPERTY()
    PlumeRibbonTessellationMode tessellationMode = PlumeRibbonTessellationMode::Automatic;
    ROCKS_PROPERTY() float curveTension = 0.0f;
    ROCKS_PROPERTY() int32 tessellationFactor = 16;
    ROCKS_PROPERTY() bool useConstantFactor = false;
    // 이 각도(도)보다 크게 꺾이는 곳을 나눈다.
    ROCKS_PROPERTY() float tessellationAngle = 15.0f;
    ROCKS_PROPERTY() bool screenSpaceTessellation = true;

    // --- binding(UE 기본 이름·타입) ---
    ROCKS_PROPERTY() PlumeAttributeBinding positionBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding colorBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding velocityBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding normalizedAgeBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding ribbonTwistBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding ribbonWidthBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding ribbonFacingBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding ribbonIdBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding ribbonLinkOrderBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding materialRandomBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterialBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial1Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial2Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial3Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding ribbonUvDistanceBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding u0OverrideBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding v0RangeOverrideBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding u1OverrideBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding v1RangeOverrideBinding;
};

} // namespace rocks
