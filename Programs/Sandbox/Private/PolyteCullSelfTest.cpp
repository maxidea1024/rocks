#include "PolyteCullSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestMesh.h"
#include "SandboxShaders.h"
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/Memory.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererPolyte.h>
#include <Renderer/SceneGpuFrame.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace layout = polyte_layout;
using render::PolyteCullAnswer;
using render::PolyteCullChoice;
using shader::ShaderFloat4;

constexpr IntVec2 CullScreen{1280, 720};
constexpr IntVec2 CullHzbSize{640, 360};
constexpr uint32 CullHzbMips = 10;
constexpr float CullNear = 10.0f;
constexpr float CullOrthoFar = 5000.0f;
// 원근 view에서 700 cm에 있는 가림이다.
constexpr float PerspectiveOccluder = CullNear / 700.0f;
constexpr float OrthoOccluder = 0.75f;
// float로 계산한 셰이더와 답이 갈릴 수 있는 폭이다.
constexpr double CullRelativeTolerance = 2.0e-5;
constexpr double CullPixelTolerance = 0.02;
constexpr uint32 MaxStreamingFrames = 32;
constexpr uint32 MaxGrowthFrames = 64;
// world 자리가 커도 카메라에 상대적으로 계산하는지 본다.
const Vec3d CullCameraPlace(1203040.0, -508030.0, 3020.0);

struct PolyteCullTest {
    const char* backend = "";
    uint32 frame = 0;
    uint32 failures = 0;

    bool Check(bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures;
            printf("  [FAIL] %s Polyte culling, frame %u: %s\n", backend, frame, what);
        }

        return condition;
    }
};

// GPU가 고른 것이다. mainCount는 Post가 시작할 때까지의 수다.
struct PolyteCullResult {
    explicit PolyteCullResult(Allocator& allocator) noexcept : words(allocator) {
    }

    uint32 state[layout::PolyteStateWords] = {};
    // 항목마다 PolyteItemWords개다.
    Array<uint32> words;
    render::PolyteCullCounters counters;
    uint32 mainCount = 0;
};

struct PolyteCullCase {
    // 볼 view의 첫 번호와 수다.
    uint32 firstView = 0;
    uint32 viewCount = 1;
    bool occlusion = false;
    float previousDepth = 0.0f;
    float currentDepth = 0.0f;
};

// 정렬할 수 있는 이름이다: view, 행, cluster 자리.
uint64 PolyteKey(uint32 view, uint32 row, uint32 cluster) noexcept {
    return uint64{view} << 56 | uint64{row & layout::PolyteRowMask} << 32 | cluster;
}

render::PolyteCullView MakePolyteTestView(bool ortho) noexcept {
    // 앞, 오른쪽, 위다(서로 직교한다).
    const Vec3 forward(0.8f, 0.6f, 0.0f);
    const Vec3 right(-0.6f, 0.8f, 0.0f);
    const float aspect = static_cast<float>(CullScreen.x) / static_cast<float>(CullScreen.y);
    // 직교의 가로 반은 800 cm다.
    const float scaleX = ortho ? 1.0f / 800.0f : 1.0f;
    const float scaleY = scaleX * aspect;
    render::PolyteCullView view;
    render::PolyteCullCamera& camera = view.current;
    const float along[3] = {forward.x, forward.y, forward.z};
    const float across[3] = {right.x, right.y, right.z};
    for (uint32 axis = 0; axis < 3; ++axis) {
        camera.translatedToClip[axis][0] = across[axis] * scaleX;
        camera.translatedToClip[axis][1] = axis == 2 ? scaleY : 0.0f;
        camera.translatedToClip[axis][2] = ortho ? -along[axis] / CullOrthoFar : 0.0f;
        camera.translatedToClip[axis][3] = ortho ? 0.0f : along[axis];
    }

    camera.translatedToClip[3][2] = ortho ? 1.0f : CullNear;
    camera.translatedToClip[3][3] = ortho ? 1.0f : 0.0f;
    camera.viewToClip[0][0] = scaleX;
    camera.viewToClip[1][1] = scaleY;
    camera.viewToClip[2][2] = ortho ? -1.0f / CullOrthoFar : 0.0f;
    camera.viewToClip[2][3] = ortho ? 0.0f : 1.0f;
    camera.viewToClip[3][2] = ortho ? 1.0f : CullNear;
    camera.viewToClip[3][3] = ortho ? 1.0f : 0.0f;
    render::SplitDoubleFloat(CullCameraPlace, camera.positionHigh, camera.positionLow);
    camera.viewSize = CullScreen;
    camera.hzbSize = CullHzbSize;
    camera.hzbMips = CullHzbMips;
    view.previous = camera;
    view.forward = shader::ShaderFloat3{forward.x, forward.y, forward.z};
    view.nearPlane = CullNear;
    view.nearClip = !ortho;
    return view;
}

