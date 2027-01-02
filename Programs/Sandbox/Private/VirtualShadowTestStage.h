#pragma once

#include "PolyteShadowExpectation.h"
#include "PolyteTestRenderer.h"
#include "VirtualShadowPageCheck.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowScreen.h>

#if SANDBOX_POLYTE_BUILD
namespace sandbox {

enum VirtualShadowTestLight : rocks::uint32 {
    VirtualShadowTestLamp,
    VirtualShadowTestSpot,
    VirtualShadowTestSun,
    VirtualShadowTestLightCount
};

// 햇빛이 나아가는 방향이다. RenderLightDesc::direction은 이 반대(빛이 오는 쪽)다.
inline constexpr rocks::Vec3d VirtualShadowTestSunDirection{0.0, 0.6, -0.8};
// 방향광의 가까운 면(512000 cm)보다 앞인 물체의 거리(cm)다.
inline constexpr double VirtualShadowTestHighDistance = 600000.0;

// 가상 그림자의 풀에 구를 그리는 GPU 시험의 무대다. 카메라, 광원 셋(점광원, spot, 방향광)의 맵,
// 페이지 관리를 갖고, 구 둘레의 페이지를 임의로 요청한다. 그린 풀은 구의 식과 견준다. Polyte와 보통
// 메시의 시험이 함께 쓴다. 점광원과 방향광은 처음 몇 프레임을 움직인다. 구의 자리는 PolytePlace(0,
// 0)의 둘레다. 구가 아닌 것을 그리는 시험은 그것을 감싸는 구로 페이지를 요청하고 VisitPages로
// 견준다.
//
// 사용 예(프레임마다):
//   ok = stage.BeginFrame(spheres);
//   ok = ok && renderer.RunFrame([&](const render::SceneGpuFrame& frame) {
//       const render::VirtualShadowPageBuffers* pages = stage.AddPages(frame);
//       return pages != nullptr && AddDraws(frame, *pages) && stage.EndPages(frame);
//   });
//   if (ok) { stage.Compare(spheres, tally); }
class VirtualShadowTestStage {
public:
    static constexpr rocks::uint32 PoolPages = rocks::render::VirtualShadowMinPages;
    // 시험은 깊이를 견주는 프레임을 이만큼은 돌린다. 광원이 움직이다 멈추는 것을 모두 지난다.
    static constexpr rocks::uint32 MinFrames = 6;

    // log와 renderer는 무대보다 오래 산다.
    VirtualShadowTestStage(PolyteTestLog& log, PolyteTestRenderer& renderer,
                           rocks::Allocator& allocator) noexcept;

    // 카메라를 구들에서 offset(cm)만큼 뗀다. 아주 멀면 방향광의 맵이 구에 닿지 않는다. Open 앞에
    // 부른다. 부르지 않으면 구들의 가운데다.
    void SetCameraOffset(const rocks::Vec3d& offset) noexcept {
        cameraOffset_ = offset;
    }

    bool Open(rocks::render::ShaderSet& shaders) noexcept;

    // 이 프레임의 맵, 요청, 화면 상수를 만든다. 요청은 프레임마다 다르고 풀에 모두 들어간다.
    bool BeginFrame(rocks::Span<const PolyteShadowSphere> spheres) noexcept;

    // 요청한 페이지를 준비한다. 결과는 이 그래프에서만 쓴다. 실패하면 null이다.
    const rocks::render::VirtualShadowPageBuffers*
    AddPages(const rocks::render::SceneGpuFrame& frame) noexcept;
    bool EndPages(const rocks::render::SceneGpuFrame& frame) noexcept;

    // 풀을 읽어 페이지마다 구의 깊이와 견준다. 그래프를 실행한 뒤, 프레임을 끝내기 전에 부른다.
    // 성기게 그렸다고 적힌 층은 견주지 않고 센다.
    void Compare(rocks::Span<const PolyteShadowSphere> spheres, PolyteShadowTally& tally) noexcept;

    // 켜면 구마다, 그 구가 닿는 맵마다 페이지를 적어도 하나 요청한다. 처음에는 임의로만 고른다.
    void SetCoversEachSphere(bool enabled) noexcept {
        coversEachSphere_ = enabled;
    }

    // 켜면 Compare가 페이지의 모든 texel을 본다. 처음에는 일부만 본다. 이웃한 cluster 사이의 한
    // texel짜리 틈을 찾을 때 켠다.
    void SetDense(bool enabled) noexcept {
        dense_ = enabled;
    }

    // 이 뒤로는 마지막 프레임과 같은 페이지를 요청한다. 맵이 더 움직이지 않을 때 부른다.
    void HoldMarks() noexcept {
        holdsMarks_ = true;
    }

    // 막는 물체의 HZB를 둔다(Docs/Design/VirtualShadows 11장). 처음에는 두지 않는다. 다음
    // AddPages부터 따른다.
    void SetOcclusion(bool enabled) noexcept {
        occlusion_ = enabled;
    }

    // 방향광의 동적 층에서 카메라보다 이만큼 먼 물체를 거르게 한다(VirtualShadowDynamicDepthEnd의
    // bias). 부르지 않으면 거르지 않는다. 다음 BeginFrame부터 따른다.
    void SetDynamicDepthBias(double bias) noexcept {
        dynamicDepthBias_ = bias;
        endsDynamicDepth_ = true;
    }

    // 프레임마다 모든 페이지를 다시 그리게 한다. 처음에는 아니다.
    void SetRedrawsAll(bool enabled) noexcept {
        redrawsAll_ = enabled;
    }

