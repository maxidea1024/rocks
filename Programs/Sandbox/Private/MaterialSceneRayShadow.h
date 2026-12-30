#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 RS(광선 추적 그림자 — Docs/Design/RayScene 6.3·7장)다. 바닥, 상자, 기울인 상자, 벽을 광원
// 하나가 비춘다. 광원마다 그림자 없이, 광선으로, 그림자 맵으로 한 번씩 그린다. 광선으로 그린 화면은
// 그림자 없는 화면에 CPU가 구한 가려짐을 곱한 것과 같아야 한다. 광선을 추적하지 못하는 장치에서는
// 그림자 맵의 화면과 같아야 한다. 이 견줌은 잡음 제거를 끄고 한다.
//
// 광선을 추적하는 장치에서는 잡음 제거(7.5절)도 본다. 크기가 있는 광원은 광선 하나로 여러 프레임을
// 그려 CPU의 적분에 가까워지는지 보고, 크기가 0인 광원은 끈 화면과 byte까지 같은지 본다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RayShadowSceneId{85, 1, 0};
inline constexpr rocks::IntVec2 RayShadowSceneSize{160, 120};
inline constexpr rocks::uint32 RayShadowSceneObjects = 4;
// 광원 여덟이다: 크기가 0인 방향광·점·스폿, 크기가 있는 방향광·점·스폿·사각, 크기가 0인 Stationary
// 방향광. 마지막은 CSM이 없고 구운 mask의 채널이 있지만 장면에는 구운 물체가 없다. 그래도 광선의
// 값이 그대로 보여야 한다(Renderer 30.6.6절). 광선을 추적하는 장치에서만 그린다.
inline constexpr rocks::uint32 RayShadowSceneLights = 8;
inline constexpr rocks::uint32 RayShadowSceneStationary = RayShadowSceneLights - 1;

enum class RayShadowScenePhase : rocks::uint8 {
    // 광원이 없다. 머티리얼의 자체발광만 남는다. 첫 프레임이다.
    Unlit,
    Unshadowed,
    Traced,
    Mapped,
    // 광선 하나로, 잡음 제거 없이 그린다. 크기가 있는 광원만이다.
    Raw,
    // 광선 하나로, 잡음을 없애 그린다.
    Denoised,
    // 같은 광원을 새 id로 바꿔 넣는다. 이력 없이 다시 시작한다.
    Restarted,
    // 크기가 있는 광원 여럿을 한꺼번에 켜고 잡음을 없애 그린다. 신호 텍스처의 층이 여럿이다.
    Several
};

// 화면을 읽어 둘 자리다.
enum class RayShadowSceneImage : rocks::uint8 {
    Unlit,
    Unshadowed,
    Traced,
    Mapped,
    Raw,
    DenoisedFirst,
    DenoisedLast,
    Restarted,
    Several,
    Count
};

// 크기가 있는 광원마다 잡음을 없애 그리는 프레임 수다.
inline constexpr rocks::uint32 RayShadowSceneDenoisedFrames = 24;

// 크기가 있는 광원의 번호는 First부터 End 앞까지다. 뒤의 Stationary 방향광은 크기가 0이다.
inline constexpr rocks::uint32 RayShadowSceneFirstSoft = 3;
inline constexpr rocks::uint32 RayShadowSceneSoftEnd = RayShadowSceneStationary;

// 프레임 하나다.
struct RayShadowSceneStep {
    RayShadowScenePhase phase = RayShadowScenePhase::Unlit;
    RayShadowSceneImage image = RayShadowSceneImage::Unlit;
    rocks::uint32 light = 0;
    // 이 프레임까지 읽은 화면으로 견줄 것이 있다.
    bool comparesTraced = false;
    bool comparesDenoised = false;
    bool comparesSeveral = false;

    // 광선 추적 그림자를 쓰는 프레임인가다.
    bool Traces() const noexcept {
        return phase == RayShadowScenePhase::Traced || phase == RayShadowScenePhase::Raw ||
               Denoises();
    }

    bool Denoises() const noexcept {
        return phase == RayShadowScenePhase::Denoised || phase == RayShadowScenePhase::Restarted ||
               phase == RayShadowScenePhase::Several;
    }
};

// 프레임의 차례를 담는다. traces는 장치가 광선을 추적하는가다. 자리를 얻지 못하면 거짓이다.
bool BuildRayShadowSceneSteps(bool traces, rocks::Array<RayShadowSceneStep>& steps) noexcept;

// 한 변 100 cm인 cube를 물체로 바꾼다.
rocks::Mat4d RayShadowSceneTransform(rocks::uint32 object) noexcept;
rocks::render::RenderLightDesc RayShadowSceneLight(rocks::uint32 light,
                                                   RayShadowScenePhase phase) noexcept;
rocks::render::ViewDesc MakeRayShadowSceneView() noexcept;

// 장면 색(RGBA16Float, 줄 사이 빈 곳 없음)들이다.
struct RayShadowSceneImages {
    explicit RayShadowSceneImages(rocks::Allocator& allocator) noexcept
        : images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator)},
          alone{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    rocks::Array<rocks::uint8>& Of(RayShadowSceneImage image) noexcept {
        return images[static_cast<rocks::usize>(image)];
    }

    const rocks::Array<rocks::uint8>& Of(RayShadowSceneImage image) const noexcept {
        return images[static_cast<rocks::usize>(image)];
    }

    rocks::Array<rocks::uint8> images[static_cast<rocks::usize>(RayShadowSceneImage::Count)];
    // 크기가 있는 광원마다 홀로 켰을 때의 DenoisedLast다. 여럿을 켠 화면의 답이 된다.
    rocks::Array<rocks::uint8> alone[RayShadowSceneLights];
};

using RayShadowSceneCheckFn = void (*)(bool, const char*) noexcept;

// 광원 하나의 세 화면을 견준다. traces는 장치가 광선을 추적하는가다.
void CheckRayShadowScene(rocks::uint32 light, const RayShadowSceneImages& images, bool traces,
                         RayShadowSceneCheckFn check) noexcept;

// 광원 하나의 잡음을 없앤 화면을 견준다. 광선을 추적하는 장치에서만 부른다.
void CheckRayShadowDenoise(rocks::uint32 light, const RayShadowSceneImages& images,
                           RayShadowSceneCheckFn check) noexcept;

// firstLight부터 크기가 있는 마지막 광원까지 함께 켠 화면을 광원마다 따로 그린 화면의 합과 견준다.
void CheckRayShadowSeveral(rocks::uint32 firstLight, const RayShadowSceneImages& images,
                           RayShadowSceneCheckFn check) noexcept;

} // namespace sandbox
