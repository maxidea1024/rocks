#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowRays.h>
#include <ShaderCore/ShaderParameterTypes.h>

#include "VirtualShadowMaskPages.h"
#include "VirtualShadowMaskWorld.h"

namespace sandbox {

// 지역 광원의 화면 마스크 시험이 GPU에 올릴 장면이다: 땅과 상자를 화면에서 본 GBuffer, light grid,
// 지역 광원들의 자료, 페이지 표와 깊이 풀. 그림자 맵은 넷(spot, point, rect, point)이고, 광원
// 여럿이 같은 맵을 저마다 다른 크기와 반경으로 읽는다. 그래서 맵을 많이 그리지 않고도 화소 하나에
// 광원이 열여섯을 넘는다. 장치를 쓰지 않는다.
//
// 광원에는 자리를 쓰지 않는 것(그림자 없음, atlas, 광선 추적)과, 자리는 쓰지만 빛은 주지 않는 것
// (조명 채널이 다름, 반경 밖)이 섞여 있다. grid 칸에는 목록이 넘친 것도 있다.
//
// 사용 예(판마다):
//   ok = scene.Build(round);
//   ... World()의 GBuffer, Pages(), LightData(), Grid()를 올리고 CS를 돌린다 ...
class VirtualShadowLocalMaskScene {
public:
    // 앞에 있는 방향광의 수다. 지역 광원의 번호는 그 뒤부터다.
    static constexpr rocks::uint32 DirectionalCount = 1;
    static constexpr rocks::uint32 LocalCount = 30;
    static constexpr rocks::uint32 MapLights = 4;

    // 광원 하나의 페이지다. 광선의 CPU 식(virtual_shadow_rays::LocalRays)이 읽는다.
    struct LightPages {
        const VirtualShadowMaskPages& pages;
        rocks::uint32 firstMap = 0;

        rocks::render::virtual_shadow_rays::Page
        FindPage(rocks::uint32 face, rocks::uint32 mip, const rocks::IntVec2& page) const noexcept {
            return pages.Find(firstMap + face, mip, page);
        }

        double LoadDepth(rocks::uint32 face, rocks::uint32 mip,
                         const rocks::IntVec2& texel) const noexcept {
            return pages.LoadDepth(firstMap + face, mip, texel);
        }
    };

    explicit VirtualShadowLocalMaskScene(rocks::Allocator& allocator) noexcept;

    // round째 판의 화면, 광원, 맵, 풀, grid를 만든다. 할당이 실패하면 거짓이다.
    bool Build(rocks::uint32 round) noexcept;

    const VirtualShadowMaskWorld& World() const noexcept {
        return world_;
    }

    const VirtualShadowMaskPages& Pages() const noexcept {
        return pages_;
    }

    // light 안의 모든 번호는 지역 광원의 번호(0부터)다.
    const rocks::render::RenderLightDesc& Light(rocks::uint32 light) const noexcept {
        return lights_[light];
    }

    // 광원 자료다. 방향광이 먼저이고 광원마다 ForwardLightFloat4Count칸이다.
    rocks::Span<const rocks::shader::ShaderFloat4> LightData() const noexcept;

    // 지역 광원 하나의 자료다.
    const rocks::shader::ShaderFloat4* CellsOf(rocks::uint32 light) const noexcept {
        return lightData_ + (DirectionalCount + light) * rocks::render::ForwardLightFloat4Count;
    }

    // 광원 자료의 맵 번호가 버퍼 안에 있는가다. 거짓이면 그림자를 그리지 못한 프레임이다.
    bool HasMaps(rocks::uint32 light) const noexcept {
        return !missing_[light];
    }

    // 광원이 읽는 맵들이다.
    LightPages PagesOf(rocks::uint32 light) const noexcept;
    rocks::Span<const rocks::render::VirtualShadowProjection>
    Faces(rocks::uint32 light) const noexcept;
    rocks::uint32 FirstMip(rocks::uint32 light) const noexcept;
    double Bias(rocks::uint32 light) const noexcept;

    const rocks::render::LightGridLayout& Layout() const noexcept {
        return layout_;
    }

    // 셰이더가 읽는 light grid다.
    rocks::Span<const rocks::uint32> Grid() const noexcept {
        return grid_.View();
    }

    // 칸의 광원 번호들을 차례로 준다. 넘친 칸은 모든 지역 광원이다.
    rocks::uint32 LightsIn(rocks::uint32 cell) const noexcept;
    rocks::uint32 LightAt(rocks::uint32 cell, rocks::uint32 entry) const noexcept;

private:
    static constexpr rocks::uint32 MaxFaces = 6;

    void BuildMapLights() noexcept;
    bool BuildMaps() noexcept;
    void BuildLights() noexcept;
    bool BuildGrid(rocks::uint32 round) noexcept;
    bool BuildPages() noexcept;
    // 세계의 점 position의 화소가 읽는 페이지를 넣는다.
    void AddPagesOf(rocks::uint32 mapLight, const rocks::Vec3d& position,
                    double pixelSize) noexcept;

    VirtualShadowMaskWorld world_;
    VirtualShadowMaskPages pages_;
    rocks::render::VirtualShadowMapList maps_;
    // 맵을 그린 광원과, 그 맵 목록의 번호와 면마다의 투영이다.
    rocks::render::RenderLightDesc mapLights_[MapLights];
    rocks::uint32 mapNumbers_[MapLights] = {};
    rocks::render::VirtualShadowProjection faces_[MapLights][MaxFaces];
    rocks::render::RenderLightDesc lights_[LocalCount];
    // 광원이 읽는 맵의 자리(MapLights 안)다.
    rocks::uint32 lightMaps_[LocalCount] = {};
    bool missing_[LocalCount] = {};
    rocks::shader::ShaderFloat4
        lightData_[(DirectionalCount + LocalCount) * rocks::render::ForwardLightFloat4Count] = {};
    rocks::render::LightGridLayout layout_;
    rocks::Array<rocks::uint32> grid_;
};

} // namespace sandbox
