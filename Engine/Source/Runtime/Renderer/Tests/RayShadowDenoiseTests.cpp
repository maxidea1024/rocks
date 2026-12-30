#include "../Private/RayShadowDenoiseSteps.h"
#include "../Private/RayShadowKernel.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RayShadowHistory.h>
#include <Renderer/Renderer.h>
#include <TestSupport/Test.h>

// 광선 추적 그림자의 잡음 제거에서 CPU 쪽의 시험이다(Docs/Design/RayScene 7.5절): 이웃의 무늬,
// 단계마다의 상수, 지난 프레임의 이력.
using namespace rocks;
using namespace rocks::render;

namespace ray_shadow_denoise_tests_file {

constexpr uint32 MaxRings = 8;
constexpr int32 KernelSide = 2 * static_cast<int32>(MaxRings) + 2;

RayShadowLight LightOf(uint32 index, RenderLightKind kind = RenderLightKind::Point) noexcept {
    RayShadowLight light;
    light.id = RenderLightId{SlotHandle{index, 1}};
    light.kind = kind;
    light.lightIndex = index;
    light.denoise = true;
    return light;
}

// 2 × 2의 네 픽셀이 고리마다 테두리의 서로 다른 픽셀을 고른다.
TEST(RayShadowKernel_TracksShareTheRings) {
    CHECK(RayShadowSquareRings(1) == 0 && RayShadowSquareRings(2) == 1 &&
          RayShadowSquareRings(3) == 1 && RayShadowSquareRings(8) == 3 &&
          RayShadowSquareRings(RayShadowMaxFilterSamples) == 7);
    for (const uint32 samples : {1u, 2u, 3u, 8u, 13u, 21u, RayShadowMaxFilterSamples}) {
        bool taken[KernelSide][KernelSide] = {};
        const uint32 rings = RayShadowSquareRings(samples);
        REQUIRE(rings <= MaxRings);
        uint32 total = 1;
        for (uint32 ring = 1; ring <= rings; ++ring) {
            const uint32 count = RayShadowSquareRingSamples(ring, samples);
            total += count;
            const int32 low = -static_cast<int32>(ring);
            const int32 high = static_cast<int32>(ring) + 1;
            for (uint32 index = 0; index < count * RayShadowSquareTracks; ++index) {
                const IntVec2 at = RayShadowSquareOffset(ring, index / RayShadowSquareTracks, count,
                                                         index % RayShadowSquareTracks);
                REQUIRE(at.x >= low && at.x <= high && at.y >= low && at.y <= high);
                CHECK(at.x == low || at.x == high || at.y == low || at.y == high);
                bool& cell =
                    taken[at.y + static_cast<int32>(MaxRings)][at.x + static_cast<int32>(MaxRings)];
                CHECK(!cell);
                cell = true;
            }
        }

        // 자기 픽셀까지 바라는 수만큼이다.
        CHECK(total == samples);
    }
}

TEST(RayShadowDenoise_StageConstants) {
    RayShadowDenoiserSettings settings;
    settings.reconstructionSamples = 12;
    settings.historySamples = 5;
    CHECK(RayShadowReconstructionStep(settings) == (RayShadowFilterStep{0, 1.0f, 12}));
    CHECK(RayShadowPrefilterStep(0) == (RayShadowFilterStep{RayShadowFilterCircle, 8.0f, 1}));
    CHECK(RayShadowPrefilterStep(2) == (RayShadowFilterStep{RayShadowFilterCircle, 32.0f, 1}));
    CHECK(RayShadowHistoryStep(settings) == (RayShadowFilterStep{RayShadowFilterHistory, 1.0f, 5}));

    CHECK(RayShadowTemporalFlags(NoRayShadowHistoryLayer, false) == 0);
    CHECK(RayShadowTemporalFlags(NoRayShadowHistoryLayer, true) == RayShadowTemporalVelocity);
    CHECK(RayShadowTemporalFlags(0, false) == RayShadowTemporalHistory);
    const uint32 last = RayShadowMaxLights - 1;
    const uint32 flags = RayShadowTemporalFlags(last, true);
    CHECK((flags >> RayShadowPreviousLayerShift) == last);
    CHECK((flags & (RayShadowTemporalHistory | RayShadowTemporalVelocity)) ==
          (RayShadowTemporalHistory | RayShadowTemporalVelocity));

    RayShadowLight light = LightOf(9);
    light.sourceScale = 1.5f;
    CHECK(RayShadowResolveFlags(light, settings) ==
          (RayShadowResolveSignal | RayShadowResolveTransmission));
    settings.transmission = false;
    CHECK(RayShadowResolveFlags(light, settings) == RayShadowResolveSignal);
    const RayShadowDenoiseConstants constants =
        MakeRayShadowDenoiseConstants(light, 3, 2, RayShadowFilterStep{7, 16.0f, 8});
    CHECK(constants.rayShadowDenoiseControl.x == 9 && constants.rayShadowDenoiseControl.y == 3 &&
          constants.rayShadowDenoiseControl.z == 2 && constants.rayShadowDenoiseControl.w == 7);
    CHECK(constants.rayShadowDenoiseKernel.x == 16.0f &&
          constants.rayShadowDenoiseKernel.y == 8.0f &&
          constants.rayShadowDenoiseKernel.z == 1.5f && constants.rayShadowDenoiseKernel.w == 0.0f);
    // 크기가 없는 광원의 층은 추적한 마스크를 옮긴다.
    light.denoise = false;
    CHECK(RayShadowResolveFlags(light, settings) == 0);
}

ViewId ViewOf(uint32 index) noexcept {
    return ViewId{SlotHandle{index, 1}};
}

struct HistoryBench {
    HistoryBench() noexcept
        : handles(allocator), retired(allocator), views(allocator), list(allocator) {
    }

