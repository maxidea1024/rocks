#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowRays.h>
#include <ShaderCore/ShaderParameterTypes.h>

#include "VirtualShadowMaskPages.h"
#include "VirtualShadowMaskWorld.h"

namespace sandbox {

// 방향광의 화면 마스크 시험이 GPU에 올릴 장면이다: 땅과 상자를 화면에서 본 GBuffer, 방향광 둘의
// 페이지 표와 깊이 풀. 페이지는 화소가 읽는 것만 있고, 일부는 일부러 빼서 성긴 단계를 읽게 한다.
// 장치를 쓰지 않는다.
//
// 사용 예(판마다):
//   ok = scene.Build(round);
//   ... World()의 GBuffer와 Pages()를 올리고 CS를 돌린다 ...
//   const auto page = scene.FindPage(...);   // CPU 쪽 식이 GPU와 같은 값을 읽는다
class VirtualShadowMaskScene {
public:
    static constexpr rocks::uint32 LightCount = 2;

    // 광원 하나의 페이지다. 광선의 CPU 식(virtual_shadow_rays)이 읽는다.
    struct LightPages {
        const VirtualShadowMaskPages& pages;
        rocks::uint32 firstMap = 0;

        rocks::render::virtual_shadow_rays::Page
        FindPage(rocks::uint32 step, const rocks::IntVec2& page) const noexcept {
            return pages.Find(firstMap + step, 0, page);
        }

        double LoadDepth(rocks::uint32 step, const rocks::IntVec2& texel) const noexcept {
            return pages.LoadDepth(firstMap + step, 0, texel);
        }
    };

    explicit VirtualShadowMaskScene(rocks::Allocator& allocator) noexcept;

    // round째 판의 화면, 광원, 맵, 풀을 만든다. 할당이 실패하면 거짓이다.
    bool Build(rocks::uint32 round) noexcept;

    const VirtualShadowMaskWorld& World() const noexcept {
        return world_;
    }

    const VirtualShadowMaskPages& Pages() const noexcept {
        return pages_;
    }

    LightPages PagesOf(rocks::uint32 light) const noexcept {
        return LightPages{pages_, maps_.FirstMap(lightNumbers_[light])};
    }

    // 광원 자료다. 광원마다 ForwardLightFloat4Count칸이다.
    rocks::Span<const rocks::shader::ShaderFloat4> LightData() const noexcept;

    const rocks::render::RenderLightDesc& Light(rocks::uint32 light) const noexcept {
        return lights_[light];
    }

    // 광원의 단계들이다. 또렷한 것부터다.
    rocks::Span<const rocks::render::VirtualShadowClipmapLevel>
    Levels(rocks::uint32 light) const noexcept;

    // 광원의 단계를 고르는 치우침이다(맵 자료에 실은 값).
    double Bias(rocks::uint32 light) const noexcept;

    // 광원이 받는 곳 mask를 쓰는가다. 쓰면 투과하는 표면의 광선이 덜 기운다.
    bool UsesMask(rocks::uint32 light) const noexcept;

    // 광원 자료의 맵 번호가 버퍼 안에 있는가다. 거짓이면 그림자를 그리지 못한 프레임이다.
    bool HasMaps(rocks::uint32 light) const noexcept {
        return light != missingLight_;
    }

private:
    void BuildLights() noexcept;
    bool BuildMaps() noexcept;
    void BuildLightData() noexcept;
    bool BuildPages() noexcept;
    // 카메라에서 잰 점 position의 화소가 읽는 페이지를 넣는다.
    void AddPagesOf(rocks::uint32 light, const rocks::Vec3d& position) noexcept;

    VirtualShadowMaskWorld world_;
    VirtualShadowMaskPages pages_;
    rocks::render::VirtualShadowMapList maps_;
    rocks::render::RenderLightDesc lights_[LightCount];
    // 광원의 맵 목록에서의 번호다.
    rocks::uint32 lightNumbers_[LightCount] = {};
    // 그림자를 그리지 못한 것으로 두는 광원이다. LightCount면 없다.
    rocks::uint32 missingLight_ = LightCount;
    rocks::shader::ShaderFloat4 lightData_[LightCount * rocks::render::ForwardLightFloat4Count] =
        {};
    rocks::Array<rocks::render::VirtualShadowClipmapLevel> levels_;
};

} // namespace sandbox
