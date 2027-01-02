#pragma once

#include "PolyteShadowExpectation.h"
#include "PolyteTestRenderer.h"
#include "VirtualShadowTestStage.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <ShaderCore/ShaderParameterTypes.h>

#if SANDBOX_POLYTE_BUILD
namespace sandbox {

// 가상 그림자의 한 번 읽기(VirtualShadowSampling.rsh SampleVirtualShadow)를 CPU 기준과 견준다
// (Docs/Design/VirtualShadows 8.7절). VirtualShadowTestStage에 줄이지 않은 구를 그린 프레임에
// 쓴다. 점은 세 가지다: 구의 표면(자기 그림자가 지지 않는지 본다), 그려지지 않은 평면, 빈 공간.
// 기준은 같은 texel에 있어야 할 깊이를 구의 식으로 구하고, 메시의 오차 때문에 답이 갈릴 수 있는
// 점은 세지 않는다.
//
// 사용 예(프레임마다):
//   ok = reads.Build(stage, spheres);
//   ... 그린 뒤, stage.EndPages 뒤에:
//   ok = reads.AddPass(frame, *pages);
//   ... 그래프를 실행하고 페이지 표를 읽은 뒤:
//   reads.Compare(stage, spheres, table);
//   reads.CheckTotals(true);   // 시험 끝에 한 번
class VirtualShadowTestReads {
public:
    static constexpr rocks::uint32 PointCount = 16384;

    // log와 renderer는 이것보다 오래 산다.
    VirtualShadowTestReads(PolyteTestLog& log, PolyteTestRenderer& renderer,
                           rocks::Allocator& allocator) noexcept;

    // 이 프레임에 요청한 페이지 안에서 점을 고른다. stage.BeginFrame 뒤에 부른다.
    bool Build(const VirtualShadowTestStage& stage,
               rocks::Span<const PolyteShadowSphere> spheres) noexcept;

    // 점마다 그림자를 읽는 pass를 넣는다.
    bool AddPass(const rocks::render::SceneGpuFrame& frame,
                 const rocks::render::VirtualShadowPageBuffers& pages) noexcept;

    // 읽은 답을 기준과 견준다. table은 이 프레임의 페이지 표다.
    void Compare(const VirtualShadowTestStage& stage, rocks::Span<const PolyteShadowSphere> spheres,
                 rocks::Span<const rocks::uint32> table) noexcept;

    // 지금까지 견준 점이 충분했는지 본다. checksEveryCase가 거짓이면 가려진 점과 밝은 점만 센다.
    // 성긴 페이지나 페이지가 없는 점은 요청한 페이지에 달려 있어, 장면에 따라 거의 없을 수 있다.
    void CheckTotals(bool checksEveryCase) noexcept;

    // 렌더러를 닫기 전에 부른다.
    void Close() noexcept;

private:
    struct Point {
        rocks::Vec3d position;
        // 0이면 면이 아니다.
        rocks::Vec3d normal;
        double viewDepth = 0.0;
        rocks::uint32 light = 0;
        bool pushes = false;
        bool coarse = false;
    };

    // 점이 읽는 texel이다.
    struct Place {
        // 셰이더와 답이 다를 수 있는 경계에 있다. 견주지 않는다.
        bool unsure = false;
        bool found = false;
        const rocks::render::VirtualShadowMap* map = nullptr;
        rocks::uint32 mip = 0;
        // 고른 단계보다 성긴 페이지를 읽는다.
        bool coarser = false;
        // 법선 쪽으로 민 자리다.
        rocks::Vec3d position;
        // 읽는 texel의 가운데다.
        rocks::Vec2d ndc;
    };

    // 견준 점의 수다.
    struct Tally {
        rocks::uint32 missing = 0;
        rocks::uint32 lit = 0;
        rocks::uint32 shaded = 0;
        rocks::uint32 coarser = 0;
        // 치우침이 없었다면 자기 면에 가려졌을 점이다.
        rocks::uint32 saved = 0;
        rocks::uint32 unsure = 0;
        rocks::uint32 wrong = 0;
    };

    bool MakePoint(const VirtualShadowTestStage& stage,
                   rocks::Span<const PolyteShadowSphere> spheres, rocks::uint32 kind,
                   Point& out) noexcept;
    Place FindPlace(const VirtualShadowTestStage& stage, const Point& point,
                    rocks::Span<const rocks::uint32> table) const noexcept;
    void ComparePoint(const Point& point, const Place& place,
                      rocks::Span<const PolyteShadowSphere> spheres, const rocks::uint32* words,
                      Tally& tally) const noexcept;

    double Next(double low, double high) noexcept {
        return low + (high - low) * static_cast<double>(random_.NextFloat01());
    }

    PolyteTestLog& test_;
    PolyteTestRenderer& renderer_;
    rocks::RandomStream random_{52711};
    rocks::graphics::PipelineHandle pipeline_;
    rocks::render::RenderHandle resultsHandle_;
    rocks::Array<Point> points_;
    rocks::Array<rocks::shader::ShaderFloat4> values_;
    rocks::Array<rocks::uint32> results_;
    // 광원마다다.
    Tally totals_[VirtualShadowTestLightCount];
};

} // namespace sandbox
#endif
