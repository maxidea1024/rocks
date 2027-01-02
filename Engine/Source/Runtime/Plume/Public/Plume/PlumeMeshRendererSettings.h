#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeGpuTranslucentLatency.h>
#include <Plume/PlumeMeshEntrySettings.h>
#include <Plume/PlumeMeshFacingMode.h>
#include <Plume/PlumeMeshLockedAxisSpace.h>
#include <Plume/PlumeMeshMaterialSwap.h>
#include <Plume/PlumeMeshOverrideSettings.h>
#include <Plume/PlumeRendererMotionVectorSetting.h>
#include <Plume/PlumeRendererSourceMode.h>
#include <Plume/PlumeSortMode.h>
#include <Plume/PlumeSortPrecision.h>

namespace rocks {

// Mesh 렌더러 설정 가운데 실행 중에 읽는 값의 사본이다(UE FNiagaraRendererMeshes 생성자가 복사하는
// 필드 — Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.5절).
// PlumeMakeMeshRendererSettings가 채우고 실행 설정 PlumeRuntimeMeshRenderer.settings가 갖는다.
// - lockedAxis: 정규화한 축이다(길이 1e-4 이하면 (0, 0, 1) — PUD240).
// - sortPrecision·gpuTranslucentLatency: 저장 값 그대로다(프로젝트 기본값 풀이는 PU7e — UE
//   bSortHighPrecision·bGpuLowLatencyTranslucency). 정밀 motion vector(UE bAccurateMotionVectors)는
//   layout PreciseMotionVectors()가 이미 풀었다.
// - includeInHitProxy: 편집 데이터가 없는 빌드에서는 참이다(UE 쿠킹 기본값 — 10.21.2절).
// - motionVectorSetting: 렌더러 공통 필드(UE MotionVectorSetting, NR:346 — Disable이면 묶음이
//   velocity를 쓰지 않는다, 10.21.2절·PUD468).
// - staticSwitchMaterials: 쿠킹이 넣은 static bool 머티리얼 바꿈의 handle 쌍이다(10.21.6절 PU7e5b —
//   편집 패키지에서는 빔).
// 나머지는 PlumeMeshRendererProperties의 같은 이름 필드다(overrides는 overrideMaterials).
//
// 사용 예:
//   PlumeMeshRendererSettings settings(allocator);
//   if (auto made = PlumeMakeMeshRendererSettings(mesh, index, "Fire", label, names, settings);
//       !made) {
//       return made;
//   }
//
// 수명: 원소 문자열은 allocator에서 빌린다.
struct PlumeMeshRendererSettings {
    explicit PlumeMeshRendererSettings(Allocator& allocator) noexcept
        : meshes(allocator), overrides(allocator), staticSwitchMaterials(allocator) {
    }

    Array<PlumeMeshEntrySettings> meshes;
    bool enableMaterialOverrides = false;
    Array<PlumeMeshOverrideSettings> overrides;
    Array<PlumeMeshMaterialSwap> staticSwitchMaterials;
    uint32 rendererVisibility = 0;
    PlumeRendererSourceMode sourceMode = PlumeRendererSourceMode::Particles;
    PlumeMeshFacingMode facingMode = PlumeMeshFacingMode::Default;
    bool lockedAxisEnable = false;
    Vec3 lockedAxis = Vec3(0.0f, 0.0f, 1.0f);
    PlumeMeshLockedAxisSpace lockedAxisSpace = PlumeMeshLockedAxisSpace::Simulation;
    PlumeSortMode sortMode = PlumeSortMode::None;
    bool sortOnlyWhenTranslucent = true;
    PlumeSortPrecision sortPrecision = PlumeSortPrecision::Default;
    PlumeGpuTranslucentLatency gpuTranslucentLatency = PlumeGpuTranslucentLatency::ProjectDefault;
    Vec2 subImageSize = Vec2(1.0f, 1.0f);
    bool subImageBlend = true;
    bool enableFrustumCulling = false;
    bool enableCameraDistanceCulling = false;
    float minCameraDistance = 0.0f;
    float maxCameraDistance = 1000.0f;
    bool castShadows = true;
    bool includeInHitProxy = true;
    PlumeRendererMotionVectorSetting motionVectorSetting =
        PlumeRendererMotionVectorSetting::AutoDetect;
    Vec3 meshBoundsScale = Vec3(1.0f, 1.0f, 1.0f);
};

} // namespace rocks
