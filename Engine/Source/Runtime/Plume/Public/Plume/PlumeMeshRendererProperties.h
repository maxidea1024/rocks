#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeGpuTranslucentLatency.h>
#include <Plume/PlumeMeshFacingMode.h>
#include <Plume/PlumeMeshLockedAxisSpace.h>
#include <Plume/PlumeMeshMaterialOverride.h>
#include <Plume/PlumeMeshRendererMesh.h>
#include <Plume/PlumeMeshStaticSwitchMaterial.h>
#include <Plume/PlumeParameterBinding.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSortMode.h>
#include <Plume/PlumeSortPrecision.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 이미터 입자마다 정적 메시를 그리는 렌더러 설정이다(UE UNiagaraMeshRendererProperties —
// Docs/Design/Plume/10-Renderers.ko.md 10.5절,
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절). 필드와 기본값은 UE 생성자·InitBindings와
// 같다. 이전 프레임 binding 다섯은 저장하지 않고 원 binding에서 만든다(PUD198). static bool로 만든
// 머티리얼 인스턴스(UE MICOverrideMaterials)는 쿠킹이 staticSwitchMaterials에 넣는다(PU7e5b).
//
// 사용 예(편집 도구가 이미터 버전에 더함):
//   auto mesh = registry.NewObject<PlumeMeshRendererProperties>(access, type, version,
//                                                              "MeshRenderer");
//   // Borrow 안에서: renderer.InitNewRendererDefaults(registry, access) → meshes 원소 하나
//   // mesh->meshes[0].mesh = 돌 메시, mesh->facingMode = PlumeMeshFacingMode::Velocity
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeMeshRendererProperties final : public PlumeRendererProperties {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeMeshRendererProperties(Allocator& allocator) noexcept;

    PlumeRendererSourceMode SourceMode() const noexcept override;
    Result<bool> MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                      PlumeBoundsCalculator& out,
                                      PlumeRendererBoundsNames& names) const noexcept override;
    const PlumeMeshRendererProperties* AsMesh() const noexcept override;
    Result<void> CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                        Array<String>& out) const noexcept override;
    Result<void> CollectPreviousAttributes(const PlumeRendererBindingContext& context,
                                           Array<String>& out) const noexcept override;

    // 이전 프레임 값을 읽는 원 binding 다섯이다(UE ENiagaraMeshVFLayout Prev* 순서 — Position·
    // Scale·MeshOrientation·CameraOffset·Velocity).
    static constexpr usize PreviousBindingCount = 5;
    const PlumeAttributeBinding* PreviousSource(usize index) const noexcept;

    // 새로 만든 렌더러의 기본 메시 원소 하나를 넣는다(UE InitBindings의 Meshes.AddDefaulted —
    // UE도 새 객체에만 부르고 로드한 객체엔 부르지 않는다). StructRefArray 원소는 Registry로만 넣을
    // 수 있어 생성자가 아니라 만든 쪽이 이 객체의 Borrow를 쥔 채 부른다. meshes가 비어 있지 않으면
    // 아무것도 하지 않는다.
    // 오류: ObjectRegistry::AddElement의 오류.
    Result<void> InitNewRendererDefaults(ObjectRegistry& registry,
                                         const ObjectAccessContext& access) noexcept;

    // --- 메시 ---
    // 그릴 메시 목록이다(Particles.MeshIndex로 고른다).
    ROCKS_PROPERTY() StructRefArray<PlumeMeshRendererMesh> meshes;
    // 메시 배열 포트 binding이다(빈 이름 — 포트는 PU15).
    ROCKS_PROPERTY() PlumeParameterBinding meshesBinding;

    // --- 머티리얼 ---
    // 참이면 overrideMaterials가 메시 섹션 머티리얼을 덮어쓴다(UE bOverrideMaterials — 표시 이름
    // "Enable Material Overrides").
    ROCKS_PROPERTY(DisplayName = "Enable Material Overrides") bool enableMaterialOverrides = false;
    ROCKS_PROPERTY() StructRefArray<PlumeMeshMaterialOverride> overrideMaterials;
    ROCKS_PROPERTY() PlumeRendererMaterialParameters materialParameters;
    // static bool 머티리얼 바꿈이다(UE MICOverrideMaterials). 시스템 쿠킹 처리기만 쿠킹 사본에
    // 채우고 편집 패키지에서는 늘 비어 있다(10.21-Pu7eRenderConnection.ko.md 10.21.6절).
    ROCKS_PROPERTY() StructRefArray<PlumeMeshStaticSwitchMaterial> staticSwitchMaterials;

    // --- 그리기 ---
    ROCKS_PROPERTY() PlumeRendererSourceMode sourceMode = PlumeRendererSourceMode::Particles;
    ROCKS_PROPERTY() PlumeMeshFacingMode facingMode = PlumeMeshFacingMode::Default;
    // 메시 방향을 lockedAxis에 고정한다(UE bLockedAxisEnable).
    ROCKS_PROPERTY() bool lockedAxisEnable = false;
    ROCKS_PROPERTY() Vec3d lockedAxis = Vec3d(0.0, 0.0, 1.0);
    ROCKS_PROPERTY()
    PlumeMeshLockedAxisSpace lockedAxisSpace = PlumeMeshLockedAxisSpace::Simulation;
    // GPU 이미터 경계 계산 때 메시 경계 배율이다.
    ROCKS_PROPERTY() Vec3d meshBoundsScale = Vec3d(1.0, 1.0, 1.0);
    ROCKS_PROPERTY()
    PlumeGpuTranslucentLatency gpuTranslucentLatency = PlumeGpuTranslucentLatency::ProjectDefault;
    ROCKS_PROPERTY() bool castShadows = true;
