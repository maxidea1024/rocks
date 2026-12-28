#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialSceneRadiaCommon.h"
#include "MaterialSceneRadiaTranslucency.h"

// 장면 RG(화면 probe의 확산 간접광과 거친 반사, 추적하는 반사 — Docs/Design/Renderer 37.5m절
// 8·37.5o절)이다.
// 장면 RL의 방을 Radia GI로 그리고, 화소마다의 확산 간접광을 CPU 경로 추적과 견준다. 화면 추적,
// world probe, 하늘빛, 시간 누적, 장면 색에 더하는 합성까지 지난다. 두 렌더 경로를 그린다.
// 광선 추적이 되는 장치는 광선으로 추적한 그림을 견주고, 거리장으로 추적한 그림도 한 번씩 더
// 그린다(Docs/Design/RayScene 6.3절).
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RadiaGatherSceneId{75, 1, 0};
inline constexpr rocks::IntVec2 RadiaGatherSceneSize{240, 180};

// 견주는 프레임의 종류다. 순서대로 그린다.
enum class RadiaGatherCheck : rocks::uint8 {
    // 광선 추적 GI(RayScene 9.3절)로 그린 같은 그림이다. 여덟 번 튕긴다. 이 둘은 히트의 머티리얼을
    // 평가하는 장치에만 있다.
    RayTracedGi,
    // 한 번 튕긴 빛만 있어 더 어둡다. 장면 색의 합성도 본다.
    RayTracedGiSingle,
    // 화면 추적을 켠 여러 번 튕긴 빛이다. 장면 색의 합성도 본다.
    Bounce,
    // 화면 추적을 끈 같은 그림이다.
    NoScreenTraces,
    // 광선 추적 대신 거리장으로 추적한 같은 그림이다. 광선 추적이 되는 장치에만 있다.
    DistanceFields,
    // 히트를 그 자리에서 비춘 같은 그림이다(RayScene 8.4절). 히트의 머티리얼을 평가하는 장치에만
    // 있다.
    HitLighting,
    // world probe를 끈 같은 그림이다(37.5n절).
    NoWorldProbes,
    // 짧은 거리 AO를 켠 그림이다(37.5n절 7). 다른 그림은 AO를 끈다.
    Occlusion,
    // 짧은 거리 AO를 광선으로 찾은 같은 그림이다. 광선 추적이 되는 장치에만 있다.
    RayOcclusion,
    // 반사를 추적한 그림이다(37.5o절). 방의 모든 표면을 추적한다. 장면 색의 합성도 본다.
    Reflection,
    // 2 × 2픽셀에 광선 하나로 같은 그림을 그린다.
    ReflectionHalf,
    // 반투명 상자나 안개를 그린다(37.5p절). 무엇을 그리는지는 translucency가 정한다.
    Translucency,
    // 바닥이 거울이다.
    MirrorFloor,
    // 카메라를 옮긴 바로 다음 프레임이다. 이력이 이어지고 새로 드러난 곳만 처음부터 센다.
    Moved,
    // 하늘빛을 더했다.
    Sky,
    // 해와 하늘을 끄고 이력이 다 바뀐 뒤다.
    Dark,
    // 견주지 않는 프레임이다(조명과 이력이 쌓이기를 기다린다).
    None
};

// 프레임 하나가 그리는 것이다.
struct RadiaGatherSceneStep {
    RadiaGatherCheck check = RadiaGatherCheck::None;
    bool screenTraces = true;
    bool moved = false;
    bool sky = false;
    bool sun = true;
    bool worldProbes = true;
    bool occlusion = false;
    // 반사 광선 하나의 픽셀 수다. 0이면 반사를 추적하지 않는다.
    rocks::uint32 reflection = 0;
    bool mirrorFloor = false;
    // None이 아니면 간접광 볼륨을 보는 프레임이다.
    RadiaTranslucencyCase translucency = RadiaTranslucencyCase::None;
    // 장치가 되면 광선으로 추적한다.
    bool rayTracing = true;
    // 짧은 거리 AO를 화면의 깊이 대신 광선으로 찾는다.
    bool rayOcclusion = false;
    // 히트의 머티리얼을 평가해 그 자리에서 비춘다(HitLighting 단계의 모든 프레임).
    bool hitLighting = false;
    // 0보다 크면 Radia 대신 광선 추적 GI로 그리고 이만큼 튕긴다.
    rocks::uint32 rayTracedBounces = 0;
    // 장면 색을 평균에 더하는 몇 번째 프레임인가다(1부터 센다). 0이면 더하지 않는다.
    rocks::uint32 averaged = 0;
};

