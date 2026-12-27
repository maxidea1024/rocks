#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RadiaGatherHistory.h>
#include <Renderer/Renderer.h>
#include <TestSupport/Test.h>

// 화면 probe와 확산 간접광, 반사, 반투명 볼륨의 이력(Docs/Design/Renderer 37.5m절 6·37.5p절
// 3)의 시험이다.
using namespace rocks;

namespace radia_gather_history_tests_file {

using render::RadiaGatherHistory;
using render::RadiaGatherHistoryList;
using render::RenderHandle;
using render::RenderViewResult;
using render::ViewId;

constexpr usize HistoryTextures = 4;

ViewId ViewOf(uint32 index) noexcept {
    return ViewId{SlotHandle{index, 1}};
}

struct HistoryBench {
    HistoryBench() noexcept
        : handles(allocator), retired(allocator), views(allocator), list(allocator) {
    }

    RenderHandle Texture(bool ready = true) noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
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

    // ready는 깊이가, reflection은 추적한 반사가 있는가와 그것이 준비되었는가다.
    enum class Reflection : uint8 {
        None,
        Ready,
        Pending
    };

    bool Record(uint32 view, bool ready = true, Reflection reflection = Reflection::None) noexcept {
        RadiaGatherHistory history;
        history.view = ViewOf(view);
        history.probePosition = Texture();
        history.probeRadiance = Texture();
        history.gather = Texture();
        history.sceneDepth = Texture(ready);
        if (reflection != Reflection::None) {
            history.reflection = Texture();
            history.reflectionFrames = Texture(reflection == Reflection::Ready);
            history.preExposure = 0.5f;
        }

        history.layout.width = view + 1;
        history.layout.height = 1;
        return list.Record(history).IsOk();
    }

    bool AddView(uint32 view, bool reset) noexcept {
        RenderViewResult result(allocator);
        result.view.id = ViewOf(view);
        result.historyReset = reset;
        return views.TryPushBack(Move(result)).IsOk();
    }

