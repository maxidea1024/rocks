#include "PolyteCullSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestAssembly.h"
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestSkin.h"
#include "PolyteTestSpline.h"
#include "SandboxShaders.h"
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RendererPolyte.h>
#include <Renderer/SceneGpuFrame.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <Shared/SplineMeshLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace layout = polyte_layout;
using render::PolyteCullAnswer;
using render::PolyteCullChoice;
using shader::ShaderFloat4;

// 원근 view에서 700 cm에 있는 가림이다.
constexpr float PerspectiveOccluder = PolyteTestNear / 700.0f;
constexpr float OrthoOccluder = 0.75f;
// float로 계산한 셰이더와 답이 갈릴 수 있는 폭이다.
constexpr double CullRelativeTolerance = 2.0e-5;
constexpr double CullPixelTolerance = 0.02;
constexpr uint32 MaxGrowthFrames = 64;
// 그리기 거리가 있는 묶음 둘이다: 끝 거리만 있는 것과, 최소 거리도 있는 것이다(cm).
constexpr uint32 NearGroup = 1;
constexpr uint32 FarGroup = 2;
constexpr uint32 CullGroupCount = 2;
constexpr float GroupSwitchDistance = 900.0f;
constexpr float GroupEndDistance = 2000.0f;
// 둘째 view의 거리를 재는 둘째 카메라가 앞으로 나가 있는 거리다(cm).
constexpr float SecondCullCameraAhead = 1500.0f;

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

// GPU가 고른 것 하나다. 같은 cluster를 붙임마다 고를 수 있다.
struct PolyteCullPick {
    uint64 cluster = 0;
    // 붙임 번호 + 1이다.
    uint32 attachment = 0;
    bool hardware = false;

    bool IsBefore(const PolyteCullPick& other) const noexcept {
        return cluster != other.cluster ? cluster < other.cluster : attachment < other.attachment;
    }

    bool IsSame(const PolyteCullPick& other) const noexcept {
        return cluster == other.cluster && attachment == other.attachment;
    }
};

PolyteCullPick PickOf(const PolyteCullChoice& choice) noexcept {
    return PolyteCullPick{PolyteKey(choice.view, choice.row, choice.cluster), choice.attachment};
}

// 렌더러의 Polyte 자원과 culling을 한 프레임씩 돌린다.
class PolyteCullRun {
public:
    PolyteCullRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                  render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders), culling_(allocator),
          scene_(allocator), groups_(allocator), custom_(allocator), skin_(allocator),
          candidates_(allocator), allocator_(allocator) {
    }

    // skinned면 large가 스킨 메시이고 그 인스턴스들의 본이 움직인다.
    bool Open(render::ShaderSet& shaders, PolyteTestMesh& large, PolyteTestMesh& small,
              bool skinned = false) noexcept;
    // 한 프레임을 돌리고 GPU가 고른 것을 out에 읽는다.
    bool Step(const PolyteCullCase& drawn, PolyteCullResult& out) noexcept;
    // 읽은 것을 CPU 기준과 견준다. 고른 수를 돌려준다.
    usize Compare(const PolyteCullCase& drawn, const PolyteCullResult& result,
                  float occluder) noexcept;
    // 휘는 구들의 이전 곡선을 지금과 같게 하거나, 앞쪽으로 ahead cm 옮긴 자리에 둔다.
    void SetPreviousCurves(float ahead) noexcept;
    // 두 view가 요청하는 page가 CPU 기준과 같고 모두 올라왔는지 본다. 그 page 수를 돌려준다.
    uint32 CompareRequests() noexcept;
    void Close() noexcept;

    bool IsStreaming() const noexcept {
        return renderer_.IsStreaming();
    }

    PolyteTestRenderer& Renderer() noexcept {
        return renderer_;
    }

    render::PolyteCullGpu& Culling() noexcept {
        return culling_;
    }

private:
    bool AddInstances() noexcept;
    render::PolyteCullReferenceInputs ReferenceInputs() const noexcept;
    uint32 TrianglesOf(Span<const uint32> items) const noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame, const PolyteCullCase& drawn,
                   render::RenderHandle& state, render::RenderHandle& visible,
                   render::PolyteCullCapacity& capacity) noexcept;

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    render::PolyteCullGpu culling_;
    render::PolyteCullView views_[2];
    Array<ShaderFloat4> scene_;
    // 묶음 값이다(묶음마다 InstanceGroupFloat4Count개).
    Array<ShaderFloat4> groups_;
    // 휘는 구들의 값이다(구마다 SplineMeshElementCount개).
    Array<ShaderFloat4> custom_;
    // 스킨 다발이 없으면 비었다.
    PolyteTestSkin skin_;
    Array<render::PolyteCullCandidate> candidates_;
    Allocator& allocator_;
};