// 장치가 광선을 추적하는가와, 히트의 머티리얼을 평가하는가다. 광선을 못 쏘는 장치는 거리장과
// 견주는 단계와 짧은 거리 AO를 광선으로 찾는 단계를, 평가하지 못하는 장치는 HitLighting과 광선
// 추적 GI를 건너뛴다.
struct RadiaGatherSceneRays {
    bool traces = false;
    bool shadesHits = false;
    // 바닥이 지형이면(장면 GT — MaterialSceneRadiaTerrain.h) 바닥의 간접광을 보는 앞의 세 단계만
    // 그린다: Bounce, NoScreenTraces, DistanceFields.
    radia_test::RadiaRoomFloor floor = radia_test::RadiaRoomFloor::Mesh;
};

rocks::uint32 RadiaGatherSceneFrames(const RadiaGatherSceneRays& rays) noexcept;
RadiaGatherSceneStep RadiaGatherSceneStepOf(rocks::uint32 frame,
                                            const RadiaGatherSceneRays& rays) noexcept;

// 어느 방향에서나 같은 하늘의 밝기다.
rocks::Vec3 RadiaGatherSceneSky() noexcept;
rocks::render::ViewDesc MakeRadiaGatherSceneView(const RadiaGatherSceneStep& step,
                                                 rocks::render::RenderPath path) noexcept;
rocks::render::RendererSystemSettings
RadiaGatherSceneSettings(const RadiaGatherSceneStep& step) noexcept;

// 간접광 그림의 높이다. 앞면과 뒷면에, Deferred는 거친 반사, 짧은 거리 AO를 켜면 AO의 칸이 더 있다.
rocks::uint32 RadiaGatherSceneRows(const RadiaGatherSceneStep& step,
                                   rocks::render::RenderPath path) noexcept;

// 앞 프레임의 결과와 견주는 값이다.
struct RadiaGatherSceneState {
    explicit RadiaGatherSceneState(rocks::Allocator& allocator) noexcept
        : rayTraced(allocator), bounce(allocator), translucent(allocator), boxAverage(allocator),
          probeAverage(allocator), frontLayerAverage(allocator) {
    }

    // 여덟 번 튕긴 광선 추적 GI의 간접광이다.
    rocks::Array<rocks::uint8> rayTraced;
    rocks::Array<rocks::uint8> bounce;
    // 바로 앞의 Translucency 프레임의 장면 색이다. 이종 볼륨을 비춘 프레임과 상자의 반사는 담지
    // 않는다.
    rocks::Array<rocks::uint8> translucent;
    // BoxOn, BoxReflection, BoxFrontLayer의 장면 색을 프레임 사이로 평균한 것이다.
    rocks::Array<rocks::Vec3d> boxAverage;
    rocks::Array<rocks::Vec3d> probeAverage;
    rocks::Array<rocks::Vec3d> frontLayerAverage;
};

using RadiaGatherSceneCheckFn = void (*)(bool, const char*) noexcept;

// 렌더러가 넘긴 그림들이다. 모두 줄 사이에 빈 곳이 없다.
// - gather: 간접광(RGBA16Float, RadiaGatherSceneRows 줄 — 위에서부터 앞면, 뒷면, 거친
// 반사(Deferred만),
//   짧은 거리 AO)이다.
// - color: 후처리 앞의 장면 색(RGBA16Float)이다.
// - reflection, reflectionFrames: 추적한 반사의 층(RGBA16Float)과 센 프레임 수(R16Float)다.
// Deferred
//   view가 반사를 추적할 때만 있다.
// - volume: 누적한 간접광 볼륨(RGBA16Float)과 그 배치다. 볼륨을 켠 Translucency 프레임에만 있다.
struct RadiaGatherSceneImages {
    explicit RadiaGatherSceneImages(rocks::Allocator& allocator) noexcept
        : gather(allocator), color(allocator), reflection(allocator), reflectionFrames(allocator),
          volume(allocator) {
    }

    rocks::Array<rocks::uint8> gather;
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> reflection;
    rocks::Array<rocks::uint8> reflectionFrames;
    rocks::Array<rocks::uint8> volume;
    rocks::render::RadiaTranslucencyLayout volumeLayout;
};

// 이 프레임이 반사를 추적하는가다.
bool RadiaGatherSceneReflects(const RadiaGatherSceneStep& step,
                              rocks::render::RenderPath path) noexcept;

// step.averaged인 프레임의 장면 색을 그 경우의 평균에 더한다. 메모리가 모자라면 false다.
bool AddRadiaGatherSceneAverage(const RadiaGatherSceneStep& step,
                                const rocks::Array<rocks::uint8>& color,
                                RadiaGatherSceneState& state) noexcept;

void CheckRadiaGatherScene(const RadiaGatherSceneStep& step, rocks::render::RenderPath path,
                           const RadiaGatherSceneImages& images, RadiaGatherSceneState& state,
                           RadiaGatherSceneCheckFn check) noexcept;

} // namespace sandbox