    RenderHandle Texture(bool ready) noexcept {
        auto handle = handles.Reserve(RenderResourceKind::Texture);
        if (!handle) {
            return RenderHandle{};
        }

        if (ready) {
            // 시험은 상태만 본다. 장치 자원은 없다.
            const graphics::TextureHandle texture{SlotHandle{handle.Value().slot.index, 1}};
            (void)handles.BindTexture(handle.Value(), texture);
        }

        return handle.Value();
    }

    bool Record(uint32 view, bool surfaceReady = true, bool signalReady = true) noexcept {
        RayShadowHistory history;
        history.view = ViewOf(view);
        history.surface = Texture(surfaceReady);
        history.signal = Texture(signalReady);
        history.lights[0] = {LightOf(4).id, RenderLightKind::Rect};
        history.lights[1] = {LightOf(view).id, RenderLightKind::Point};
        history.lightCount = 2;
        return list.Record(history).IsOk();
    }

    bool AddView(uint32 view, bool reset) noexcept {
        RenderViewResult result(allocator);
        result.view.id = ViewOf(view);
        result.historyReset = reset;
        return views.TryPushBack(Move(result)).IsOk();
    }

    bool Begin() noexcept {
        return list.BeginFrame(handles, views.View(), retired).IsOk();
    }

    SystemAllocator allocator;
    RenderHandleTable handles;
    Array<RenderHandle> retired;
    Array<RenderViewResult> views;
    RayShadowHistoryList list;
};

// 층은 광원의 id와 종류로 찾는다.
TEST(RayShadowHistory_FindsLayersByLight) {
    HistoryBench bench;
    REQUIRE(bench.Record(7) && bench.AddView(7, false) && bench.Begin());
    const RayShadowHistory* const previous = bench.list.Previous(ViewOf(7));
    REQUIRE(previous != nullptr);
    CHECK(previous->LayerOf(LightOf(4, RenderLightKind::Rect)) == 0);
    CHECK(previous->LayerOf(LightOf(7)) == 1);
    CHECK(previous->LayerOf(LightOf(4)) == NoRayShadowHistoryLayer);
    CHECK(previous->LayerOf(LightOf(5)) == NoRayShadowHistoryLayer);
    RayShadowLight reused = LightOf(7);
    reused.id = RenderLightId{SlotHandle{7, 2}};
    CHECK(previous->LayerOf(reused) == NoRayShadowHistoryLayer);
}

// 이번에 담지 않은 view는 다음 프레임에 이력이 없고, handle은 한 번만 놓는다.
TEST(RayShadowHistory_LastsOneFrame) {
    HistoryBench bench;
    REQUIRE(bench.Record(3) && bench.AddView(3, false));
    CHECK(bench.list.Latest(ViewOf(3)) != nullptr && bench.list.Previous(ViewOf(3)) == nullptr);
    REQUIRE(bench.Begin());
    const RayShadowHistory* const previous = bench.list.Previous(ViewOf(3));
    REQUIRE(previous != nullptr && bench.retired.Size() == 2);
    CHECK(bench.retired[0] == previous->surface && bench.retired[1] == previous->signal);
    CHECK(bench.list.Latest(ViewOf(3)) == nullptr);
    REQUIRE(bench.Begin());
    CHECK(bench.list.Previous(ViewOf(3)) == nullptr && bench.retired.Size() == 2);
}

// 끊긴 view, 사라진 view, 준비되지 않은 텍스처는 잇지 않는다. handle은 모두 놓는다.
TEST(RayShadowHistory_DropsBrokenViews) {
    HistoryBench bench;
    REQUIRE(bench.Record(0) && bench.Record(1) && bench.Record(2, false) &&
            bench.Record(3, true, false) && bench.Record(5));
    REQUIRE(bench.AddView(0, true) && bench.AddView(2, false) && bench.AddView(3, false) &&
            bench.AddView(5, false) && bench.Begin());
    for (uint32 view = 0; view < 5; ++view) {
        CHECK(bench.list.Previous(ViewOf(view)) == nullptr);
    }

    CHECK(bench.list.Previous(ViewOf(5)) != nullptr);
    CHECK(bench.retired.Size() == 10);
}

TEST(RayShadowHistory_ReleaseHandsBackHandles) {
    HistoryBench bench;
    REQUIRE(bench.Record(0) && bench.AddView(0, false) && bench.Begin() && bench.Record(0));
    bench.retired.Clear();
    bench.list.Release(bench.retired);
    CHECK(bench.retired.Size() == 2);
    CHECK(bench.list.Previous(ViewOf(0)) == nullptr && bench.list.Latest(ViewOf(0)) == nullptr);
}

} // namespace ray_shadow_denoise_tests_file
