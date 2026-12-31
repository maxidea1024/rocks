#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowRays.h>
#include <Renderer/VirtualShadowScreen.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace sandbox {

// 가상 그림자의 화면 마스크 시험이 GPU에 올릴 장면이다: 땅과 상자를 화면에서 본 GBuffer, 방향광
// 둘의 페이지 표와 깊이 풀. 화면도 풀도 같은 표면의 식으로 채운다. 페이지는 화소가 읽는 것만 있고,
// 일부는 일부러 빼서 성긴 단계를 읽게 한다. 장치를 쓰지 않는다.
//
// 사용 예(판마다):
//   ok = scene.Build(round);
//   ... GBuffer와 Words(), Depths()를 올리고 CS를 돌린다 ...
//   const auto page = scene.FindPage(...);   // CPU 쪽 식이 GPU와 같은 값을 읽는다
class VirtualShadowMaskScene {
public:
    // view 사각형은 텍스처의 구석이 아니고 크기가 홀수다.
    static constexpr rocks::int32 ViewLeft = 6;
    static constexpr rocks::int32 ViewTop = 3;
    static constexpr rocks::int32 ViewWidth = 47;
    static constexpr rocks::int32 ViewHeight = 35;
    static constexpr rocks::int32 SceneWidth = 56;
    static constexpr rocks::int32 SceneHeight = 40;
    static constexpr rocks::uint32 ScenePixels = 56 * 40;
    static constexpr rocks::uint32 LightCount = 2;
    // 풀의 한 변의 페이지 수다.
    static constexpr rocks::uint32 PoolRowPages = 14;

    // 화면 화소 하나의 GBuffer다.
    struct Texels {
        float depth = 0.0f;
        rocks::uint32 a = 0;
        rocks::uint8 b[4] = {};
        // D의 첫 층이다.
        rocks::uint8 d[4] = {};
    };

    // 광원 하나의 페이지다. 광선의 CPU 식(virtual_shadow_rays)이 읽는다.
    struct LightPages {
        const VirtualShadowMaskScene& scene;
        rocks::uint32 light = 0;

        rocks::render::virtual_shadow_rays::Page
        FindPage(rocks::uint32 step, const rocks::IntVec2& page) const noexcept {
            return scene.FindPage(light, step, page);
        }

        double LoadDepth(rocks::uint32 step, const rocks::IntVec2& texel) const noexcept {
            return scene.LoadDepth(light, step, texel);
        }
    };

    explicit VirtualShadowMaskScene(rocks::Allocator& allocator) noexcept;

    // round째 판의 화면, 광원, 맵, 풀을 만든다. 할당이 실패하면 거짓이다.
    bool Build(rocks::uint32 round) noexcept;

    const rocks::render::RenderView& View() const noexcept {
        return view_;
    }

    const rocks::render::VirtualShadowScreen& Screen() const noexcept {
        return screen_;
    }

    // 투과하는 표면의 불투명도(GBuffer D)가 있는 판인가다. 없으면 Texels::d가 0이고, D 텍스처를
    // 주지 않는다.
    bool HasOpacity() const noexcept {
        return hasOpacity_;
    }

    // SceneWidth × SceneHeight다. 사각형 밖도 채워 있다.
    rocks::Span<const Texels> Pixels() const noexcept {
        return pixels_.View();
    }

    // 셰이더가 읽는 페이지 표와 그 뒤의 맵 자료다.
    rocks::Span<const rocks::uint32> Words() const noexcept {
        return words_.View();
    }

    // 풀의 깊이(float의 bit)다. 한 변이 PoolRowPages 페이지다.
    rocks::Span<const rocks::uint32> Depths() const noexcept {
        return depths_.View();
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

    // 화면의 자리(NDC)와 깊이의 점이다. 카메라가 원점이다.
    rocks::Vec3d Unproject(double x, double y, double depth) const noexcept;

    // 광원의 step째 단계에서 페이지 page를 표에서 찾는다.
    rocks::render::virtual_shadow_rays::Page FindPage(rocks::uint32 light, rocks::uint32 step,
                                                      const rocks::IntVec2& page) const noexcept;

    // 광원의 step째 단계의 texel에 저장된 깊이다. 그 자리의 페이지가 있어야 한다.
    double LoadDepth(rocks::uint32 light, rocks::uint32 step,
                     const rocks::IntVec2& texel) const noexcept;

    rocks::uint32 PageCount() const noexcept {
        return pageCount_;
    }

private:
    static constexpr rocks::uint32 MaxBoxes = 5;

    // 축에 나란한 상자다. 세계의 원점은 base_다.
    struct Box {
        rocks::Vec3d low;
        rocks::Vec3d high;
    };

    // 직선이 처음 닿은 표면이다. distance는 방향의 길이로 잰 거리다.
    struct Hit {
        bool found = false;
        double distance = 0.0;
        rocks::Vec3d normal;
    };

    float Next(float low, float high) noexcept {
        return random_.NextFloatInRange(low, high);
    }

    bool BuildView(rocks::uint32 round) noexcept;
    void BuildWorld() noexcept;
    bool BuildMaps() noexcept;
    bool BuildPixels() noexcept;
    void BuildLightData() noexcept;
    bool BuildPages() noexcept;
    // 화소가 읽는 페이지를 표에 넣고 그 깊이를 채운다.
    void AddPage(rocks::uint32 map, const rocks::IntVec2& page) noexcept;
    void AddPagesOf(rocks::uint32 light, const rocks::Vec3d& position) noexcept;
    void FillPage(rocks::uint32 map, const rocks::IntVec2& page, rocks::uint32 slot) noexcept;
    // 없는 페이지를 성긴 단계의 페이지로 잇는다.
    void LinkPages() noexcept;
    // first보다 뒤에서 처음 닿는 표면이다. origin은 세계의 점이다.
    Hit Trace(const rocks::Vec3d& origin, const rocks::Vec3d& direction,
              double first) const noexcept;
    rocks::uint32& Cell(rocks::uint32 map, const rocks::IntVec2& page) noexcept;

    rocks::RandomStream random_{40961};
    rocks::render::RenderView view_;
    rocks::render::VirtualShadowScreen screen_;
    rocks::render::VirtualShadowMapList maps_;
    rocks::render::RenderLightDesc lights_[LightCount];
    // 광원의 맵 목록에서의 번호다.
    rocks::uint32 lightNumbers_[LightCount] = {};
    // 그림자를 그리지 못한 것으로 두는 광원이다. LightCount면 없다.
    rocks::uint32 missingLight_ = LightCount;
    bool hasOpacity_ = true;
    rocks::shader::ShaderFloat4 lightData_[LightCount * rocks::render::ForwardLightFloat4Count] =
        {};
    rocks::Vec3d base_;
    // 카메라에서 땅까지의 거리다. 장면의 크기가 여기에 비례한다.
    double viewDistance_ = 0.0;
    Box boxes_[MaxBoxes];
    rocks::Array<Texels> pixels_;
    rocks::Array<rocks::uint32> words_;
    rocks::Array<rocks::uint32> depths_;
    rocks::Array<rocks::render::VirtualShadowClipmapLevel> levels_;
    rocks::uint32 pageCount_ = 0;
};

} // namespace sandbox