#if ROCKS_WITH_EDITOR_DATA
    // 거짓이면 편집기 선택(hit proxy)에 그리지 않는다.
    ROCKS_PROPERTY(EditorOnly) bool includeInHitProxy = true;
#endif

    // --- 정렬 ---
    ROCKS_PROPERTY() PlumeSortMode sortMode = PlumeSortMode::None;
    ROCKS_PROPERTY() bool sortOnlyWhenTranslucent = true;
    ROCKS_PROPERTY() PlumeSortPrecision sortPrecision = PlumeSortPrecision::Default;

    // --- SubUV ---
    ROCKS_PROPERTY() Vec2d subImageSize = Vec2d(1.0, 1.0);
    ROCKS_PROPERTY() bool subImageBlend = true;

    // --- 보이기 ---
    ROCKS_PROPERTY() bool enableFrustumCulling = false;
    ROCKS_PROPERTY() bool enableCameraDistanceCulling = false;
    ROCKS_PROPERTY() float minCameraDistance = 0.0f;
    ROCKS_PROPERTY() float maxCameraDistance = 1000.0f;
    // 보이기 tag 값이 이것과 같은 입자만 그린다(UE RendererVisibility).
    ROCKS_PROPERTY() uint32 rendererVisibility = 0;

    // --- binding(UE 기본 이름·타입) ---
    ROCKS_PROPERTY() PlumeAttributeBinding positionBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding colorBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding velocityBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding meshOrientationBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding scaleBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding subImageIndexBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterialBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial1Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial2Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding dynamicMaterial3Binding;
    ROCKS_PROPERTY() PlumeAttributeBinding materialRandomBinding;
    // custom 정렬 값이다(UE 기본 Particles.Age).
    ROCKS_PROPERTY() PlumeAttributeBinding customSortingBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding normalizedAgeBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding cameraOffsetBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding rendererVisibilityTagBinding;
    ROCKS_PROPERTY() PlumeAttributeBinding meshIndexBinding;

    // --- flipbook ---
    // 참이면 편집기가 firstFlipbookFrame부터 메시 목록을 다시 만든다(UE bEnableMeshFlipbook —
    // PU7d).
    ROCKS_PROPERTY() bool enableMeshFlipbook = false;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) ObjectRef<StaticMesh> firstFlipbookFrame;
    // 다음 프레임 메시 이름 접미 형식이다({frame_number}가 번호로 바뀐다).
    ROCKS_PROPERTY(EditorOnly) String flipbookSuffixFormat;
    ROCKS_PROPERTY(EditorOnly) uint32 flipbookSuffixNumDigits = 1;
    ROCKS_PROPERTY(EditorOnly) uint32 numFlipbookFrames = 1;
#endif
};

} // namespace rocks
