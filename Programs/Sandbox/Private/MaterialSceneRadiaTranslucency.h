#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RadiaTranslucencyLayout.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 RG의 간접광 볼륨 확인이다(Docs/Design/Renderer 37.5p절). 볼륨을 되읽어 칸의 빛을 CPU 경로
// 추적과 견주고, 방에 세운 반투명 상자(M_TranslucentContactOff)와 볼륨 안개가 그 빛을 받는지 볼륨을
// 켠 그림과 끈 그림의 차이로 본다. 이종 볼륨은 MaterialSceneRadiaSmoke.h가 본다. 직접광과 뒤에
// 보이는 표면은 두 그림에서 같아 차이에 남지 않는다.
namespace sandbox {

// 프레임이 그리는 것이다. Off 그림이 바로 앞에 있어야 On 그림과 견줄 수 있다.
enum class RadiaTranslucencyCase : rocks::uint8 {
    None,
    // 반투명 상자가 있고 볼륨이 없다.
    BoxOff,
    // 볼륨을 켰다. 칸의 빛과 상자의 확산을 본다.
    BoxOn,
    // 볼륨의 world probe로 반사까지 한다.
    BoxReflection,
    // 상자에 추적한 앞층 반사(37.5r절)까지 한다. 불투명한 표면은 추적하지 않는다. BoxOn과
    // 견준다. Forward+에는 앞층이 없다.
    BoxFrontLayer,
    // 상자 대신 볼륨 안개가 있다.
    FogOff,
    FogOn,
    // 상자 대신 같은 자리에 이종 볼륨(M_VolumeConstant)이 있다(37.5p절, 47.5h절). 뒤의 셋은 모두
    // SmokeOff와 견준다. 조명 캐시, 단일 산란, 단일 산란과 가림의 순서다.
    SmokeOff,
    SmokeCache,
    SmokeSamples,
    SmokeOccluded
};

bool RadiaTranslucencyHasBox(RadiaTranslucencyCase kind) noexcept;
bool RadiaTranslucencyHasFog(RadiaTranslucencyCase kind) noexcept;
bool RadiaTranslucencyHasSmoke(RadiaTranslucencyCase kind) noexcept;
// 이종 볼륨이 간접광을 받는가다.
bool RadiaTranslucencyLightsSmoke(RadiaTranslucencyCase kind) noexcept;
// 간접광 볼륨을 켜는가다.
bool RadiaTranslucencyHasVolume(RadiaTranslucencyCase kind) noexcept;

// 볼륨의 설정을 고친다.
void SetRadiaTranslucencySettings(RadiaTranslucencyCase kind,
                                  rocks::render::RadiaTranslucencySettings& settings) noexcept;

// 방을 채우는 고른 안개다.
rocks::render::RenderHeightFogDesc RadiaTranslucencyFog() noexcept;

using RadiaTranslucencyCheckFn = void (*)(bool, const char*) noexcept;

// 프레임 하나의 그림이다. volume은 RGBA16Float이고 줄 사이에 빈 곳이 없다.
struct RadiaTranslucencyImages {
    const rocks::Array<rocks::uint8>& color;
    // 바로 앞 경우의 장면 색이다. 상자의 반사는 둘 다 BoxOn, 이종 볼륨은 SmokeOff의 장면 색이다.
    const rocks::Array<rocks::uint8>& previous;
    // BoxOn, BoxReflection, BoxFrontLayer의 장면 색을 프레임 사이로 평균한 것이다. BoxFrontLayer만
    // 읽는다.
    const rocks::Array<rocks::Vec3d>& boxAverage;
    const rocks::Array<rocks::Vec3d>& probeAverage;
    const rocks::Array<rocks::Vec3d>& frontLayerAverage;
    const rocks::Array<rocks::uint8>& volume;
    rocks::render::RadiaTranslucencyLayout layout;
};

// 여러 프레임의 평균을 견주는 경우다. 앞층 반사는 두 그림의 차이인데, 상자 뒤에 비치는 간접광이
// 프레임마다 흔들린다.
bool RadiaTranslucencyAverages(RadiaTranslucencyCase kind) noexcept;

// Off가 아닌 경우를 견준다.
void CheckRadiaTranslucency(RadiaTranslucencyCase kind, const rocks::render::ViewDesc& view,
                            const RadiaTranslucencyImages& images,
                            const radia_test::RadiaSceneLight& light,
                            RadiaTranslucencyCheckFn check) noexcept;

} // namespace sandbox
