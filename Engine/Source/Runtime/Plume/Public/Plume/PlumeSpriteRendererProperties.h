#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeCutoutOpacitySource.h>
#include <Plume/PlumeCutoutVertexCount.h>
#include <Plume/PlumeGpuTranslucentLatency.h>
#include <Plume/PlumePixelCoverageMode.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSortMode.h>
#include <Plume/PlumeSortPrecision.h>
#include <Plume/PlumeSpriteAlignment.h>
#include <Plume/PlumeSpriteFacing.h>
#include <Plume/PlumeUserParameterBinding.h>
#include <Texture/Texture.h>

namespace rocks {

// 이미터 입자를 카메라를 보는 사각형(sprite)으로 그리는 렌더러 설정이다(UE
// UNiagaraSpriteRendererProperties — Docs/Design/Plume/10-Renderers.ko.md 10.3절, 10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.2절). 필드와 기본값은 UE 생성자·InitBindings와 같다. 이전
// 프레임 binding 여덟은 저장하지 않고 원 binding에서 만든다(PUD198 — PlumeMakePreviousBinding).
//
// 사용 예(편집 도구가 이미터 버전에 더함):
//   auto sprite = registry.NewObject<PlumeSpriteRendererProperties>(access, type, version,
//                                                                  "SpriteRenderer");
//   // sprite->material = 불꽃 머티리얼, sprite->sortMode = PlumeSortMode::ViewDepth
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeSpriteRendererProperties final : public PlumeRendererProperties {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeSpriteRendererProperties(Allocator& allocator) noexcept;

    PlumeRendererSourceMode SourceMode() const noexcept override;
    Result<bool> MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                      PlumeBoundsCalculator& out,
                                      PlumeRendererBoundsNames& names) const noexcept override;
    const PlumeSpriteRendererProperties* AsSprite() const noexcept override;
    Result<void> CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                        Array<String>& out) const noexcept override;
    Result<void> CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                           Array<String>& out) const noexcept override;

    // 이전 프레임 값을 읽는 원 binding 여덟이다(UE PrevPositionBinding… 순서 — Position·Velocity·
    // SpriteRotation·SpriteSize·SpriteFacing·SpriteAlignment·CameraOffset·PivotOffset).
    static constexpr usize PreviousBindingCount = 8;
    const PlumeAttributeBinding* PreviousSource(usize index) const noexcept;

    // --- 머티리얼 ---
    // 그릴 머티리얼이다(사용 대상 PlumeSprite가 있어야 한다 — 10.8절, 검사는 PU6d).
    ROCKS_PROPERTY() ObjectRef<MaterialBase> material;
    // 유효한 User 머티리얼 값이 있으면 material보다 먼저 쓴다(UE MaterialUserParamBinding).
    ROCKS_PROPERTY() PlumeUserParameterBinding materialUserParamBinding;
    ROCKS_PROPERTY() PlumeRendererMaterialParameters materialParameters;

    // --- 그리기 ---
    ROCKS_PROPERTY() PlumeRendererSourceMode sourceMode = PlumeRendererSourceMode::Particles;
    ROCKS_PROPERTY() PlumeSpriteAlignment alignment = PlumeSpriteAlignment::Automatic;
    ROCKS_PROPERTY() PlumeSpriteFacing facing = PlumeSpriteFacing::Automatic;
    // macro UV가 반복되는 world 반지름(cm — UE MacroUVRadius).
    ROCKS_PROPERTY() float macroUvRadius = 0.0f;
    // pivot binding이 없을 때의 pivot(UV 공간, 왼쪽 위 (0, 0) — UE PivotInUVSpace).
    ROCKS_PROPERTY() Vec2d pivotInUvSpace = Vec2d(0.5, 0.5);
    ROCKS_PROPERTY() bool removeHmdRollInVr = false;
    ROCKS_PROPERTY() bool castShadows = true;
#if ROCKS_WITH_EDITOR_DATA
    // 거짓이면 편집기 선택(hit proxy)에 그리지 않는다.
    ROCKS_PROPERTY(EditorOnly) bool includeInHitProxy = true;