bool PolyteCullRun::Open(render::ShaderSet& shaders, PolyteTestMesh& large, PolyteTestMesh& small,
                         bool skinned) noexcept {
    views_[0] = MakePolyteTestView(false);
    views_[1] = MakePolyteTestView(true);
    // 첫 view는 자기 카메라, 둘째 view는 그림자처럼 다른 카메라 둘에서 거리를 잰다.
    views_[0].cullCameraCount = 1;
    views_[1].cullCameraCount = 2;
    views_[1].cullCameras[1] =
        ShaderFloat4{static_cast<float>(PolyteTestForward.x) * SecondCullCameraAhead,
                     static_cast<float>(PolyteTestForward.y) * SecondCullCameraAhead, 0.0f, 0.0f};
    return test_.Check(culling_.Open(shaders).IsOk(), "the culling shaders open") &&
           renderer_.Track(0, large) && renderer_.Track(1, small) &&
           test_.Check((!skinned || skin_.Fill()) && AddInstances(), "the instances are written");
}

bool PolyteCullRun::AddInstances() noexcept {
    const uint32 large = renderer_.MeshRow(0);
    const uint32 small = renderer_.MeshRow(1);
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Mat4d other = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1));
    struct Instance {
        Mat4d linear;
        Vec3d position;
        uint32 mesh = 0;
        float worldPad = 0.0f;
        uint32 flags = 0;
        // 묶음 번호 + 1이고 0이면 낱개다.
        uint32 group = 0;
        // 인스턴스의 자리에서 bounds 중심까지다(world, cm).
        Vec3d boundsOffset{};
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
        {turn, PolytePlace(600.0, 0.0), 0},
        // 두 view 모두의 거리 안이다.
        {turn, PolytePlace(700.0, 200.0), small, 0.0f, 0, NearGroup},
        // 둘째 view의 둘째 카메라에서만 거리 안이다.
        {turn, PolytePlace(1400.0, -300.0), small, 0.0f, 0, NearGroup},
        // 최소 거리보다 가깝다.
        {turn, PolytePlace(800.0, -250.0), small, 0.0f, 0, FarGroup},
        {turn, PolytePlace(1300.0, 500.0), small, 0.0f, 0, FarGroup},
        // 늘 보이는 물체도 거리로는 뺀다.
        {turn, PolytePlace(2500.0, 400.0), small, 0.0f, layout::PolyteAlwaysVisible, NearGroup},
        // 거리는 원점이 아니라 bounds 중심에서 잰다: 원점만 밖인 것과 중심만 밖인 것이다.
        {Mat4d::Scale(Vec3d(0.5, 0.5, 0.5)) * other, PolytePlace(980.0, 60.0), small, 0.0f, 0,
         NearGroup, PolyteTestForward * -180.0},
        {Mat4d::Scale(Vec3d(0.5, 0.5, 0.5)) * turn, PolytePlace(820.0, -60.0), small, 0.0f, 0,
         NearGroup, PolyteTestForward * 180.0}};
    // 휘는 구다. 기울이지 않아 local 방향이 world 방향이다.
    struct Bent {
        Vec3d position;
        uint32 mesh = 0;
        bool mirrored = false;
    };

    const Bent bent[] = {{PolytePlace(480.0, 260.0), large, false},
                         {PolytePlace(580.0, -330.0), small, true},
                         {PolytePlace(1500.0, 250.0), large, true}};
    if (!groups_.TryResize(usize{CullGroupCount} * render::InstanceGroupFloat4Count)) {
        return false;
    }

    const auto limitsOf = [&](uint32 group) noexcept -> ShaderFloat4& {
        return groups_[usize{group - 1} * render::InstanceGroupFloat4Count +
                       render::InstanceGroupDistanceFloat4];
    };
    constexpr float SwitchSquared = GroupSwitchDistance * GroupSwitchDistance;
    limitsOf(NearGroup) = ShaderFloat4{0.0f, 0.0f, 0.0f, SwitchSquared};
    limitsOf(FarGroup) =
        ShaderFloat4{0.0f, 0.0f, SwitchSquared, GroupEndDistance * GroupEndDistance};
    uint32 row = 0;
    for (const Instance& instance : instances) {
        if (!AppendPolyteInstance(scene_, instance.linear, instance.position, instance.mesh,
                                  instance.worldPad)) {
            return false;
        }

        if (!skin_.Values().IsEmpty() && instance.mesh == large) {
            // 하나는 자세가 없다. 처음 모양으로 골라야 한다.
            PolyteTestSkin::Attach(scene_, row == 1 ? PolyteTestPose::None : PolyteTestPose::Moved);
        }

        scene_[usize{row} * render::GpuSceneInstanceFloat4Count +
               render::GpuSceneBoundsExtentFloat4]
            .w = static_cast<float>(instance.group);
        const Vec3d center =
            instance.linear.TryInverse().Value().TransformVector(instance.boundsOffset);
        scene_[usize{row} * render::GpuSceneInstanceFloat4Count +
               render::GpuSceneBoundsCenterFloat4] =
            ShaderFloat4{static_cast<float>(center.x), static_cast<float>(center.y),
                         static_cast<float>(center.z), 0.0f};
        for (uint32 view = 0; view < 2; ++view) {
            if (!candidates_.TryPushBack(render::PolyteCullCandidate{row | instance.flags, view})) {
                return false;
            }
        }

        ++row;
    }

    for (const Bent& instance : bent) {
        const render::RenderSplineMeshDesc spline = BendPolyteTestSphere(instance.mirrored);
        if (!AppendPolyteInstance(scene_, Mat4d::Identity(), instance.position, instance.mesh) ||
            !AppendPolyteSpline(scene_, custom_, spline, spline)) {
            return false;
        }

        for (uint32 view = 0; view < 2; ++view) {
            if (!candidates_.TryPushBack(render::PolyteCullCandidate{row, view})) {
                return false;
            }
        }

        ++row;
    }

    renderer_.LinkAttachments(scene_);
    return true;
}

