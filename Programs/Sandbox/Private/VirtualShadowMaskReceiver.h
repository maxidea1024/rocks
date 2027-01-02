#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowMaskGpu.h>
#include <Renderer/VirtualShadowRays.h>
#include <ShaderCore/ShaderParameterTypes.h>

#include "VirtualShadowMaskWorld.h"

namespace sandbox {

// 그림자를 받는 화소의 일을 CPU에서 한다(셰이더 VirtualShadowMaskPixel.rsh를 그대로 옮긴 것):
// GBuffer에서 표면을 풀고, 광선이 떠날 자리를 정하고, 광선의 결과를 조명이 곱할 값으로 바꾼다.
// 방향광과 지역 광원의 기대값이 함께 쓴다.
//
// 사용 예:
//   VirtualShadowMaskReceiver::Surface surface;
//   if (receiver.LoadSurface(pixel, surface)) {
//       const auto query = receiver.Start(pixel, slot, surface, toLight, counts, rayLength, frame);
//       ... 광선을 따라간다 ...
//       value = VirtualShadowMaskReceiver::Finish(cell, surface, visibility, distance);
//   }
class VirtualShadowMaskReceiver {
public:
    struct Surface {
        // 카메라에서 잰 위치다.
        rocks::Vec3d position;
        rocks::Vec3d normal;
        rocks::uint32 shadingModel = 0;
        double viewDepth = 0.0;
        // 두께로 읽는 표면이 아니면 음수다.
        double opacity = -1.0;
    };

    // 광원이 화소를 비추는가다. Uncertain은 숫자의 오차로 갈리는 화소다.
    enum class Reach : rocks::uint8 {
        No,
        Yes,
        Uncertain
    };

    explicit VirtualShadowMaskReceiver(const VirtualShadowMaskWorld& world) noexcept
        : world_(world) {
    }

    // 빛을 받는 표면이 아니면 거짓이다. 그래도 깊이가 있는 화소면 out을 채운다.
    bool LoadSurface(const rocks::IntVec2& pixel, Surface& out) const noexcept;

    // 반경, 원뿔, 조명 채널(물체는 0번), 등진 쪽을 본다.
    Reach Receives(const rocks::render::RenderLightDesc& light,
                   const Surface& surface) const noexcept;

    // 광원의 index째 잡음 [0, 1)이다. slot은 셰이더가 잡음을 고르는 자리다.
    double Noise(const rocks::IntVec2& pixel, rocks::uint32 slot, rocks::uint32 index,
                 rocks::uint32 frame) const noexcept;

    // 광선의 난수와 수, 시작점(세계의 점), 화소의 폭을 채운다. toLight는 빛이 오는 쪽의 단위
    // 벡터다. 광원의 크기를 넓히는 일은 부르는 쪽의 몫이다.
    rocks::render::virtual_shadow_rays::Query
    Start(const rocks::IntVec2& pixel, rocks::uint32 slot, const Surface& surface,
          const rocks::Vec3d& toLight, const rocks::render::VirtualShadowRayCounts& counts,
          double screenRayLength, rocks::uint32 noiseFrame) const noexcept;

    // 광선의 결과를 조명이 곱할 값으로 바꾼다. cell은 광원 자료의 그림자 칸이다.
    static double Finish(const rocks::shader::ShaderFloat4& cell, const Surface& surface,
                         double visibility, double distance) noexcept;

    // 빛을 등지면 검은 모델인가다. transmission은 광원의 설정이다.
    static bool BackSideIsBlack(rocks::uint32 shadingModel, bool transmission) noexcept;

private:
    float DepthAt(const rocks::IntVec2& pixel) const noexcept {
        return world_.PixelAt(pixel).depth;
    }

    // 화면의 깊이를 따라 막히지 않고 갈 수 있는 거리다.
    double ScreenReach(const rocks::Vec3d& position, const rocks::Vec3d& direction, double reach,
                       double stepNoise) const noexcept;

    const VirtualShadowMaskWorld& world_;
};

} // namespace sandbox