// 카메라에서 앞으로 ahead, 오른쪽으로 side cm인 자리다.
Vec3d PolytePlace(double ahead, double side) noexcept {
    return CullCameraPlace + Vec3d(0.8 * ahead - 0.6 * side, 0.6 * ahead + 0.8 * side, 0.0);
}

// GPU Scene 항목 하나다. 이전 프레임도 같은 자리다.
bool AppendPolyteInstance(Array<ShaderFloat4>& scene, const Mat4d& linear, const Vec3d& position,
                          uint32 meshRow, float worldPad = 0.0f) noexcept {
    const usize first = scene.Size();
    if (!scene.TryResize(first + render::GpuSceneInstanceFloat4Count)) {
        return false;
    }

    ShaderFloat4* const entry = &scene[first];
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    render::SplitDoubleFloat(position, high, low);
    const float offsets[3] = {low.x, low.y, low.z};
    entry[render::GpuSceneCurrentPositionFloat4] = ShaderFloat4{high.x, high.y, high.z, 0.0f};
    for (uint32 column = 0; column < 3; ++column) {
        entry[render::GpuSceneCurrentMatrixFloat4 + column] = ShaderFloat4{
            static_cast<float>(linear.m[column]), static_cast<float>(linear.m[4 + column]),
            static_cast<float>(linear.m[8 + column]), offsets[column]};
    }

    for (uint32 row = 0; row < 4; ++row) {
        entry[render::GpuScenePreviousPositionFloat4 + row] =
            entry[render::GpuSceneCurrentPositionFloat4 + row];
    }

    entry[render::GpuSceneBoundsExtentFloat4] = ShaderFloat4{100.5f, 100.5f, 100.5f, 0.0f};
    entry[render::GpuSceneWorldOffsetFloat4] =
        ShaderFloat4{worldPad, 0.0f, static_cast<float>(meshRow), 0.0f};
    return true;
}

// 깊이가 모두 depth인 HZB다.
Result<render::GraphTextureView> MakePolyteTestHzb(render::RenderGraph& graph,
                                                   float depth) noexcept {
    static TraceScopeName passName("Sandbox.PolyteTestHzb");
    using Out = Result<render::GraphTextureView>;
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(CullHzbSize.x);
    desc.height = static_cast<uint32>(CullHzbSize.y);
    desc.mipLevels = CullHzbMips;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "PolyteTestHzb");
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    for (uint32 mip = 0; mip < CullHzbMips; ++mip) {
        render::GraphPassAccesses accesses(graph);
        render::GraphColorTarget target;
        target.texture = texture.Value();
        target.clear = graphics::ClearColor{depth, 0.0f, 0.0f, 0.0f};
        target.mipLevel = mip;
        accesses.ColorTarget(target);
        auto cleared =
            graph.AddPass(passName, render::GraphPassKind::Raster, render::GraphPassFlags::None,
                          accesses, [](render::GraphPassContext&) noexcept {});
        if (!cleared) {
            return Out::Failure(cleared.Error());
        }
    }

    graphics::TextureViewDesc view;
    view.mipCount = CullHzbMips;
    return graph.CreateTextureView(texture.Value(), view);
}