void PolyteCullRun::SetPreviousCurves(float ahead) noexcept {
    const Vec3 moved(PolyteTestForward * static_cast<double>(ahead));
    for (usize first = 0; first < custom_.Size(); first += render::SplineMeshElementCount) {
        ShaderFloat4* const previous = &custom_[first + render::SplineMeshFloat4Count];
        for (uint32 part = 0; part < render::SplineMeshFloat4Count; ++part) {
            previous[part] = custom_[first + part];
        }

        for (const uint32 place :
             {render::SplineMeshStartPositionFloat4, render::SplineMeshEndPositionFloat4}) {
            previous[place].x += moved.x;
            previous[place].y += moved.y;
            previous[place].z += moved.z;
        }
    }
}

bool PolyteCullRun::AddPasses(const render::SceneGpuFrame& frame, const PolyteCullCase& drawn,
                              render::RenderHandle& state, render::RenderHandle& visible,
                              render::PolyteCullCapacity& capacity) noexcept {
    auto scene = render::UploadFloat4Buffer(frame.graph, scene_.View(), "PolyteTestScene");
    auto groups = render::UploadFloat4Buffer(frame.graph, groups_.View(), "PolyteTestGroups");
    auto custom = render::UploadFloat4Buffer(frame.graph, custom_.View(), "PolyteTestCurves");
    Array<render::PolyteCullCandidate> candidates(allocator_);
    auto skin = skin_.Values().IsEmpty()
                    ? Result<render::GraphBufferView>::Success(render::GraphBufferView{})
                    : render::UploadFloat4Buffer(frame.graph, skin_.Values(), "PolyteTestSkin");
    bool ok = scene.IsOk() && groups.IsOk() && custom.IsOk() && skin.IsOk();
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
        const render::PolyteCullCamera& camera = views[0].current;
        auto previous = MakePolyteTestHzb(frame.graph, camera, drawn.previousDepth);
        auto current = MakePolyteTestHzb(frame.graph, camera, drawn.currentDepth);
        ok = ok && previous.IsOk() && current.IsOk();
        inputs.previousHzb = previous ? previous.Value() : render::GraphTextureView{};
        currentHzb = current ? current.Value() : render::GraphTextureView{};
    }

    if (!test_.Check(ok, "the test inputs are uploaded")) {
        return false;
    }

    inputs.scene = scene.Value();
    inputs.skin = skin.Value();
    inputs.instanceGroups = groups.Value();
    inputs.instanceCustomData = custom.Value();
    inputs.meshes = renderer_.Binding();
    inputs.candidates = candidates.View();
    inputs.views = Span<const render::PolyteCullView>(views, drawn.viewCount);
    auto output = culling_.AddMain(frame, renderer_.Polyte().Settings(), inputs);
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

