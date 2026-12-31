#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>

// 화면 크기로 메시 LOD를 고르는 식이다(Docs/Design/EngineRuntime 30.9.2절 ML1 — UE
// ComputeStaticMeshLOD·UpdateMinDesiredLODLevel). 화면 크기는 경계 구의 지름을 화면의 짧은 변에
// 견준 값이다(1이면 짧은 변을 꽉 채운다).
//
// 사용 예:
//   const MeshLodView view = MeshLodViewOf(viewDesc);
//   const float sizes[] = {2.0f, 0.5f, 0.25f};
//   const int32 lod = SelectStaticMeshLod(Span<const MeshLodView>(&view, 1), bounds.origin,
//                                         bounds.sphereRadius, sizes, minLod, 1.0f);
//
// 스레드: 모두 순수 함수다.
namespace rocks {

// view 하나에서 LOD 고르기에 드는 값이다.
struct MeshLodView {
    Vec3d origin;
    // 투영 행렬의 max(M[0][0], M[1][1]) ÷ 2다.
    double screenMultiple = 0.5;
    // 원근 투영이다. 직교 투영은 거리를 보지 않는다.
    bool isPerspective = true;
    // 정적 메시 문턱에 곱한다(ViewDesc::lodDistanceFactor).
    double lodDistanceFactor = 1.0;
    // 카메라의 앞, 오른쪽, 위 방향이다.
    Vec3d forward{1.0, 0.0, 0.0};
    Vec3d right{0.0, 1.0, 0.0};
    Vec3d up{0.0, 0.0, 1.0};
    // 화면 절반의 너비와 높이다. 원근이면 거리 1에서의 값(시야각 절반의 tan)이고 직교면 cm다. 0이면
    // 모르는 것이고, 화면에 드는지를 물으면 늘 든다고 한다.
    double halfWidth = 0.0;
    double halfHeight = 0.0;
    // Polyte를 그리는 view다(Docs/Design/Polyte 8.1.1절). LOD를 고르는 데는 쓰지 않는다.
    bool drawsPolyte = false;
    // 경로 추적 view다. 메시가 바뀌면 쌓은 그림을 버리므로 교체를 모은다(EngineRuntime 30.9.7절).
    // LOD를 고르는 데는 쓰지 않는다.
    bool isPathTraced = false;
    // 간접 조명이 메시의 표면을 읽는 view다. 있으면 간접 메시를 올린다(EngineRuntime 30.9.7절).
    // LOD를 고르는 데는 쓰지 않는다.
    bool readsIndirectMeshes = false;
};

// view 하나도 고르지 못했다는 값이다(view가 없다).
inline constexpr int32 NoMeshLod = -1;

// 스킨 메시 LOD 하나의 문턱이다(SkinnedRenderLod의 값).
struct SkinnedMeshLodThreshold {
    float screenSize = 0.0f;
    float hysteresis = 0.0f;
};

// view의 화면 크기가 0이면 가로세로가 같은 화면으로 본다.
ROCKS_WORLDINTEGRATION_API MeshLodView MeshLodViewOf(const render::ViewDesc& view) noexcept;

// 경계 구의 화면 크기(지름)다. 1 cm보다 가까우면 1 cm로 본다(UE).
ROCKS_WORLDINTEGRATION_API double MeshScreenSize(const MeshLodView& view, const Vec3d& center,
                                                 double radius) noexcept;

// 경계 구를 margin(cm)만큼 키운 것이 view의 네 옆면 안에 조금이라도 들어오는지다. 거리는 보지
// 않는다.
ROCKS_WORLDINTEGRATION_API bool MightShowMesh(const MeshLodView& view, const Vec3d& center,
                                              double radius, double margin) noexcept;

// MightShowMesh인 view에서의 화면 크기 가운데 가장 큰 것이다. 하나도 없으면 음수다.
ROCKS_WORLDINTEGRATION_API double ShownMeshScreenSize(Span<const MeshLodView> views,
                                                      const Vec3d& center, double radius,
                                                      double margin) noexcept;

// view마다 고른 LOD 가운데 가장 자세한 것이다. view가 없으면 NoMeshLod다.
//
// screenSizes는 LOD 0부터의 문턱이다. 마지막 LOD부터 보며 화면 크기가 문턱보다 작은 첫 LOD를
// 고른다. minLod보다 자세한 LOD는 고르지 않는다. distanceScale은 문턱에 곱하는 배율이다(크면 더
// 가까이에서 거친 LOD로 바뀐다).
ROCKS_WORLDINTEGRATION_API int32 SelectStaticMeshLod(Span<const MeshLodView> views,
                                                     const Vec3d& center, double radius,
                                                     Span<const float> screenSizes, int32 minLod,
                                                     float distanceScale) noexcept;

// 스킨 메시의 원하는 LOD다. view가 없으면 NoMeshLod다.
//
// currentLod보다 거칠지 않은 LOD(번호 ≤ currentLod)는 문턱에 hysteresis를 더한다. 그래서 경계에서
// 오가지 않는다. radiusScale은 화면 반지름에 곱하는 배율이고 [0.25, 1]로 자른다(UE
// r.SkeletalMeshLODRadiusScale). 최소 LOD와 LOD bias는 SkinnedMeshComponent가 처리한다.
ROCKS_WORLDINTEGRATION_API int32 SelectSkinnedMeshLod(Span<const MeshLodView> views,
                                                      const Vec3d& center, double radius,
                                                      Span<const SkinnedMeshLodThreshold> lods,
                                                      int32 currentLod, float radiusScale) noexcept;

// 간접 조명이 표면을 읽을 때 그릴 LOD다(UE LumenSceneCardCapture.cpp). view와 상관없다.
//
// screenSizes는 LOD 0부터의 문턱이고 없는 LOD는 0으로 본다. [firstLod, lodCount) 가운데 문턱이
// targetScreenSize 이상인 LOD 중 번호가 가장 큰 것이고, 그런 LOD가 없으면 firstLod다. firstLod는
// lodCount보다 작아야 한다.
//
// 사용 예:
//   const float sizes[] = {1.0f, 0.5f, 0.1f};
//   const uint32 lod = SelectIndirectMeshLod(sizes, 0, 3, 0.15f);  // 1
ROCKS_WORLDINTEGRATION_API uint32 SelectIndirectMeshLod(Span<const float> screenSizes,
                                                        uint32 firstLod, uint32 lodCount,
                                                        float targetScreenSize) noexcept;

} // namespace rocks
