#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderLocalFogVolumeDesc.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/RenderView.h>
#include <Renderer/VolumetricFog.h>
#include <RendererShaders/RendererShaderParameters.h>

// 장면 LF(지역 안개 볼륨 — Docs/Design/Renderer 40.5e절 LFV1)다. 카메라(x 100)가 +X를 보고 다른
// 물체는 없다(하늘 장면 색 0). 볼륨 넷과 바로 위에서 비추는 directional 하나가 있다.
// - A: 가까운 볼륨(중심 x 4100, 화면 왼쪽)이다.
// - B: 먼 볼륨(x 6100)이고 높이 소멸·발광이 있다. 화면에서 A 오른쪽 일부와 겹친다.
// - C: 숨긴 볼륨(오른쪽 위)이다.
// - D: 시작 거리가 볼륨 뒤 끝보다 먼 볼륨(오른쪽 아래)이다.
// tile은 32 px라 볼륨 없는 tile이 많다. 볼륨 안개 run 넷(40.5f절 LFV2)은 균일 height fog에 볼륨
// 안개를 켜고(원평면 9000 cm — A·B가 볼륨 안에 든다) 시간 재투영을 끈다.
namespace sandbox {

inline constexpr rocks::uint32 LocalFogVolumeSceneViewCount = 2;
inline constexpr rocks::uint32 LocalFogVolumeSceneVolumeCount = 4;
inline constexpr rocks::uint32 LocalFogVolumeSceneTilePixelSize = 32;
inline constexpr rocks::uint32 LocalFogVolumeSceneRunCount = 11;

// run 종류다: 기본, 설정 끔(render.local_fog_volume 0), A 우선순위 −1(A가 B 뒤), 균일 height
// fog 위. 볼륨 안개 run(40.5f절 LFV2)은 지역 안개 끔(기준), 볼륨 주입, 주입 최대 밀도 0, 주입 끔
// (볼륨 안개 위 해석 LFV)이다. 안개 숨김 run 둘(44.5f절 VC6c1)은 height fog·볼륨 안개(주입 끔)를 주
// pass에 그리지 않는다. 주입 숨김 run(44.5f절 VC6c1 리뷰 반영 — 개정 451)은 볼륨 주입에 안개를 주
// pass에 그리지 않는다.
enum class LocalFogVolumeSceneMode : rocks::uint8 {
    Base,
    Off,
    PrioritySwap,
    HeightFog,
    VolumetricFog,
    IntoVolumetricFog,
    ZeroDensity,
    NotIntoVolumetricFog,
    HeightFogHidden,
    VolumetricFogHidden,
    IntoVolumetricFogHidden
};

// 안개를 주 pass에 그리지 않는 run인가다(44.5f절 VC6c1).
bool LocalFogVolumeSceneFogHidden(LocalFogVolumeSceneMode mode) noexcept;

// 지역 안개 볼륨을 볼륨 안개에 넣지 않는 run인가다.
bool LocalFogVolumeSceneNotInto(LocalFogVolumeSceneMode mode) noexcept;

// 볼륨 안개를 켜는 run인가다.
bool LocalFogVolumeSceneVolumetric(LocalFogVolumeSceneMode mode) noexcept;

// 볼륨 넷의 기술이다(index 0 A, 1 B, 2 C, 3 D — mode에 따라 A 우선순위가 다르다).
rocks::render::RenderLocalFogVolumeDesc
LocalFogVolumeSceneVolume(rocks::uint32 index, LocalFogVolumeSceneMode mode) noexcept;
// 바로 위 directional(광원 쪽 (0, 0, 1), 색 3, 그림자 없음)이다.
rocks::render::RenderLightDesc LocalFogVolumeSceneLight() noexcept;
// height fog run의 균일 안개다(volumetric이면 볼륨 안개 켬 — 원평면 9000 cm).
rocks::render::RenderHeightFogDesc LocalFogVolumeSceneFog(bool volumetric) noexcept;

// run readback이다: 두 경로 장면 색(RGBA16Float), 첫 view의 view·안개 상수·볼륨 목록·조명이다.
struct LocalFogVolumeSceneReadback {
    explicit LocalFogVolumeSceneReadback(rocks::Allocator& allocator) noexcept
        : colors{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          volumes(allocator) {
    }

    bool present = false;
    LocalFogVolumeSceneMode mode = LocalFogVolumeSceneMode::Base;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> colors[LocalFogVolumeSceneViewCount];
    rocks::render::RenderView view;
    rocks::render::HeightFogConstants fogConstants{};
    rocks::render::VolumetricFogView volumetricFog;
    rocks::render::LocalFogVolumeView volumes;
    rocks::render::LocalFogVolumeLighting lighting;
};

using LocalFogVolumeSceneCheck = void (*)(bool, const char*) noexcept;

// 여덟 run을 CPU 참조(EvaluateLocalFogVolumes — 같은 볼륨 목록·조명, 하늘 깊이)와 대조한다(40.5e절
// 장면 LF): (1) A만 지나는 픽셀, (2) 볼륨 없는 tile의 픽셀이 0, (3) A·B가 겹친 픽셀과 우선순위를
// 바꾼 run의 같은 픽셀, (4) 숨긴 볼륨·시작 거리 볼륨 픽셀이 0, (5) height fog 위 합성, (6) 끈 run의
// 모든 픽셀이 0이다. 두 경로(Forward+·Deferred) 장면 색은 같다. 볼륨 안개 run(40.5f절 LFV2): (8)
// 주입 run의 A 픽셀이 CPU 열(지역 안개 매질 포함)과 같고 볼륨에서 먼 tile은 (7)과 같다, (9) 최대
// 밀도 0 run은 (7)과 같다, (10) 주입 끔 run의 A 픽셀이 CPU(해석 LFV 위 볼륨 안개)와 같고 (8)과의
// 차이가 CPU 예측 차이와 맞다. (11) 안개 숨김 run 둘(44.5f절 VC6c1)은 안개 상수 숨김 마커가 켜지고
// 장면 색이 기본 run과 byte 같다(해석 안개·볼륨 안개 조회가 (0, 1), 지역 안개 볼륨은 그대로). (12)
// 주입 숨김 run(개정 451)은 숨김 마커·볼륨 안개·주입이 켜지고 두 경로 장면 색이 설정 끔 run과 byte
// 같다(주입한 볼륨도 버린다 — UE `CombineVolumetricFog`). run 순서는 모드 값 순서다.
void CheckLocalFogVolumeScene(
    const LocalFogVolumeSceneReadback (&runs)[LocalFogVolumeSceneRunCount],
    LocalFogVolumeSceneCheck check) noexcept;

} // namespace sandbox