// 보이는 목록의 항목들이 가리키는 cluster의 삼각형 수를 더한다. voxel cluster는 세지 않는다.
uint32 PolyteCullRun::TrianglesOf(Span<const uint32> items) const noexcept {
    const Span<const uint32> pages = renderer_.Pages();
    uint32 triangles = 0;
    for (usize item = 0; item < items.Size(); item += layout::PolyteItemWords) {
        const uint32 place = items[item + 1];
        const usize header =
            usize{place >> layout::PolytePlaceUnitShift} * layout::PolyteRootPageWords +
            layout::PolytePageHeaderWords +
            usize{place & layout::PolytePlaceClusterBits} * layout::PolyteClusterWords;
        if ((pages[header + layout::PolyteClusterVertexWord] & layout::PolyteVoxels) != 0) {
            continue;
        }

        triangles +=
            (pages[header + layout::PolyteClusterTriangleWord] >> layout::PolyteTriangleCountShift &
             layout::PolyteTriangleCountMask) +
            1;
    }

    return triangles;
}

bool PolyteCullRun::Step(const PolyteCullCase& drawn, PolyteCullResult& out) noexcept {
    culling_.Collect(renderer_.Device(), renderer_.Polyte().Settings());
    culling_.Request(renderer_.Device(), renderer_.Handles(), renderer_.Retired());
    render::RenderHandle state;
    render::RenderHandle visible;
    render::PolyteCullCapacity capacity;
    bool ok = renderer_.RunFrame([&](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame, drawn, state, visible, capacity);
    });
    ok = ok && renderer_.ReadWords(state, 0, Span<uint32>(out.state));
    if (ok) {
        const uint32 front = out.state[layout::PolyteStateSoftware];
        const uint32 back = out.state[layout::PolyteStateHardware];
        out.mainCount =
            out.state[layout::PolyteStateMainSoftware] + out.state[layout::PolyteStateMainHardware];
        ok = test_.Check(uint64{front} + back <= capacity.visible,
                         "the visible list stays inside its buffer") &&
             out.words.TryResize((usize{front} + back) * layout::PolyteItemWords).IsOk();
        const usize split = usize{front} * layout::PolyteItemWords;
        ok = ok && renderer_.ReadWords(visible, 0, Span<uint32>(out.words.Data(), split)) &&
             renderer_.ReadWords(visible, uint64{capacity.visible - back} * layout::PolyteItemWords,
                                 Span<uint32>(out.words.Data() + split, out.words.Size() - split));
        (void)test_.Check(ok, "the visible clusters read back");
        if (ok) {
            const Span<const uint32> words = out.words.View();
            (void)test_.Check(TrianglesOf(words.Left(split)) ==
                                      out.state[layout::PolyteStateSoftwareTriangles] &&
                                  TrianglesOf(words.Slice(split, words.Size() - split)) ==
                                      out.state[layout::PolyteStateHardwareTriangles],
                              "the triangle counters match the visible clusters");
        }
    }

    renderer_.Retire(state);
    renderer_.Retire(visible);
    out.counters = culling_.Counters();
    return renderer_.EndFrame() && ok;
}

render::PolyteCullReferenceInputs PolyteCullRun::ReferenceInputs() const noexcept {
    render::PolyteCullReferenceInputs inputs;
    const render::PolytePageStreaming& streaming = renderer_.Polyte().Streaming();
    inputs.tables.pages = renderer_.Pages();
    inputs.tables.hierarchy = streaming.Hierarchy();
    inputs.tables.meshes = streaming.MeshRows();
    inputs.tables.leaves = streaming.Leaves();
    inputs.tables.attachments = streaming.Attachments();
    inputs.scene = scene_.View();
    inputs.skin = skin_.Values();
    inputs.instanceGroups = groups_.View();
    inputs.instanceCustomData = custom_.View();
    inputs.candidates = candidates_.View();
    inputs.views = views_;
    inputs.settings = renderer_.Polyte().Settings();
    inputs.relativeTolerance = CullRelativeTolerance;
    inputs.pixelTolerance = CullPixelTolerance;
    return inputs;
}