    // 페이지 관리다. 그리는 쪽에 넘긴다.
    rocks::render::VirtualShadowPagesGpu& Pages() noexcept {
        return pages_;
    }

    // 요청한 페이지 가운데 더 자세한 Polyte를 기다리는 것이 있는가다. 부르는 때는 Compare와 같고,
    // 페이지의 기록만 읽는다. 읽지 못하면 실패로 적고 거짓이다.
    bool WaitsForDetail() noexcept;

    // 풀을 읽어 페이지의 층마다 check를 부른다. 요청한 페이지가 모두 풀에 있는지도 본다. 부르는
    // 때는 Compare와 같다. 정적 층을 쓰지 않는 맵의 정적 층과, 요청하지 않은 페이지의 버려진 층은
    // 부르지 않는다. 쓰인 페이지의 수를 돌려준다. 읽지 못하면 실패로 적고 0이다.
    rocks::uint32 VisitPages(VirtualShadowPageCheck& check) noexcept;

    // 마지막 VisitPages나 Compare가 읽은 페이지 기록이다(페이지마다 VirtualShadowRecordWords칸).
    rocks::Span<const rocks::uint32> Records() const noexcept {
        return records_.View();
    }

    // 이 프레임의 페이지 표다. EndPages가 내보낸 것이라 시험이 다시 내보내거나 회수하지 않는다.
    rocks::render::RenderHandle Table() const noexcept {
        return pages_.Table();
    }

    // 장치가 쓰던 자원을 회수 목록에 넣는다. 렌더러를 닫기 전에 부른다.
    void Close() noexcept;

    const rocks::render::RenderView& View() const noexcept {
        return view_;
    }

    const rocks::render::SharedConstantBindings& Bindings() const noexcept {
        return bindings_;
    }

    const rocks::render::LightGridPipelines& Scans() const noexcept {
        return scans_;
    }

    const rocks::render::VirtualShadowMapList& Maps() const noexcept {
        return maps_;
    }

    // 맵 자료에 실은 화면의 값이다.
    rocks::render::VirtualShadowScreen Screen() const noexcept;

    // 이 프레임에 요청한 페이지다.
    rocks::Span<const rocks::render::VirtualShadowPageMark> Marks() const noexcept {
        return marks_.View();
    }

    // 이 프레임에 요청한 페이지에서 받는 곳 mask를 켠 칸의 bit(y × 8 + x)다. 거르지 않는 맵은 모두
    // 켜진 값이고, 요청하지 않은 페이지는 0이다. map은 Maps().Maps()의 항목이다.
    rocks::uint64 LitCells(const rocks::render::VirtualShadowMap& map, rocks::uint32 pageX,
                           rocks::uint32 pageY) const noexcept;

    // 맵의 texel과 그 이웃을 모두 켠 칸에서 읽는가다. map은 LitCells와 같다.
    bool IsLit(const rocks::render::VirtualShadowMap& map,
               const rocks::Vec2d& texel) const noexcept;

    // 맵 목록이 준 광원의 번호와 그 광원의 맵이다.
    rocks::uint32 LightNumber(rocks::uint32 light) const noexcept {
        return lights_[light];
    }

    rocks::Span<const rocks::render::VirtualShadowMap> MapsOf(rocks::uint32 light) const noexcept {
        return maps_.Maps().Slice(maps_.FirstMap(lights_[light]), maps_.MapCount(lights_[light]));
    }

private:
    bool BuildLights() noexcept;
    bool BuildMarks(rocks::Span<const PolyteShadowSphere> spheres) noexcept;
    // 맵 number에서 구 target의 둘레를 한 변이 maxSide 페이지까지인 사각형으로 요청하고 그 수를
    // pages에 더한다. 구가 맵에 닿지 않거나 고른 자리가 맵 밖이면 더하지 않는다. 거짓이면 할당
    // 실패다.
    bool AddMark(rocks::uint32 number, rocks::Span<const PolyteShadowSphere> spheres,
                 rocks::uint32 target, rocks::uint32 maxSide, rocks::uint32& pages) noexcept;
    bool AddCells(const rocks::render::VirtualShadowPageMark& mark) noexcept;
    bool CommitView() noexcept;
    bool ReadRecords() noexcept;

    float Next(float low, float high) noexcept {
        return random_.NextFloatInRange(low, high);
    }

    PolyteTestLog& test_;
    PolyteTestRenderer& renderer_;
    rocks::render::VirtualShadowPagesGpu pages_;
    rocks::render::VirtualShadowPageBuffers buffers_;
    rocks::render::LightGridPipelines scans_;
    rocks::render::VirtualShadowMapList maps_;
    rocks::render::ConstantBlock viewBlock_;
    rocks::render::SharedConstantBindings bindings_;
    rocks::render::RenderView view_;
    rocks::RandomStream random_{9173};
    rocks::uint32 frames_ = 0;
    rocks::uint32 uncachedPages_ = 0;
    bool holdsMarks_ = false;
    bool occlusion_ = false;
    bool redrawsAll_ = false;
    bool endsDynamicDepth_ = false;
    double dynamicDepthBias_ = 0.0;
    bool dense_ = false;
    bool coversEachSphere_ = false;
    rocks::Vec3d cameraOffset_;
    rocks::uint32 lights_[VirtualShadowTestLightCount] = {};
    rocks::Array<rocks::render::VirtualShadowPageMark> marks_;
    // 표시마다 켠 받는 곳 mask다. 거르는 맵의 것만 있다.
    rocks::Array<rocks::render::VirtualShadowCellMark> cells_;
    rocks::Array<rocks::uint32> records_;
    rocks::Array<rocks::uint32> depths_;
};

} // namespace sandbox
#endif
