#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderLocalFogVolumeDesc.h>
#include <Renderer/LightShaft.h>
#include <Renderer/RenderView.h>

// 장면 LS(광선 축 — Docs/Design/Renderer 40.5g절 LS1b)다. 카메라(x 100)가 +X를 보고, 앞쪽 위에 낮은
// 해(directional, 광원 쪽 (1, 0, 0.3))가 화면 안에 있으며, 상자 하나(중심 (2100, 0, 600), 반 크기
// 300)가 해를 가린다. 균일 height fog가 있고 하늘은 장면 색 0이다.
namespace sandbox {

inline constexpr rocks::uint32 LightShaftSceneRunCount = 12;
// TAA run의 프레임 수다(40.5h절 LS1c).
inline constexpr rocks::uint32 LightShaftSceneTemporalFrames = 3;

// run 종류다: 끔(기준), 가림 켬, bloom 켬, 광선 축 방향 덮어쓰기가 카메라 뒤(둘 다 켬), 설정 끔(둘
// 다 켬), Unlit 보기 모드(둘 다 켬).
enum class LightShaftSceneMode : rocks::uint8 {
    Off,
    Occlusion,
    Bloom,
    Behind,
    QualityOff,
    Unlit,
    // TAA run(40.5h절 LS1c — 프레임 셋): 가림·bloom, 가림만, allow_taa 끔(가림만), 둘째 프레임
    // cut(가림·bloom).
    TemporalOn,
    TemporalOcclusion,
    TemporalOff,
    TemporalCut,
    // 지역 안개 run(44.5f절 VC6c1 리뷰 반영 — 개정 451): height fog 없이 비주입 지역 안개 볼륨
    // 하나(LightShaftSceneLocalFogVolume — 상자 앞)를 두고 가림 켬·끔이다(bloom 끔).
    LocalFogOcclusion,
    LocalFog
};

// TAA run인가다.
bool LightShaftSceneTemporal(LightShaftSceneMode mode) noexcept;

// 지역 안개 run인가(height fog 없음·지역 안개 볼륨 하나)와 그 볼륨이다(44.5f절 VC6c1 리뷰 반영).
bool LightShaftSceneLocalFog(LightShaftSceneMode mode) noexcept;
rocks::render::RenderLocalFogVolumeDesc LightShaftSceneLocalFogVolume() noexcept;

// 상자 중심·반 크기(cm)와 해 기술이다(mode에 따라 가림·bloom·덮어쓰기가 다르다).
inline const rocks::Vec3d LightShaftSceneBoxCenter(2100.0, 0.0, 600.0);
inline constexpr double LightShaftSceneBoxHalf = 300.0;
rocks::render::RenderLightDesc LightShaftSceneSun(LightShaftSceneMode mode) noexcept;
rocks::render::RenderHeightFogDesc LightShaftSceneFog() noexcept;

// run readback이다: 장면 색(RGBA16Float), view와 렌더러가 만든 광선 축 값이다.
struct LightShaftSceneReadback {
    explicit LightShaftSceneReadback(rocks::Allocator& allocator) noexcept
        : color(allocator), blooms(allocator) {
    }

    bool present = false;
    LightShaftSceneMode mode = LightShaftSceneMode::Off;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> color;
    rocks::render::RenderView view;
    rocks::render::LightShaftParameters occlusion;
    rocks::Array<rocks::render::LightShaftParameters> blooms;
    rocks::uint32 blurPasses = 0;
    float firstPassDistance = 0.0f;
    // 프레임마다 이어 쓴 광선 축 TAA history 수다(TAA run — 아니면 첫 칸만).
    rocks::uint32 histories[LightShaftSceneTemporalFrames] = {};
};

using LightShaftSceneCheck = void (*)(bool, const char*) noexcept;

// 여섯 run을 CPU 참조(Renderer/LightShaft.h — 상자 해석 깊이로 pass를 돌린다)와 대조한다(40.5g절
// 장면 LS): (1) 끔 run이 기준이다, (2) 가림 run의 하늘 픽셀 = 끔 run × CPU 가림, (3) bloom run − 끔
// run = CPU bloom(끔 run 장면 색으로), (4) 덮어쓰기가 카메라 뒤인 run과 설정 끔 run은 끔 run과 byte
// 같다, (5) Unlit run은 광선 축 값이 없다. (6) 지역 안개 run 둘(개정 451)은 가림 켬·끔의 장면 색이
// byte 같고(비주입 LFV는 가림 뒤에 얹는다), LFV가 보이고 CPU 가림이 분명한 픽셀이 충분하다. run
// 순서는 모드 값 순서다.
void CheckLightShaftScene(const LightShaftSceneReadback (&runs)[LightShaftSceneRunCount],
                          rocks::Allocator& allocator, LightShaftSceneCheck check) noexcept;

} // namespace sandbox