uint32 PolyteCullRun::CompareRequests() noexcept {
    const render::PolytePageStreaming& streaming = renderer_.Polyte().Streaming();
    Array<PolyteCullAnswer> answers(allocator_);
    Array<uint32> certain(allocator_);
    Array<uint32> possible(allocator_);
    const uint32 count = streaming.RequestCount();
    if (!test_.Check(answers.TryResize(count) && certain.TryResize(count) &&
                         possible.TryResize(count) &&
                         render::SelectPolytePageRequests(ReferenceInputs(), answers),
                     "the CPU reference selects its pages")) {
        return 0;
    }

    uint32 missing = 0;
    for (uint32 request = 0; request < count; ++request) {
        certain[request] = answers[request] == PolyteCullAnswer::Yes ? 1u : 0u;
        possible[request] = answers[request] != PolyteCullAnswer::No ? 1u : 0u;
        missing += certain[request] != 0 && !streaming.IsRequestResident(request) ? 1u : 0u;
    }

    const uint32 requested = streaming.Stats().requestedPages;
    const uint32 least = renderer_.PagesNeededFor(certain.View());
    const uint32 most = renderer_.PagesNeededFor(possible.View());
    if (missing != 0 || requested < least || requested > most) {
        printf("    the shader requested %u pages, the reference %u to %u; %u are missing\n",
               requested, least, most, missing);
    }

    (void)test_.Check(missing == 0, "every page the views need is loaded");
    (void)test_.Check(requested >= least && requested <= most,
                      "the shader requests the pages of the reference");
    return requested;
}

