#include "../../RenderBase/Tests/CapturedLogs.h"
#include "VirtualShadowGpuBench.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowHzbGpu.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowScreen.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <TestSupport/Test.h>

// 가상 그림자의 HZB 텍스처와 그것을 만드는 pass를 기록 장치로 확인한다(Docs/Design/VirtualShadows
// 11장): 켜고 끌 때와 만들지 못했을 때 무엇을 돌고 무엇을 놓는가다. 값은 CPU 기준의
// 시험(VirtualShadowOcclusionTests)과 실제 장치의 자기 시험이 본다.
namespace rocks::render::virtual_shadow_hzb_gpu_tests {

using render::testing::CapturedLogs;
using renderer_gpu_virtual_shadow_tests::Bench;
using renderer_gpu_virtual_shadow_tests::HeapBench;

constexpr uint32 PoolPages = 1024;
constexpr StringView NewPass = "Renderer.VirtualShadowNewHzb";
constexpr StringView ClearPass = "Renderer.VirtualShadowClearHzbState";
constexpr StringView SelectPass = "Renderer.VirtualShadowSelectHzb";
constexpr StringView BuildPass = "Renderer.VirtualShadowBuildHzb";
constexpr StringView InitPass = "Renderer.VirtualShadowInitPages";
constexpr StringView MergePass = "Renderer.VirtualShadowMergePages";
// 셰이더의 VirtualShadowRunResetHzb다.
constexpr uint32 RunResetHzb = 8;
constexpr char NotCreated[] =
    "The occlusion texture of the virtual shadow pool ({Pool} pages) could not be created; hidden "
    "objects are drawn into the shadows until render.virtual_shadows.occlusion or the pool size "
    "changes";

// 페이지 관리만 따로 도는 프레임이다. 맵 목록은 렌더러의 것을 쓴다.
struct PagesBench {
    explicit PagesBench(Bench& owner) noexcept
        : bench(owner), pages(owner.graphs.allocator), retired(owner.graphs.allocator),
          passes(owner.graphs.allocator), flags(owner.graphs.allocator),
          lasts(owner.graphs.allocator) {
        opened = PrepareLightGridPipelines(bench.shaders.set, bench.cache, scans) &&
                 pages.Open(bench.shaders.set);
    }

    ~PagesBench() {
        pages.Release(bench.graphs.device, retired);
    }

    // 화면마다 HZB를 builds번 만드는 프레임 하나다. executes가 거짓이면 그래프를 돌리지 않는다.
    // 장치가 자원을 만들지 못한 그래프처럼 새 자원이 하나도 생기지 않는다.
    bool Frame(bool occlusion, uint32 poolPages = PoolPages, uint32 builds = 2,
               bool executes = true) noexcept {
        passes.Clear();
        flags.Clear();
        lasts.Clear();
        if (!bench.Frame()) {
            return false;
        }

        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame{bench.graphs.device,
                                  bench.graphs.handles,
                                  graph,
                                  bench.cache,
                                  bench.shaders.set,
                                  retired,
                                  number++};
        VirtualShadowPagesInputs inputs;
        inputs.maps = bench.renderer.VirtualShadows().Maps();
        inputs.viewCount = static_cast<uint32>(bench.viewCount);
        inputs.poolPages = poolPages;
        inputs.maxPageAge = 100;
        inputs.frame = static_cast<uint32>(frame.number);
        inputs.scans = &scans;
        inputs.occlusion = occlusion;
        if (!pages.BeginFrame(frame, inputs) || pages.BuildHzb(frame, true)) {
            return false;
        }

        hasView = true;
        for (uint32 view = 0; view < inputs.viewCount; ++view) {
            const auto buffers =
                pages.BeginView(frame, view,
                                VirtualShadowScreenOf(bench.renderer.Views()[view].view,
                                                      bench.renderer.VirtualShadows().Settings()));
            // 페이지를 주기 전에는 만들 것이 없다.
            if (!buffers || pages.BuildHzb(frame, true) || !pages.FinishView(frame, {}, {})) {
                return false;
            }

            hasView = hasView && !buffers.Value().hzb.IsNull();
            for (uint32 build = 0; build < builds; ++build) {
                if (!pages.BuildHzb(frame, build + 1 == builds)) {
                    return false;
                }
            }

            // 합친 뒤에는 이 화면의 페이지가 없다.
            if (!pages.MergeView(frame) || pages.BuildHzb(frame, true)) {
                return false;
            }
        }

        if (!pages.EndFrame(frame)) {
            return false;
        }

        for (uint32 index = 0; index < graph.PassCount(); ++index) {
            (void)passes.TryPushBack(graph.PassName(GraphPass{index}));
        }

        if (!executes) {
            return true;
        }

        const usize before = bench.graphs.device.DispatchInputs().Size();
        bench.graphs.device.KeepDrawInputs(true);
        const bool done = graph.Execute().IsOk();
        bench.graphs.device.KeepDrawInputs(false);
        ReadConstants(before, poolPages);
        return done;
    }