// 렌더러의 Polyte 자원과 culling을 한 프레임씩 돌린다.
class PolyteCullRun {
public:
    PolyteCullRun(PolyteCullTest& test, graphics::Device& device, Allocator& allocator,
                  render::ShaderSet& shaders) noexcept
        : test_(test), device_(device), shaders_(shaders), handles_(allocator),
          pool_(allocator, device), arena_(allocator), cache_(allocator, device),
          retired_(allocator), polyte_(allocator), gpu_(allocator), culling_(allocator),
          scene_(allocator), candidates_(allocator), pages_(allocator), allocator_(allocator) {
    }

    bool Open(PolyteTestMesh& large, PolyteTestMesh& small) noexcept;
    // 한 프레임을 돌리고 GPU가 고른 것을 out에 읽는다.
    bool Step(const PolyteCullCase& drawn, PolyteCullResult& out) noexcept;
    // 읽은 것을 CPU 기준과 견준다. 고른 수를 돌려준다.
    usize Compare(const PolyteCullCase& drawn, const PolyteCullResult& result,
                  float occluder) noexcept;
    void Close() noexcept;

    bool IsStreaming(uint32 pageCount) const noexcept {
        const render::PolyteStreamingStats stats = polyte_.Streaming().Stats();
        return stats.rootPages + stats.streamingPages < pageCount;
    }

    render::PolyteCullGpu& Culling() noexcept {
        return culling_;
    }

private:
    bool AddInstances() noexcept;
    bool MirrorPages() noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame, const PolyteCullCase& drawn,
                   render::RenderHandle& state, render::RenderHandle& visible,
                   render::PolyteCullCapacity& capacity) noexcept;
    bool ReadWords(render::RenderHandle handle, uint64 firstWord, Span<uint32> out) noexcept;
    void RetireAll() noexcept;

    PolyteCullTest& test_;
    graphics::Device& device_;
    render::ShaderSet& shaders_;
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    Array<render::RenderHandle> retired_;
    render::RendererPolyte polyte_;
    render::PolyteGpu gpu_;
    render::PolyteCullGpu culling_;
    render::PolyteCullView views_[2];
    Array<ShaderFloat4> scene_;
    Array<render::PolyteCullCandidate> candidates_;
    // 올린 page를 자리에 놓은 사본이다.
    Array<uint32> pages_;
    Allocator& allocator_;
};

bool PolyteCullRun::Open(PolyteTestMesh& large, PolyteTestMesh& small) noexcept {
    render::PolyteCaps caps = render::PolyteCapsOf(device_);
    polyte_.SetCaps(caps);
    polyte_.SetSettings(render::PolyteSettings{});
    views_[0] = MakePolyteTestView(false);
    views_[1] = MakePolyteTestView(true);
    return test_.Check(culling_.Open(shaders_).IsOk(), "the culling shaders open") &&
           test_.Check(polyte_.TrackMesh(0, large.Desc()).IsOk() &&
                           polyte_.TrackMesh(1, small.Desc()).IsOk(),
                       "the renderer takes the meshes") &&
           test_.Check(AddInstances(), "the instances are written");
}