usize PolyteCullRun::Compare(const PolyteCullCase& drawn, const PolyteCullResult& result,
                             float occluder) noexcept {
    render::PolyteCullReferenceInputs inputs = ReferenceInputs();
    inputs.occluderDepth = occluder;
    Array<PolyteCullChoice> expected(allocator_);
    Array<PolyteCullPick> chosen(allocator_);
    bool ok = render::SelectPolyteClusters(inputs, expected).IsOk();
    const usize count = result.words.Size() / layout::PolyteItemWords;
    for (usize index = 0; ok && index < count; ++index) {
        const uint32* item = &result.words[index * layout::PolyteItemWords];
        const uint32 view = (item[2] & layout::PolyteItemViewMask) + drawn.firstView;
        const bool hardware = (item[2] & layout::PolyteItemHardware) != 0;
        const uint32 attachment =
            item[2] >> layout::PolyteItemAttachmentShift & layout::PolyteItemAttachmentMask;
        ok = chosen
                 .TryPushBack(
                     PolyteCullPick{PolyteKey(view, item[0], item[1]), attachment, hardware})
                 .IsOk();
    }

    if (!test_.Check(ok, "the CPU reference selects its clusters")) {
        return 0;
    }

    algo::Sort(chosen.View(), [](const PolyteCullPick& a, const PolyteCullPick& b) noexcept {
        return a.IsBefore(b);
    });
    algo::Sort(expected.View(), [](const PolyteCullChoice& a, const PolyteCullChoice& b) noexcept {
        return PickOf(a).IsBefore(PickOf(b));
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
        const PolyteCullPick wantedPick = PickOf(choice);
        for (; at < chosen.Size() && chosen[at].IsBefore(wantedPick); ++at) {
            ++unexpected;
        }

        if (at == chosen.Size() || !chosen[at].IsSame(wantedPick)) {
            missing += choice.chosen == PolyteCullAnswer::Yes ? 1u : 0u;
            continue;
        }

        const bool hardware = chosen[at].hardware;
        wrongRaster += (choice.hardware == PolyteCullAnswer::Yes && !hardware) ||
                               (choice.hardware == PolyteCullAnswer::No && hardware)
                           ? 1u
                           : 0u;
        for (++at; at < chosen.Size() && chosen[at].IsSame(wantedPick); ++at) {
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

void PolyteCullRun::Close() noexcept {
    culling_.Release(renderer_.Device(), renderer_.Retired());
    renderer_.Close();
}

void RunPolyteCullCases(PolyteTestLog& test, PolyteCullRun& run, Allocator& allocator) noexcept {
    PolyteCullResult result(allocator);
    PolyteCullCase both;
    both.viewCount = 2;
    // page가 올라오는 동안에도 기준과 같다.
    bool ok = true;
    uint32 frames = 0;
    constexpr uint32 MaxStreamingFrames = 32;
    do {
        ok = run.Step(both, result);
        if (ok) {
            (void)run.Compare(both, result, 0.0f);
        }

        ++frames;
    } while (ok && run.IsStreaming() && frames < MaxStreamingFrames);
    if (!ok || !test.Check(frames > 1 && !run.IsStreaming(), "every page is loaded")) {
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

    // 가림 앞의 휜 구들이 지난 프레임에는 가림 뒤에 있었다. 이전 곡선으로 가려 Post가 되살린다.
    view.firstView = 0;
    view.previousDepth = view.currentDepth = PerspectiveOccluder;
    run.SetPreviousCurves(1500.0f);
    ok = ok && run.Step(view, result);
    if (ok) {
        const usize count = run.Compare(view, result, view.currentDepth);
        (void)test.Check(result.mainCount + 2 < count,
                         "the first pass looks at the previous curve");
    }

    run.SetPreviousCurves(0.0f);

    // 넘친 목록은 자라서 다시 모두 담는다.
    run.Culling().SetCapacity(render::PolyteCullCapacity{8, 8, 8, 8});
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

// 셰이더가 요청한 page만 올린다. 올라오는 동안에도, 자리가 모자라 내린 뒤에도 기준과 같다.
void RunPolyteRequestCases(PolyteTestLog& test, PolyteCullRun& run, uint32 streamedPages,
                           Allocator& allocator) noexcept {
    // 요청은 몇 프레임 뒤에 온다.
    constexpr uint32 SettleFrames = 24;
    constexpr uint32 SmallPool = 2;
    // page의 크기와 오차는 빌더가 정하므로, 작은 자리보다 많이 요청할 때까지 자세함을 올린다.
    constexpr float FirstPixelsPerEdge = 0.32f;
    constexpr float LastPixelsPerEdge = 0.005f;
    constexpr float NextPixelsPerEdge = 0.7f;
    PolyteCullResult result(allocator);
    PolyteCullCase both;
    both.viewCount = 2;
    bool ok = true;
    uint32 needed = 0;
    for (float pixels = FirstPixelsPerEdge; ok && needed <= SmallPool && pixels > LastPixelsPerEdge;
         pixels *= NextPixelsPerEdge) {
        render::PolyteSettings settings;
        settings.maxPixelsPerEdge = pixels;
        run.Renderer().SetSettings(settings);
        for (uint32 frame = 0; ok && frame < SettleFrames; ++frame) {
            ok = run.Step(both, result);
            if (ok) {
                (void)run.Compare(both, result, 0.0f);
            }
        }

        needed = ok ? run.CompareRequests() : 0;
    }

    if (!ok) {
        return;
    }

    const render::PolytePageStreaming& streaming = run.Renderer().Polyte().Streaming();
    if (!test.Check(needed > SmallPool && needed < streamedPages,
                    "the views need a part of the pages")) {
        printf("    %u of %u pages\n", needed, streamedPages);
        return;
    }

    (void)test.Check(streaming.Stats().evictedPages == 0, "nothing is evicted while there is room");
    run.Renderer().SetStreamingPages(SmallPool);
    for (uint32 frame = 0; ok && frame < SettleFrames; ++frame) {
        ok = run.Step(both, result);
        if (ok) {
            (void)run.Compare(both, result, 0.0f);
        }
    }

    const render::PolyteStreamingStats stats = streaming.Stats();
    (void)test.Check(ok && stats.evictedPages != 0 && stats.streamingPages <= SmallPool,
                     "a small pool drops pages");
    (void)test.Check(streaming.Quality() < 1.0f, "a small pool lowers the detail");
}

// 붙임에서 고른 cluster 수다.
uint32 AttachedCount(const PolyteCullResult& result) noexcept {
    uint32 count = 0;
    for (usize item = 0; item < result.words.Size(); item += layout::PolyteItemWords) {
        const uint32 attachment = result.words[item + 2] >> layout::PolyteItemAttachmentShift &
                                  layout::PolyteItemAttachmentMask;
        count += attachment != 0 ? 1u : 0u;
    }

    return count;
}

// 구와 잎 다발을 붙인 조립 메시다. 본이 없는 것과 움직이는 것, page를 요청하는 대로 올리는 것을
// 본다.
void RunPolyteAssemblyCull(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                           render::ShaderSet& set, PolyteTestMesh& small) noexcept {
    constexpr uint32 Attachments = 24;
    PolyteTestShape base(allocator);
    PolyteTestShape sphere(allocator);
    PolyteTestShape leaves(allocator);
    PolyteTestMesh plain(allocator);
    PolyteTestMesh skinned(allocator);
    PolyteVoxelSettings voxels;
    voxels.enabled = true;
    voxels.level = 1;
    const PolyteTestShape* const parts[] = {&sphere, &leaves};
    PolyteTestAssembly assembly(allocator, base, parts);
    const bool built = base.MakeSphere(128, 256) && sphere.MakeSphere(48, 96) &&
                       leaves.MakeLeaves(1000, 12.0f) && assembly.Place(Attachments) &&
                       plain.BuildAssembly(assembly, false, PolyteVoxelSettings{}) &&
                       base.AddBones() && assembly.Place(Attachments) &&
                       skinned.BuildAssembly(assembly, false, voxels);
    if (!test.Check(built, "the assemblies are built")) {
        return;
    }

    for (const bool moving : {false, true}) {
        PolyteCullRun run(test, device, allocator, set);
        PolyteTestMesh& mesh = moving ? skinned : plain;
        if (run.Open(set, mesh, small, moving)) {
            RunPolyteCullCases(test, run, allocator);
            PolyteCullResult result(allocator);
            const bool drawn = run.Step(PolyteCullCase{}, result);
            const uint32 attached = drawn ? AttachedCount(result) : 0;
            (void)test.Check(attached != 0 &&
                                 attached < result.words.Size() / layout::PolyteItemWords,
                             "clusters of the parts and of the assembly itself are chosen");
        }

        run.Close();
    }

    PolyteCullRun run(test, device, allocator, set);
    if (run.Open(set, plain, small)) {
        RunPolyteRequestCases(test, run, plain.StreamedPageCount() + small.StreamedPageCount(),
                              allocator);
    }

    run.Close();
    (void)test.Check(plain.IsReleased() && skinned.IsReleased(),
                     "the renderer released the assemblies");
}

} // namespace

uint32 RunPolyteCullChecks(const char* name, graphics::Device& device,
                           Allocator& allocator) noexcept {
    PolyteTestLog test;
    test.backend = name;
    test.area = "Polyte culling";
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
        if (run.Open(*set, large, small)) {
            RunPolyteCullCases(test, run, allocator);
        }

        run.Close();
    }

    {
        PolyteCullRun run(test, device, allocator, *set);
        if (run.Open(*set, large, small)) {
            RunPolyteRequestCases(test, run, large.StreamedPageCount() + small.StreamedPageCount(),
                                  allocator);
        }

        run.Close();
    }

    // 본이 움직이는 잎 다발이다. 가까운 것도 voxel로 보게 거칠게 고른다.
    PolyteTestShape leaves(allocator);
    PolyteTestMesh bundle(allocator);
    PolyteVoxelSettings voxels;
    voxels.enabled = true;
    voxels.level = 1;
    if (test.Check(leaves.MakeLeaves(3000, 12.0f) && leaves.AddBones() &&
                       bundle.BuildVoxels(leaves, voxels),
                   "the skinned voxel mesh is built")) {
        PolyteCullRun run(test, device, allocator, *set);
        if (run.Open(*set, bundle, small, true)) {
            render::PolyteSettings settings;
            settings.maxPixelsPerEdge = 4.0f;
            settings.loadAllPages = true;
            run.Renderer().SetSettings(settings);
            RunPolyteCullCases(test, run, allocator);
            PolyteCullResult result(allocator);
            (void)test.Check(run.Step(PolyteCullCase{}, result) &&
                                 result.state[layout::PolyteStateVoxelClusters] != 0,
                             "the skinned bundles are chosen as voxels");
        }

        run.Close();
    }

    RunPolyteAssemblyCull(test, device, allocator, *set, small);
    (void)test.Check(large.IsReleased() && small.IsReleased() && bundle.IsReleased(),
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