    // 실행한 CS의 상수에서 실행마다의 플래그와 고르기의 마지막 표시를 읽는다.
    void ReadConstants(usize first, uint32 poolPages) noexcept {
        const auto dispatches = bench.graphs.device.DispatchInputs();
        uint32 run = 0;
        for (usize index = first; index < dispatches.Size(); ++index) {
            const auto& dispatch = dispatches[index];
            if (dispatch.constantBytes == sizeof(VirtualShadowPageConstants)) {
                VirtualShadowPageConstants constants{};
                platform::MemoryCopy(&constants, dispatch.constants, sizeof(constants));
                // 같은 실행의 pass들은 상수가 같다.
                if (constants.virtualShadowPool.x == poolPages &&
                    constants.virtualShadowRun.x != run) {
                    run = constants.virtualShadowRun.x;
                    (void)flags.TryPushBack(constants.virtualShadowFrame.w);
                }
            } else if (dispatch.constantBytes == sizeof(VirtualShadowHzbConstants)) {
                VirtualShadowHzbConstants constants{};
                platform::MemoryCopy(&constants, dispatch.constants, sizeof(constants));
                if (constants.virtualShadowHzbRun.x == poolPages) {
                    (void)lasts.TryPushBack(constants.virtualShadowHzbRun.z);
                }
            }
        }
    }

    usize Count(StringView name) const noexcept {
        usize count = 0;
        for (const StringView pass : passes) {
            count += pass == name ? 1u : 0u;
        }

        return count;
    }

    // from번째부터 찾은 name의 자리다. 없으면 pass의 수다.
    usize Find(StringView name, usize from) const noexcept {
        while (from < passes.Size() && passes[from] != name) {
            ++from;
        }

        return from;
    }

    // HZB의 pass가 하나도 없는 프레임이었다.
    bool HasNoHzb() const noexcept {
        return pages.Hzb().IsNull() && !hasView && Count(NewPass) == 0 && Count(ClearPass) == 0 &&
               Count(SelectPass) == 0 && Count(BuildPass) == 0;
    }

    bool HasRetired(RenderHandle handle) const noexcept {
        for (const RenderHandle old : retired) {
            if (old == handle) {
                return true;
            }
        }

        return false;
    }