bool PolyteCullRun::AddInstances() noexcept {
    const uint32 large = polyte_.RowOf(0) + 1;
    const uint32 small = polyte_.RowOf(1) + 1;
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Mat4d other = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1));
    struct Instance {
        Mat4d linear;
        Vec3d position;
        uint32 mesh = 0;
        float worldPad = 0.0f;
        uint32 flags = 0;
    };

    const Instance instances[] = {
        {turn, PolytePlace(500.0, -120.0), large},
        {Mat4d::Scale(Vec3d(2.0, 0.5, 1.2)) * other, PolytePlace(1000.0, 300.0), large},
        // 거울로 뒤집었다.
        {Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) * turn, PolytePlace(3000.0, 100.0), large},
        // 가까운 평면을 지난다.
        {Mat4d::Scale(Vec3d(0.5, 0.5, 0.5)), PolytePlace(40.0, 0.0), small},
        // 화면 가장자리에 걸친다.
        {other, PolytePlace(790.0, 790.0), large, 5.0f},
        {turn, PolytePlace(0.0, -3000.0), small, 0.0f, layout::PolyteAlwaysVisible},
        // 카메라의 뒤다.
        {turn, PolytePlace(-600.0, 0.0), large},
        // Polyte가 없다.
        {turn, PolytePlace(600.0, 0.0), 0}};
    uint32 row = 0;
    for (const Instance& instance : instances) {
        if (!AppendPolyteInstance(scene_, instance.linear, instance.position, instance.mesh,
                                  instance.worldPad)) {
            return false;
        }

        for (uint32 view = 0; view < 2; ++view) {
            if (!candidates_.TryPushBack(render::PolyteCullCandidate{row | instance.flags, view})) {
                return false;
            }
        }

        ++row;
    }

    return true;
}

bool PolyteCullRun::MirrorPages() noexcept {
    const render::PolytePageStreaming& streaming = polyte_.Streaming();
    if (!pages_.TryResize(usize{streaming.SlotCount()} * layout::PolyteStreamingPageWords)) {
        return false;
    }

    for (const render::PolytePageUpload& upload : streaming.Uploads()) {
        platform::MemoryCopy(pages_.Data() + usize{upload.unit} * layout::PolyteRootPageWords,
                             streaming.UploadData().Data() + upload.firstByte, upload.byteCount);
    }

    return true;
}

bool PolyteCullRun::AddPasses(const render::SceneGpuFrame& frame, const PolyteCullCase& drawn,
                              render::RenderHandle& state, render::RenderHandle& visible,
                              render::PolyteCullCapacity& capacity) noexcept {
    if (!gpu_.Prepare(frame, polyte_) || gpu_.Binding() == nullptr) {
        return test_.Check(false, "the Polyte buffers are ready");
    }

    auto scene = render::UploadFloat4Buffer(frame.graph, scene_.View(), "PolyteTestScene");
    Array<render::PolyteCullCandidate> candidates(allocator_);
    bool ok = scene.IsOk();
    for (const render::PolyteCullCandidate& candidate : candidates_) {
        if (candidate.view >= drawn.firstView &&
            candidate.view < drawn.firstView + drawn.viewCount) {
            ok = ok && candidates
                           .TryPushBack(render::PolyteCullCandidate{
                               candidate.row, candidate.view - drawn.firstView})
                           .IsOk();
        }
    }

    render::PolyteCullView views[2] = {views_[drawn.firstView], views_[1]};
    for (render::PolyteCullView& view : views) {
        view.occlusion = drawn.occlusion;
    }

    render::PolyteCullInputs inputs;
    render::GraphTextureView currentHzb;
    if (drawn.occlusion) {
        auto previous = MakePolyteTestHzb(frame.graph, drawn.previousDepth);
        auto current = MakePolyteTestHzb(frame.graph, drawn.currentDepth);
        ok = ok && previous.IsOk() && current.IsOk();
        inputs.previousHzb = previous ? previous.Value() : render::GraphTextureView{};
        currentHzb = current ? current.Value() : render::GraphTextureView{};
    }

    if (!test_.Check(ok, "the test inputs are uploaded")) {
        return false;
    }

    inputs.scene = scene.Value();
    inputs.meshes = gpu_.Binding();
    inputs.candidates = candidates.View();
    inputs.views = Span<const render::PolyteCullView>(views, drawn.viewCount);
    auto output = culling_.AddMain(frame, polyte_.Settings(), inputs);
    if (!test_.Check(output.IsOk() && !output.Value().IsEmpty() &&
                         output.Value().needsPost == drawn.occlusion &&
                         culling_.AddPost(frame, currentHzb).IsOk() &&
                         culling_.AddCounters(frame).IsOk(),
                     "the culling passes are recorded")) {
        return false;
    }

    auto stateHandle =
        frame.graph.ExportBuffer(output.Value().state, graphics::ResourceAccess::CopySource);
    auto visibleHandle =
        frame.graph.ExportBuffer(output.Value().visible, graphics::ResourceAccess::CopySource);
    state = stateHandle ? stateHandle.Value() : render::RenderHandle{};
    visible = visibleHandle ? visibleHandle.Value() : render::RenderHandle{};
    capacity = output.Value().capacity;
    return test_.Check(stateHandle.IsOk() && visibleHandle.IsOk(), "the results are exported");
}