    SystemAllocator allocator;
    render::RenderHandleTable handles;
    Array<RenderHandle> retired;
    Array<RenderViewResult> views;
    RadiaGatherHistoryList list;
};

TEST(RadiaGatherHistory_ContinuesTheView) {
    HistoryBench bench;
    REQUIRE(bench.Record(3) && bench.AddView(3, false));
    CHECK(bench.list.Latest(ViewOf(3)) != nullptr);
    CHECK(bench.list.Previous(ViewOf(3)) == nullptr);

    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* previous = bench.list.Previous(ViewOf(3));
    REQUIRE(previous != nullptr);
    CHECK(previous->layout.width == 4);
    CHECK(!previous->probePosition.IsNull() && !previous->probeRadiance.IsNull());
    CHECK(!previous->gather.IsNull() && !previous->sceneDepth.IsNull());
    // 이번 그래프가 쓰는 동안 놓을 목록에 있다.
    REQUIRE(bench.retired.Size() == HistoryTextures);
    CHECK(bench.retired[0] == previous->probePosition);
    CHECK(bench.retired[3] == previous->sceneDepth);
    CHECK(bench.list.Latest(ViewOf(3)) == nullptr);

    // 이번에 담지 않은 view는 다음 프레임에 이력이 없다.
    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    CHECK(bench.list.Previous(ViewOf(3)) == nullptr);
    CHECK(bench.retired.Size() == HistoryTextures);
}

TEST(RadiaGatherHistory_DropsBrokenViews) {
    HistoryBench bench;
    // 0은 끊긴 view, 1은 이번에 없는 view, 2는 텍스처가 아직 없는 view, 4는 이어지는 view다.
    REQUIRE(bench.Record(0) && bench.Record(1) && bench.Record(2, false) && bench.Record(4));
    REQUIRE(bench.AddView(0, true) && bench.AddView(2, false) && bench.AddView(4, false));
    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    CHECK(bench.list.Previous(ViewOf(0)) == nullptr);
    CHECK(bench.list.Previous(ViewOf(1)) == nullptr);
    CHECK(bench.list.Previous(ViewOf(2)) == nullptr);
    CHECK(bench.list.Previous(ViewOf(4)) != nullptr);
    // 쓰지 않는 것도 모두 놓는다.
    CHECK(bench.retired.Size() == 4 * HistoryTextures);
}

// 추적한 반사는 있는 view만 함께 넘기고 함께 놓는다.
TEST(RadiaGatherHistory_CarriesReflections) {
    using Reflection = HistoryBench::Reflection;
    HistoryBench bench;
    REQUIRE(bench.Record(0, true, Reflection::Ready) && bench.Record(1) &&
            bench.Record(2, true, Reflection::Pending));
    REQUIRE(bench.AddView(0, false) && bench.AddView(1, false) && bench.AddView(2, false));
    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* traced = bench.list.Previous(ViewOf(0));
    REQUIRE(traced != nullptr);
    CHECK(!traced->reflection.IsNull() && !traced->reflectionFrames.IsNull());
    CHECK(traced->preExposure == 0.5f);
    const RadiaGatherHistory* untraced = bench.list.Previous(ViewOf(1));
    REQUIRE(untraced != nullptr);
    CHECK(untraced->reflection.IsNull() && untraced->reflectionFrames.IsNull());
    CHECK(bench.list.Previous(ViewOf(2)) == nullptr);
    CHECK(bench.retired.Size() == 3 * HistoryTextures + 2 * 2);
}

// 간접광이 Radia가 아닌 view는 반사와 깊이만 넘긴다(RayScene 9.2.4절).
TEST(RadiaGatherHistory_CarriesReflectionsWithoutProbes) {
    HistoryBench bench;
    for (uint32 view = 0; view < 2; ++view) {
        RadiaGatherHistory history;
        history.view = ViewOf(view);
        history.sceneDepth = bench.Texture();
        history.reflection = bench.Texture();
        // 둘째 view의 반사는 아직 준비되지 않았다.
        history.reflectionFrames = bench.Texture(view == 0);
        REQUIRE(bench.list.Record(history).IsOk() && bench.AddView(view, false));
    }

    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* carried = bench.list.Previous(ViewOf(0));
    REQUIRE(carried != nullptr);
    CHECK(!carried->sceneDepth.IsNull() && !carried->reflection.IsNull() &&
          !carried->reflectionFrames.IsNull());
    CHECK(carried->probePosition.IsNull() && carried->probeRadiance.IsNull() &&
          carried->gather.IsNull());
    CHECK(bench.list.Previous(ViewOf(1)) == nullptr);
    // 없는 텍스처는 놓을 목록에 넣지 않는다.
    CHECK(bench.retired.Size() == 2 * 3);
}

// 광선 추적 GI의 view는 화면 probe 대신 표본의 둘을 넘긴다(RayScene 9.3.5절).
TEST(RadiaGatherHistory_CarriesRayTracedSamples) {
    HistoryBench bench;
    for (uint32 view = 0; view < 2; ++view) {
        RadiaGatherHistory history;
        history.view = ViewOf(view);
        history.gather = bench.Texture();
        history.sceneDepth = bench.Texture();
        history.rayTracedGiSamples = bench.Texture();
        // 둘째 view의 표본은 아직 준비되지 않았다.
        history.rayTracedGiRadiance = bench.Texture(view == 0);
        REQUIRE(bench.list.Record(history).IsOk() && bench.AddView(view, false));
    }

    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* carried = bench.list.Previous(ViewOf(0));
    REQUIRE(carried != nullptr);
    CHECK(!carried->rayTracedGiSamples.IsNull() && !carried->rayTracedGiRadiance.IsNull());
    CHECK(carried->probePosition.IsNull() && !carried->gather.IsNull());
    CHECK(bench.list.Previous(ViewOf(1)) == nullptr);
    CHECK(bench.retired.Size() == 2 * 4);
}

// 앞층의 셋(37.5r절)도 함께 넘기고 함께 놓는다.
TEST(RadiaGatherHistory_CarriesTheFrontLayer) {
    HistoryBench bench;
    for (uint32 view = 0; view < 2; ++view) {
        RadiaGatherHistory history;
        history.view = ViewOf(view);
        history.probePosition = bench.Texture();
        history.probeRadiance = bench.Texture();
        history.gather = bench.Texture();
        history.sceneDepth = bench.Texture();
        history.frontLayerReflection = bench.Texture();
        history.frontLayerFrames = bench.Texture();
        // 둘째 view의 깊이는 아직 준비되지 않았다.
        history.frontLayerDepth = bench.Texture(view == 0);
        REQUIRE(bench.list.Record(history).IsOk() && bench.AddView(view, false));
    }

    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* carried = bench.list.Previous(ViewOf(0));
    REQUIRE(carried != nullptr);
    CHECK(!carried->frontLayerReflection.IsNull() && !carried->frontLayerFrames.IsNull() &&
          !carried->frontLayerDepth.IsNull());
    CHECK(carried->reflection.IsNull());
    CHECK(bench.list.Previous(ViewOf(1)) == nullptr);
    CHECK(bench.retired.Size() == 2 * (HistoryTextures + 3));
}

// 둘째부터의 closure의 것(LayeredSurface 14.4절)도 함께 넘기고 함께 놓는다.
TEST(RadiaGatherHistory_CarriesClosures) {
    constexpr uint32 LastClosure = render::RadiaClosureHistoryCount - 1;
    HistoryBench bench;
    RenderHandle expected[3];
    for (uint32 view = 0; view < 2; ++view) {
        RadiaGatherHistory history;
        history.view = ViewOf(view);
        history.probePosition = bench.Texture();
        history.probeRadiance = bench.Texture();
        history.gather = bench.Texture();
        history.sceneDepth = bench.Texture();
        history.closures[0].gather = bench.Texture();
        history.closures[0].reflection = bench.Texture();
        history.closures[0].reflectionFrames = bench.Texture();
        // 추적하지 않은 closure는 간접광만 있다. 둘째 view의 것은 아직 준비되지 않았다.
        history.closures[LastClosure].gather = bench.Texture(view == 0);
        if (view == 0) {
            expected[0] = history.closures[0].gather;
            expected[1] = history.closures[0].reflectionFrames;
            expected[2] = history.closures[LastClosure].gather;
        }

        REQUIRE(bench.list.Record(history).IsOk() && bench.AddView(view, false));
    }

    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* carried = bench.list.Previous(ViewOf(0));
    REQUIRE(carried != nullptr);
    CHECK(carried->closures[0].gather == expected[0]);
    CHECK(carried->closures[0].reflectionFrames == expected[1]);
    CHECK(carried->closures[LastClosure].gather == expected[2]);
    CHECK(carried->closures[LastClosure].reflection.IsNull());
    CHECK(carried->closures[1].gather.IsNull());
    CHECK(bench.list.Previous(ViewOf(1)) == nullptr);
    CHECK(bench.retired.Size() == 2 * (HistoryTextures + 4));
}

TEST(RadiaGatherHistory_CarriesTheTranslucencyVolume) {
    HistoryBench bench;
    RadiaGatherHistory history;
    for (uint32 view = 0; view < 2; ++view) {
        history.view = ViewOf(view);
        history.probePosition = bench.Texture();
        history.probeRadiance = bench.Texture();
        history.gather = bench.Texture();
        history.sceneDepth = bench.Texture();
        // 둘째 view의 볼륨은 아직 준비되지 않았다.
        history.translucency = bench.Texture(view == 0);
        history.translucencyLayout.cells = IntVec3{8, 6, 20};
        history.translucencyLayout.pixelSize = 32;
        REQUIRE(bench.list.Record(history).IsOk() && bench.AddView(view, false));
    }

    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    const RadiaGatherHistory* carried = bench.list.Previous(ViewOf(0));
    REQUIRE(carried != nullptr);
    CHECK(!carried->translucency.IsNull());
    CHECK(carried->translucencyLayout == history.translucencyLayout);
    CHECK(bench.list.Previous(ViewOf(1)) == nullptr);
    CHECK(bench.retired.Size() == 2 * HistoryTextures + 2);
}

TEST(RadiaGatherHistory_ReleaseHandsBackOnce) {
    HistoryBench bench;
    REQUIRE(bench.Record(0) && bench.AddView(0, false));
    REQUIRE(bench.list.BeginFrame(bench.handles, bench.views.View(), bench.retired).IsOk());
    REQUIRE(bench.Record(0));
    bench.list.Release(bench.retired);
    // 앞 프레임의 넷은 BeginFrame이 이미 넘겼다.
    CHECK(bench.retired.Size() == 2 * HistoryTextures);
    CHECK(bench.list.Previous(ViewOf(0)) == nullptr && bench.list.Latest(ViewOf(0)) == nullptr);
    bench.list.Release(bench.retired);
    CHECK(bench.retired.Size() == 2 * HistoryTextures);
}

} // namespace radia_gather_history_tests_file
