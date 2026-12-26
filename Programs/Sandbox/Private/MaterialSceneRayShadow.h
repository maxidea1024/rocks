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
// 그림자 맵의 화면과 같아야 한다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RayShadowSceneId{80, 1, 0};
inline constexpr rocks::IntVec2 RayShadowSceneSize{160, 120};
inline constexpr rocks::uint32 RayShadowSceneObjects = 4;
// 광원 일곱이다: 크기가 0인 방향광·점·스폿, 크기가 있는 방향광·점·스폿·사각.
inline constexpr rocks::uint32 RayShadowSceneLights = 7;

enum class RayShadowScenePhase : rocks::uint8 {
    Unshadowed,
    Traced,
    Mapped
};

inline constexpr rocks::uint32 RayShadowScenePhases = 3;
// 첫 프레임은 광원이 없다. 머티리얼의 자체발광만 남는다.
inline constexpr rocks::uint32 RayShadowSceneFrames =
    1 + RayShadowSceneLights * RayShadowScenePhases;

// 한 변 100 cm인 cube를 물체로 바꾼다.
rocks::Mat4d RayShadowSceneTransform(rocks::uint32 object) noexcept;
rocks::render::RenderLightDesc RayShadowSceneLight(rocks::uint32 light,
                                                   RayShadowScenePhase phase) noexcept;
rocks::render::ViewDesc MakeRayShadowSceneView() noexcept;

// 장면 색(RGBA16Float, 줄 사이 빈 곳 없음) 넷이다.
struct RayShadowSceneImages {
    explicit RayShadowSceneImages(rocks::Allocator& allocator) noexcept
        : unlit(allocator), unshadowed(allocator), traced(allocator), mapped(allocator) {
    }

    rocks::Array<rocks::uint8>& Of(RayShadowScenePhase phase) noexcept {
        return phase == RayShadowScenePhase::Unshadowed ? unshadowed
               : phase == RayShadowScenePhase::Traced   ? traced
                                                        : mapped;
    }

    rocks::Array<rocks::uint8> unlit;
    rocks::Array<rocks::uint8> unshadowed;
    rocks::Array<rocks::uint8> traced;
    rocks::Array<rocks::uint8> mapped;
};

using RayShadowSceneCheckFn = void (*)(bool, const char*) noexcept;

// 광원 하나의 세 화면을 견준다. traces는 장치가 광선을 추적하는가다.
void CheckRayShadowScene(rocks::uint32 light, const RayShadowSceneImages& images, bool traces,
                         RayShadowSceneCheckFn check) noexcept;

} // namespace sandbox
