#include "VirtualShadowVisualizeSelfTest.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightGrid.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <stdio.h>

#include "VirtualShadowLocalMaskScene.h"
#include "VirtualShadowMaskBench.h"
#include "VirtualShadowMaskScene.h"
#include "VirtualShadowVisualizeDirectional.h"
#include "VirtualShadowVisualizeExpectation.h"
#include "VirtualShadowVisualizeLocal.h"

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_visualize_self_test {

using Expectation = VirtualShadowVisualizeExpectation;
using Meaning = Expectation::Meaning;

constexpr uint32 DirectionalRounds = 8;
constexpr uint32 LocalRounds = 8;
constexpr render::VirtualShadowVisualization Modes[] = {render::VirtualShadowVisualization::Detail,
                                                        render::VirtualShadowVisualization::Cache};
// 그림 하나에서 기대와 달라도 되는 화소의 비율이다.
constexpr double ImageShare = 0.004;

// 사슬은 그리는 크기와 다른 크기에서도 돈다.
IntVec2 TargetSizeOf(uint32 round) noexcept {
    constexpr int32 Width = VirtualShadowMaskWorld::ViewWidth;
    constexpr int32 Height = VirtualShadowMaskWorld::ViewHeight;
    const IntVec2 sizes[] = {IntVec2(Width, Height), IntVec2(Width * 2 + 5, Height * 3 / 2),
                             IntVec2(Width - 8, Height - 3)};
    return sizes[round % 3];
}

// 장면 하나의 그림들을 견주고, 본 색을 센다.
class Checker {
public:
    Checker(VirtualShadowMaskBench& bench, Allocator& allocator, const char* name) noexcept
        : bench_(bench), allocator_(allocator), name_(name), texels_(allocator) {
    }

    void Run(VirtualShadowMaskBench::Frame frame, const VirtualShadowVisualizeSource& source,
             uint32 round) noexcept;
    // 뜻마다 화소가 least개를 넘게 있었는지 본다.
    void Close(Span<const Meaning> meanings, uint32 least) noexcept;

private:
    VirtualShadowMaskBench& bench_;
    Allocator& allocator_;
    const char* name_;
    Array<uint32> texels_;
    uint32 pixels_ = 0;
    uint32 different_ = 0;
    uint32 counts_[Expectation::MeaningCount] = {};
};

void Checker::Run(VirtualShadowMaskBench::Frame frame, const VirtualShadowVisualizeSource& source,
                  uint32 round) noexcept {
    Expectation expected(allocator_, source);
    frame.colorSize = TargetSizeOf(round);
    for (const render::VirtualShadowVisualization mode : Modes) {
        bench_.BeginRound(round);
        frame.visualization = mode;
        if (bench_.Run(frame) && bench_.ReadColors(frame.colorSize, texels_) &&
            bench_.Check(expected.Compute(mode), "the expected colors allocate")) {
            const Expectation::Difference difference =
                expected.Compare(texels_.View(), frame.colorSize);
            pixels_ += difference.pixels;
            different_ += difference.different;
            for (uint32 index = 0; index < Expectation::MeaningCount; ++index) {
                counts_[index] += difference.counts[index];
            }

            const bool same = difference.different <= difference.pixels * ImageShare;
            if (!same) {
                printf("    %s mode %u: %u of %u pixels differ, first (%d, %d) is %08x instead of "
                       "%08x\n",
                       name_, static_cast<uint32>(mode), difference.different, difference.pixels,
                       difference.pixel.x, difference.pixel.y, difference.actual,
                       difference.expected);
            }

            (void)bench_.Check(same, "the visualization matches the page table");
        }

        bench_.EndRound();
    }
}

void Checker::Close(Span<const Meaning> meanings, uint32 least) noexcept {
    for (const Meaning meaning : meanings) {
        const uint32 count = counts_[static_cast<uint32>(meaning)];
        if (!bench_.Check(count > least, "the scenes show every color")) {
            printf("    %s meaning %u has %u pixels\n", name_, static_cast<uint32>(meaning), count);
        }
    }

    printf("    %s visualization: %u of %u pixels differ\n", name_, different_, pixels_);
}

void RunDirectional(VirtualShadowMaskBench& bench, Allocator& allocator) noexcept {
    VirtualShadowMaskScene scene(allocator);
    Checker checker(bench, allocator, "directional");
    for (uint32 round = 1; round <= DirectionalRounds; ++round) {
        bench.BeginRound(round);
        if (!bench.Check(scene.Build(round), "the scene is built")) {
            return;
        }

        VirtualShadowMaskPages pages(allocator);
        if (!bench.Check(scene.Pages().CopyWithDraws(pages), "the page draws allocate")) {
            return;
        }

        const VirtualShadowVisualizeDirectional source(scene, pages);
        VirtualShadowMaskBench::Frame frame;
        frame.world = &scene.World();
        frame.pages = &pages;
        frame.lightData = scene.LightData();
        frame.directionalCount = VirtualShadowMaskScene::LightCount;
        checker.Run(frame, source, round);
    }

    constexpr Meaning Wanted[] = {Meaning::Empty,  Meaning::Unread,  Meaning::Detail, Meaning::Kept,
                                  Meaning::Moving, Meaning::Redrawn, Meaning::Coarser};
    checker.Close(Wanted, 20);
}

void RunLocal(VirtualShadowMaskBench& bench, Allocator& allocator) noexcept {
    // 버퍼에 없는 맵 번호다. 앞의 방향광을 건너뛰고 지역 광원을 보게 한다.
    constexpr uint32 MissingMap = 1u << 20;
    VirtualShadowLocalMaskScene scene(allocator);
    Checker checker(bench, allocator, "local");
    Array<shader::ShaderFloat4> lightData(allocator);
    for (uint32 round = 1; round <= LocalRounds; ++round) {
        bench.BeginRound(round);
        if (!bench.Check(scene.Build(round), "the local scene is built")) {
            return;
        }

        VirtualShadowMaskPages pages(allocator);
        lightData.Clear();
        if (!bench.Check(scene.Pages().CopyWithDraws(pages) &&
                             lightData.TryAppend(scene.LightData()).IsOk(),
                         "the page draws and lights allocate")) {
            return;
        }

        lightData[render::ForwardLightShadowRow].y =
            render::ForwardLightVirtualShadowValue(MissingMap);
        const VirtualShadowVisualizeLocal source(scene, pages);
        VirtualShadowMaskBench::Frame frame;
        frame.world = &scene.World();
        frame.pages = &pages;
        frame.lightData = lightData.View();
        frame.directionalCount = VirtualShadowLocalMaskScene::DirectionalCount;
        frame.localCount = VirtualShadowLocalMaskScene::LocalCount;
        frame.layout = &scene.Layout();
        frame.grid = scene.Grid();
        checker.Run(frame, source, round);
    }

    constexpr Meaning Wanted[] = {Meaning::Detail, Meaning::Kept, Meaning::Moving, Meaning::Redrawn,
                                  Meaning::Coarser};
    checker.Close(Wanted, 20);
}

} // namespace virtual_shadow_visualize_self_test

void RunVirtualShadowVisualizeRounds(VirtualShadowMaskBench& bench, Allocator& allocator) noexcept {
    virtual_shadow_visualize_self_test::RunDirectional(bench, allocator);
    virtual_shadow_visualize_self_test::RunLocal(bench, allocator);
}

} // namespace sandbox