bool PolyteCullRun::ReadWords(render::RenderHandle handle, uint64 firstWord,
                              Span<uint32> out) noexcept {
    if (out.IsEmpty()) {
        return true;
    }

    auto buffer = handles_.Buffer(handle);
    return buffer && device_
                         .ReadBuffer(buffer.Value(), firstWord * sizeof(uint32),
                                     Span<uint8>(reinterpret_cast<uint8*>(out.Data()),
                                                 out.Size() * sizeof(uint32)))
                         .IsOk();
}

bool PolyteCullRun::Step(const PolyteCullCase& drawn, PolyteCullResult& out) noexcept {
    ++test_.frame;
    culling_.Collect(device_, polyte_.Settings());
    culling_.Request(device_, handles_, retired_);
    if (!test_.Check(polyte_.Update(test_.frame).IsOk() && MirrorPages(),
                     "the page streaming is updated")) {
        return false;
    }

    render::RenderHandle state;
    render::RenderHandle visible;
    render::PolyteCullCapacity capacity;
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device_;
        graphDesc.handles = &handles_;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = test_.frame;
        render::RenderGraph graph(graphDesc);
        const render::SceneGpuFrame frame{device_,  handles_, graph,      cache_,
                                          shaders_, retired_, test_.frame};
        ok = AddPasses(frame, drawn, state, visible, capacity);
        const auto executed =
            ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        if (ok && !executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = ok && test_.Check(executed.IsOk(), "the graph executes");
    }

    ok = device_.WaitIdle().IsOk() && ok && ReadWords(state, 0, Span<uint32>(out.state));
    if (ok) {
        const uint32 front = out.state[layout::PolyteStateSoftware];
        const uint32 back = out.state[layout::PolyteStateHardware];
        out.mainCount =
            out.state[layout::PolyteStateMainSoftware] + out.state[layout::PolyteStateMainHardware];
        ok = test_.Check(uint64{front} + back <= capacity.visible,
                         "the visible list stays inside its buffer") &&
             out.words.TryResize((usize{front} + back) * layout::PolyteItemWords).IsOk();
        const usize split = usize{front} * layout::PolyteItemWords;
        ok = ok && ReadWords(visible, 0, Span<uint32>(out.words.Data(), split)) &&
             ReadWords(visible, uint64{capacity.visible - back} * layout::PolyteItemWords,
                       Span<uint32>(out.words.Data() + split, out.words.Size() - split));
        (void)test_.Check(ok, "the visible clusters read back");
    }

    for (const render::RenderHandle handle : {state, visible}) {
        if (!handle.IsNull()) {
            (void)retired_.TryPushBack(handle);
        }
    }

    out.counters = culling_.Counters();
    RetireAll();
    ok = arena_.Reset().IsOk() && ok;
    return ok;
}