#endif
    ROCKS_PROPERTY()
    PlumeGpuTranslucentLatency gpuTranslucentLatency = PlumeGpuTranslucentLatency::ProjectDefault;
    ROCKS_PROPERTY() PlumePixelCoverageMode pixelCoverageMode = PlumePixelCoverageMode::Automatic;
    // pixel coverage 색 보정 섞기(1 = 전부, 0 = 없음).
    ROCKS_PROPERTY() float pixelCoverageBlend = 1.0f;
    // FaceCameraDistanceBlend가 카메라 평면·카메라 위치로 다 바뀌는 거리(cm).
    ROCKS_PROPERTY() float minFacingCameraBlendDistance = 0.0f;
    ROCKS_PROPERTY() float maxFacingCameraBlendDistance = 0.0f;

    // --- 정렬 ---
    ROCKS_PROPERTY() PlumeSortMode sortMode = PlumeSortMode::None;
    ROCKS_PROPERTY() bool sortOnlyWhenTranslucent = true;
    ROCKS_PROPERTY() PlumeSortPrecision sortPrecision = PlumeSortPrecision::Default;

    // --- SubUV ---
    // SubUV 가로 수·세로 수(UE SubImageSize).
    ROCKS_PROPERTY() Vec2d subImageSize = Vec2d(1.0, 1.0);
    // SubImageIndex 소수부로 이웃 프레임을 섞는다(UE bSubImageBlend).
    ROCKS_PROPERTY() bool subImageBlend = true;

    // --- 보이기 ---
    ROCKS_PROPERTY() bool enableCameraDistanceCulling = false;
    ROCKS_PROPERTY() float minCameraDistance = 0.0f;
    ROCKS_PROPERTY() float maxCameraDistance = 1000.0f;
    // 보이기 tag 값이 이것과 같은 입자만 그린다(UE RendererVisibility).
    ROCKS_PROPERTY() uint32 rendererVisibility = 0;

    // --- binding(UE 기본 이름·타입) ---
    ROCKS_PROPERTY() PlumeAttributeBinding positionBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding colorBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding velocityBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding spriteRotationBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding spriteSizeBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding spriteFacingBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding spriteAlignmentBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding subImageIndexBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterialBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial1Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial2Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial3Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding cameraOffsetBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding uvScaleBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding pivotOffsetBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding materialRandomBinding;
    // custom 정렬 값이다(UE 기본 Particles.Age).
    ROCKS_PROPERTY() PlumeAttributeBinding customSortingBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding normalizedAgeBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding rendererVisibilityTagBinding;

#if ROCKS_WITH_EDITOR_DATA
    // --- cutout(쿠킹 입력 — PU6b) ---
    // 머티리얼 opacity mask(없으면 opacity) 텍스처로 외곽을 계산한다.
    ROCKS_PROPERTY(EditorOnly) bool useMaterialCutoutTexture = false;
    // SubUV를 나누지 않고 텍스처 전체를 한 프레임으로 계산한다.
    ROCKS_PROPERTY(EditorOnly) bool cutoutIgnoreSubUv = false;
    ROCKS_PROPERTY(EditorOnly) ObjectRef<Texture2D> cutoutTexture;
    ROCKS_PROPERTY(EditorOnly) PlumeCutoutVertexCount boundingMode = PlumeCutoutVertexCount::Eight;
    ROCKS_PROPERTY(EditorOnly)
    PlumeCutoutOpacitySource opacitySourceMode = PlumeCutoutOpacitySource::Alpha;
    // 이 값보다 큰 불투명도가 외곽 안에 든다.
    ROCKS_PROPERTY(EditorOnly) float alphaThreshold = 0.1f;
#endif

    // --- 쿠킹 결과 ---
    // cutout 정점(sprite 평면 UV — SubUV 프레임 순, 프레임마다 4·8개). 비면 사각형이다(PU6b).
    ROCKS_PROPERTY() Array<Vec2> cutoutVertices;
};

} // namespace rocks