    Bench& bench;
    LightGridPipelines scans;
    VirtualShadowPagesGpu pages;
    Array<RenderHandle> retired;
    Array<StringView> passes;
    // 실행(화면)마다의 플래그와, 고르기마다의 마지막 표시다.
    Array<uint32> flags;
    Array<uint32> lasts;
    uint64 number = 1000;
    bool opened = false;
    // 모든 화면이 HZB의 view를 받았다.
    bool hasView = false;
};

// 화면마다 페이지를 준비한 뒤 두 번 만들고 합친다. 막 만든 텍스처의 프레임만 첫 실행이 모든
// 페이지의 bit를 끈다.
TEST(VirtualShadowHzbGpu_BuildsForEveryViewInOrder) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    bench.viewCount = 2;
    REQUIRE(bench.opened && bench.Start());
    PagesBench frames(bench);
    REQUIRE(frames.opened);
    RenderHandle texture;
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(frames.Frame(true));
        CHECK(frames.hasView && !frames.pages.Hzb().IsNull());
        CHECK(frames.Count(NewPass) == (frame == 0 ? 1u : 0u));
        CHECK(frame == 0 || frames.pages.Hzb() == texture);
        texture = frames.pages.Hzb();
        usize at = 0;
        for (uint32 view = 0; view < 2; ++view) {
            at = frames.Find(InitPass, at);
            const usize merge = frames.Find(MergePass, at);
            REQUIRE(merge < frames.passes.Size());
            for (uint32 build = 0; build < 2; ++build) {
                const usize clear = frames.Find(ClearPass, at);
                const usize select = frames.Find(SelectPass, clear);
                const usize made = frames.Find(BuildPass, select);
                CHECK(at < clear && clear < select && select < made && made < merge);
                at = made;
            }

            CHECK(frames.Find(ClearPass, at) > merge);
            at = merge;
        }

        REQUIRE(frames.flags.Size() == 2);
        CHECK(((frames.flags[0] & RunResetHzb) != 0) == (frame == 0));
        CHECK((frames.flags[1] & RunResetHzb) == 0);
        REQUIRE(frames.lasts.Size() == 4);
        CHECK(frames.lasts[0] == 0 && frames.lasts[1] == 1);
        CHECK(frames.lasts[2] == 0 && frames.lasts[3] == 1);
    }

    CHECK(!frames.HasRetired(texture));
    frames.pages.Release(bench.graphs.device, frames.retired);
    CHECK(frames.pages.Hzb().IsNull() && frames.HasRetired(texture));
}

// 끄면 텍스처를 놓고 pass도 없다. 다시 켜거나 풀의 크기를 바꾸면 새로 만들고, 지난 페이지의 bit를
// 믿지 않는다.
TEST(VirtualShadowHzbGpu_FollowsTheSettingAndThePool) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened && bench.Start());
    PagesBench frames(bench);
    REQUIRE(frames.opened);
    REQUIRE(frames.Frame(false));
    CHECK(frames.HasNoHzb() && frames.lasts.IsEmpty());
    REQUIRE(frames.flags.Size() == 1);
    CHECK((frames.flags[0] & RunResetHzb) == 0);

    // 페이지는 이어 쓰면서 HZB만 새로 생긴다.
    REQUIRE(frames.Frame(true));
    CHECK(frames.Count(NewPass) == 1 && frames.Count(BuildPass) == 2);
    REQUIRE(frames.flags.Size() == 1);
    CHECK(frames.flags[0] == (frames.flags[0] | RunResetHzb));
    CHECK((frames.flags[0] & 2u) == 0);
    const RenderHandle first = frames.pages.Hzb();
    const RenderHandle depths = frames.pages.Depths();
    REQUIRE(frames.Frame(false));
    CHECK(frames.HasNoHzb() && frames.HasRetired(first));
    CHECK(frames.pages.Depths() == depths);
    REQUIRE(frames.Frame(true));
    CHECK(frames.Count(NewPass) == 1);
    const RenderHandle second = frames.pages.Hzb();
    CHECK(second != first);
    REQUIRE(frames.Frame(true));
    CHECK(frames.Count(NewPass) == 0 && frames.pages.Hzb() == second);

    REQUIRE(frames.Frame(true, PoolPages * 2));
    CHECK(frames.Count(NewPass) == 1 && frames.HasRetired(second));
    CHECK(frames.pages.Hzb() != second);
    REQUIRE(frames.flags.Size() == 1);
    CHECK((frames.flags[0] & RunResetHzb) != 0);
}