usize PolyteCullRun::Compare(const PolyteCullCase& drawn, const PolyteCullResult& result,
                             float occluder) noexcept {
    render::PolyteCullReferenceInputs inputs;
    const render::PolytePageStreaming& streaming = polyte_.Streaming();
    inputs.tables.pages = pages_.View();
    inputs.tables.hierarchy = streaming.Hierarchy();
    inputs.tables.meshes = streaming.MeshRows();
    inputs.tables.leaves = streaming.Leaves();
    inputs.scene = scene_.View();
    inputs.candidates = candidates_.View();
    inputs.views = views_;
    inputs.settings = polyte_.Settings();
    inputs.occluderDepth = occluder;
    inputs.relativeTolerance = CullRelativeTolerance;
    inputs.pixelTolerance = CullPixelTolerance;
    Array<PolyteCullChoice> expected(allocator_);
    Array<uint64> chosen(allocator_);
    bool ok = render::SelectPolyteClusters(inputs, expected).IsOk();
    const usize count = result.words.Size() / layout::PolyteItemWords;
    for (usize index = 0; ok && index < count; ++index) {
        const uint32* item = &result.words[index * layout::PolyteItemWords];
        const uint32 view = (item[2] & layout::PolyteItemViewMask) + drawn.firstView;
        const bool hardware = (item[2] & layout::PolyteItemHardware) != 0;
        // 아래 비교가 하드웨어 bit을 따로 보도록 맨 아래에 둔다.
        ok = chosen.TryPushBack(PolyteKey(view, item[0], item[1]) << 1 | (hardware ? 1u : 0u))
                 .IsOk();
    }

    if (!test_.Check(ok, "the CPU reference selects its clusters")) {
        return 0;
    }

    algo::Sort(chosen.View());
    algo::Sort(expected.View(), [](const PolyteCullChoice& a, const PolyteCullChoice& b) noexcept {
        return PolyteKey(a.view, a.row, a.cluster) < PolyteKey(b.view, b.row, b.cluster);
    });
    uint32 missing = 0;
    uint32 unexpected = 0;
    uint32 repeated = 0;
    uint32 wrongRaster = 0;
    uint32 uncertain = 0;
    uint32 wanted = 0;
    usize at = 0;
    for (const PolyteCullChoice& choice : expected) {
        if (choice.view < drawn.firstView || choice.view >= drawn.firstView + drawn.viewCount) {
            continue;
        }

        ++wanted;
        uncertain += choice.chosen == PolyteCullAnswer::Maybe ? 1u : 0u;
        const uint64 key = PolyteKey(choice.view, choice.row, choice.cluster);
        for (; at < chosen.Size() && chosen[at] >> 1 < key; ++at) {
            ++unexpected;
        }

        if (at == chosen.Size() || chosen[at] >> 1 != key) {
            missing += choice.chosen == PolyteCullAnswer::Yes ? 1u : 0u;
            continue;
        }

        const bool hardware = (chosen[at] & 1u) != 0;
        wrongRaster += (choice.hardware == PolyteCullAnswer::Yes && !hardware) ||
                               (choice.hardware == PolyteCullAnswer::No && hardware)
                           ? 1u
                           : 0u;
        for (++at; at < chosen.Size() && chosen[at] >> 1 == key; ++at) {
            ++repeated;
        }
    }

    unexpected += static_cast<uint32>(chosen.Size() - at);
    if (missing + unexpected + repeated + wrongRaster != 0) {
        printf("    of %u expected clusters (%u uncertain) and %zu chosen: missing %u, unexpected "
               "%u, repeated %u, wrong rasterizer %u\n",
               wanted, uncertain, count, missing, unexpected, repeated, wrongRaster);
    }

    (void)test_.Check(missing == 0, "every expected cluster is chosen");
    (void)test_.Check(unexpected == 0, "no other cluster is chosen");
    (void)test_.Check(repeated == 0, "no cluster is chosen twice");
    (void)test_.Check(wrongRaster == 0, "the rasterizer follows the edge length");
    (void)test_.Check(wanted > 0 && uncertain * 10 <= wanted,
                      "the comparison leaves few clusters open");
    return count;
}

void PolyteCullRun::RetireAll() noexcept {
    for (const render::RenderHandle handle : retired_) {
        auto begun = handles_.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device_, handle, begun.Value());
            (void)handles_.Remove(handle);
        }
    }

    retired_.Clear();
}

void PolyteCullRun::Close() noexcept {
    polyte_.UntrackMesh(0);
    polyte_.UntrackMesh(1);
    polyte_.Streaming().CollectReleased();
    culling_.Release(device_, retired_);
    gpu_.Release(retired_);
    (void)test_.Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
    RetireAll();
    (void)test_.Check(handles_.Count() == 0, "the handle table is empty at the end");
}

void RunPolyteCullCases(PolyteCullTest& test, PolyteCullRun& run, Allocator& allocator,
                        uint32 pageCount) noexcept {
    PolyteCullResult result(allocator);
    PolyteCullCase both;
    both.viewCount = 2;
    // page가 올라오는 동안에도 기준과 같다.
    bool ok = true;
    uint32 frames = 0;
    do {
        ok = run.Step(both, result);
        if (ok) {
            (void)run.Compare(both, result, 0.0f);
        }

        ++frames;
    } while (ok && run.IsStreaming(pageCount) && frames < MaxStreamingFrames);
    if (!ok || !test.Check(frames > 1 && !run.IsStreaming(pageCount), "every page is loaded")) {
        return;
    }

    PolyteCullCase view;
    ok = run.Step(view, result);
    const usize all = ok ? run.Compare(view, result, 0.0f) : 0;
    // 이전 HZB가 모두 가렸지만 지금은 아무것도 가리지 않는다.
    view.occlusion = true;
    view.previousDepth = 1.0f;
    ok = ok && run.Step(view, result);
    if (ok) {
        const usize recovered = run.Compare(view, result, 0.0f);
        (void)test.Check(result.mainCount < recovered && recovered == all,
                         "the second pass recovers what the first one hid");
    }

    for (const uint32 index : {0u, 1u}) {
        view.firstView = index;
        view.previousDepth = index == 0 ? PerspectiveOccluder : OrthoOccluder;
        view.currentDepth = view.previousDepth;
        ok = ok && run.Step(view, result);
        if (ok) {
            const usize count = run.Compare(view, result, view.currentDepth);
            // 두 단계의 반올림이 다르면 경계의 cluster 한둘이 뒤에 나올 수 있다.
            (void)test.Check(result.mainCount + 2 >= count, "nothing hidden twice comes back");
            (void)test.Check(index != 0 || count < all, "the occluder hides clusters");
        }
    }

    // 넘친 목록은 자라서 다시 모두 담는다.
    run.Culling().SetCapacity(render::PolyteCullCapacity{8, 8, 8});
    bool overflowed = false;
    for (frames = 0; ok && frames < MaxGrowthFrames; ++frames) {
        ok = run.Step(both, result);
        const render::PolyteCullCapacity& capacity = run.Culling().Capacity();
        const bool full = result.state[layout::PolyteStateNodes] > capacity.nodes ||
                          result.state[layout::PolyteStateClusters] > capacity.clusters ||
                          result.state[layout::PolyteStateVisible] > capacity.visible;
        overflowed = overflowed || full;
        if (!full) {
            break;
        }
    }

    if (ok) {
        (void)test.Check(overflowed && frames < MaxGrowthFrames, "full lists grow until they fit");
        (void)run.Compare(both, result, 0.0f);
    }
}

} // namespace

uint32 RunPolyteCullChecks(const char* name, graphics::Device& device,
                           Allocator& allocator) noexcept {
    PolyteCullTest test;
    test.backend = name;
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s Polyte culling: the device has no 64 bit atomics for Polyte\n",
               name);
        return 0;
    }

    render::ShaderSet* set = shaders::ActiveSet();
    if (!test.Check(set != nullptr, "the active engine shader set is ready")) {
        return test.failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    PolyteTestMesh large(allocator);
    PolyteTestMesh small(allocator);
    if (!test.Check(large.Build(128, 256) && small.Build(12, 24), "the test meshes are built")) {
        return test.failures;
    }

    {
        PolyteCullRun run(test, device, allocator, *set);
        if (run.Open(large, small)) {
            RunPolyteCullCases(test, run, allocator, large.PageCount() + small.PageCount());
        }

        run.Close();
    }

    (void)test.Check(large.IsReleased() && small.IsReleased(),
                     "the renderer released every source");
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunPolyteCullChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s Polyte culling: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