// 만들지 못하면 Warning 한 번 뒤 없이 그린다. 끄거나 풀의 크기를 바꾸면 다시 해 본다.
TEST(VirtualShadowHzbGpu_MissingTextureIsReportedOnce) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened && bench.Start());
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    PagesBench frames(bench);
    REQUIRE(frames.opened);
    REQUIRE(frames.Frame(true, PoolPages, 2, false));
    CHECK(frames.Count(NewPass) == 1 && logs.Count(LogLevel::Warning, NotCreated) == 0);
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(frames.Frame(true));
        CHECK(frames.HasNoHzb());
        CHECK(logs.Count(LogLevel::Warning, NotCreated) == 1);
    }

    // 풀의 크기를 바꾸면 다시 만든다. 한 번 준비된 텍스처는 그 뒤에 실패로 보지 않는다.
    REQUIRE(frames.Frame(true, PoolPages * 2));
    CHECK(frames.Count(NewPass) == 1);
    REQUIRE(frames.Frame(true, PoolPages * 2));
    CHECK(frames.Count(NewPass) == 0 && frames.hasView);

    // 끄면 실패를 잊는다.
    REQUIRE(frames.Frame(true, PoolPages, 2, false));
    REQUIRE(frames.Frame(true));
    CHECK(frames.HasNoHzb() && logs.Count(LogLevel::Warning, NotCreated) == 2);
    REQUIRE(frames.Frame(false));
    REQUIRE(frames.Frame(true));
    CHECK(frames.Count(NewPass) == 1 && frames.hasView);
    CHECK(logs.CountAll(LogLevel::Warning) == 2);
}

// 잘 쓰던 텍스처를 잃으면 만들지 못한 것으로 보지 않고 새로 만든다.
TEST(VirtualShadowHzbGpu_LostTextureIsMadeAgain) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened && bench.Start());
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    PagesBench frames(bench);
    REQUIRE(frames.opened && frames.Frame(true) && frames.Frame(true));
    CHECK(frames.Count(NewPass) == 0);
    const RenderHandle lost = frames.pages.Hzb();
    REQUIRE(bench.graphs.handles.BeginRetire(lost));
    REQUIRE(frames.Frame(true));
    CHECK(frames.Count(NewPass) == 1 && frames.hasView && frames.pages.Hzb() != lost);
    REQUIRE(frames.flags.Size() == 1);
    CHECK((frames.flags[0] & RunResetHzb) != 0);
    CHECK(logs.CountAll(LogLevel::Warning) == 0);
}

// 열지 않았거나 텍스처가 없으면 입력 오류다.
TEST(VirtualShadowHzbGpu_RejectsCallsOutOfOrder) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened);
    Array<RenderHandle> retired(bench.graphs.allocator);
    RenderGraph graph(bench.graphs.Next());
    const SceneGpuFrame frame{bench.graphs.device,
                              bench.graphs.handles,
                              graph,
                              bench.cache,
                              bench.shaders.set,
                              retired,
                              1000};
    const auto isRejected = [](const Result<void>& result) noexcept {
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    VirtualShadowHzbGpu hzb(bench.graphs.allocator);
    CHECK(isRejected(hzb.BeginFrame(frame, PoolPages, true)));
    REQUIRE(hzb.Open(bench.shaders.set));
    CHECK(isRejected(hzb.BeginFrame(frame, 0, true)));
    CHECK(isRejected(hzb.Build(frame, {})));
    REQUIRE(hzb.BeginFrame(frame, PoolPages, true));
    CHECK(hzb.IsReady() && hzb.IsNew() && !hzb.View().IsNull());
    CHECK(isRejected(hzb.Build(frame, {})));
    hzb.Release(retired);
    hzb.Release(retired);
    CHECK(retired.Size() == 1 && hzb.Handle().IsNull());
}

} // namespace rocks::render::virtual_shadow_hzb_gpu_tests
