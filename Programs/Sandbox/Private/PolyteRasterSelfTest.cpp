#include "PolyteRasterSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestAssembly.h"
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestSkin.h"
#include "PolyteTestSpline.h"
#include "SandboxShaders.h"
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteRasterGpu.h>
#include <Renderer/PolyteRasterReference.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace layout = polyte_layout;
using render::PolyteRasterMode;
using shader::ShaderFloat4;

constexpr uint32 RasterListCapacity = 65536;
// 구멍을 찾을 때 줄여 보는 폭이다: LOD 오차가 화면에서 한 픽셀 남짓이고 면은 구보다 안쪽이다.
constexpr double RasterHolePixels = 3.0;
constexpr double RasterHoleRadius = 97.0;
// 셋째 것의 삼각형은 머티리얼 래스터가 그린다. 고정 기능 래스터는 건너뛴다. 잎 다발은 섹션이 둘이라
// 이어진 두 상태를 쓴다.
constexpr uint32 RasterSections[] = {layout::PolyteSectionHidden, layout::PolyteSectionTwoSided,
                                     layout::PolyteSectionMaterialRaster,
                                     layout::PolyteSectionHidden};
constexpr uint32 RasterSkippedStates =
    layout::PolyteSectionHidden | layout::PolyteSectionMaterialRaster;

struct RasterInstance {
    Mat4d linear;
    Vec3d position;
    uint32 mesh = 0;
    // 섹션 상태 표의 자리 + 1이다. 0이면 보이는 단면이다.
    uint32 section = 0;
    // 가까운 평면이 자른다. 소프트웨어만으로는 다 그릴 수 없다.
    bool cut = false;
    // 휘는가와, 거울상으로 시작하는 곡선인가다.
    bool bent = false;
    bool mirroredCurve = false;

    bool IsSkipped() const noexcept {
        return section != 0 && (RasterSections[section - 1] & RasterSkippedStates) != 0;
    }
};

struct RasterCase {
    const char* name = "";
    bool ortho = false;
    PolyteRasterMode mode = PolyteRasterMode::Auto;
    // 이전 HZB가 모두 가려 모두 Post가 그린다.
    bool hidden = false;
    // 구 대신 voxel로 줄인 잎 다발을 그린다(10.6.3절).
    bool voxels = false;
    // PolyteSettings::maxPixelsPerEdge다. 크면 가까운 다발도 voxel이고 voxel 하나가 여러 픽셀이다.
    float pixelsPerEdge = 1.0f;
    // 다발마다 본이 움직인다(10.4.4절). 두 메시가 모두 스킨 메시다.
    bool skinned = false;
    // 잎 다발이 구와 잎 다발을 붙인 조립 메시다(11장).
    bool assembly = false;
};

struct RasterImage {
    explicit RasterImage(Allocator& allocator) noexcept : visible(allocator), pixels(allocator) {
    }

    uint32 state[layout::PolyteStateWords] = {};
    // 보이는 목록 전체다.
    Array<uint32> visible;
    Array<uint64> pixels;
};

class PolyteRasterRun {
public:
    PolyteRasterRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                    render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders), culling_(allocator),
          raster_(allocator), scene_(allocator), custom_(allocator), skin_(allocator),
          candidates_(allocator), instances_(allocator), allocator_(allocator) {
    }

    bool Open(render::ShaderSet& shaders, PolyteTestMesh& large, PolyteTestMesh& small) noexcept;
    void Run(const RasterCase& drawn, RasterImage& out) noexcept;
    void Close() noexcept;

private:
    struct Exported {
        render::RenderHandle state;
        render::RenderHandle visible;
        render::RenderHandle words;
        uint32 capacity = 0;
    };

    bool AddScene(const RasterCase& drawn) noexcept;
    bool AddVoxelScene(const RasterCase& drawn) noexcept;
    bool AddInstances(const RasterCase& drawn, Span<const RasterInstance> all) noexcept;
    // 마지막 항목을 휜다.
    bool Bend(bool mirrored) noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame, const RasterCase& drawn,
                   Exported& out) noexcept;
    bool Read(const Exported& from, RasterImage& out) noexcept;
    // 보이는 voxel cluster와 brick의 카운터가 목록과 같은가다.
    void CompareVoxelCounters(const RasterImage& image) noexcept;
    // 조립 메시면 붙임의 삼각형과 voxel을 모두 그렸고, 아니면 붙임이 없는가다.
    void CheckAttachments(const RasterCase& drawn, const RasterImage& image) noexcept;
    void Compare(const RasterCase& drawn, const RasterImage& image) noexcept;
    uint32 CountHoles(const RasterCase& drawn, Span<const uint64> pixels) const noexcept;

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    render::PolyteCullGpu culling_;
    render::PolyteRasterGpu raster_;
    render::PolyteCullView view_;
    Array<ShaderFloat4> scene_;
    // 휘는 구들의 값이다.
    Array<ShaderFloat4> custom_;
    PolyteTestSkin skin_;
    Array<render::PolyteCullCandidate> candidates_;
    // 지금 장면에 있는 것이다. 차례가 행이다.
    Array<RasterInstance> instances_;
    Allocator& allocator_;
};

bool PolyteRasterRun::Open(render::ShaderSet& shaders, PolyteTestMesh& large,
                           PolyteTestMesh& small) noexcept {
    culling_.SetCapacity(render::PolyteCullCapacity{RasterListCapacity, RasterListCapacity,
                                                    RasterListCapacity, RasterListCapacity});
    return test_.Check(culling_.Open(shaders).IsOk() && raster_.Open(shaders).IsOk(),
                       "the culling and raster shaders open") &&
           renderer_.Track(0, large) && renderer_.Track(1, small) && renderer_.LoadEveryPage();
}

bool PolyteRasterRun::Bend(bool mirrored) noexcept {
    const render::RenderSplineMeshDesc spline = BendPolyteTestSphere(mirrored);
    return AppendPolyteSpline(scene_, custom_, spline, spline);
}

bool PolyteRasterRun::AddScene(const RasterCase& drawn) noexcept {
    if (drawn.voxels) {
        return AddVoxelScene(drawn);
    }

    const uint32 large = renderer_.MeshRow(0);
    const uint32 small = renderer_.MeshRow(1);
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Mat4d other = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1));
    const RasterInstance all[] = {
        {turn, PolytePlace(500.0, -120.0), large},
        {Mat4d::Scale(Vec3d(2.0, 0.5, 1.2)) * other, PolytePlace(1000.0, 300.0), large},
        // 거울로 뒤집었다.
        {Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) * turn, PolytePlace(900.0, -350.0), large},
        // 삼각형이 크다: 섞은 방식에서는 하드웨어가 그린다.
        {turn, PolytePlace(560.0, 170.0), small},
        {Mat4d::Scale(Vec3d(1.0, -1.0, 1.0)) * other, PolytePlace(600.0, -400.0), small, 2},
        // 앞을 가리지만 섹션이 숨었다.
        {turn, PolytePlace(400.0, 0.0), large, 1},
        {other, PolytePlace(420.0, 60.0), small, 3},
        // 화면 가장자리에 걸치고, 멀다.
        {other, PolytePlace(790.0, 790.0), large},
        {turn, PolytePlace(4000.0, 100.0), large},
        // 앞쪽이 가까운 평면에 잘려 양면의 안쪽이 보인다.
        {Mat4d::Scale(Vec3d(0.06, 0.06, 0.06)), PolytePlace(13.0, 10.0) - Vec3d(0.0, 0.0, 6.0),
         small, 2, true},
        // 곡선을 따라 휜다. 하나는 곡선이 거울상이고, 하나는 배율도 거울상이다.
        {turn, PolytePlace(620.0, 430.0), large, 0, false, true},
        {other, PolytePlace(700.0, -20.0), large, 0, false, true, true},
        {Mat4d::Scale(Vec3d(1.0, 1.0, -1.0)) * turn, PolytePlace(1500.0, 700.0), small, 0, false,
         true, true}};
    return AddInstances(drawn, Span<const RasterInstance>(all));
}

bool PolyteRasterRun::AddVoxelScene(const RasterCase& drawn) noexcept {
    const uint32 plain = renderer_.MeshRow(0);
    // 칸마다 가림이 있다.
    const uint32 covered = renderer_.MeshRow(1);
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Mat4d other = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1));
    const RasterInstance all[] = {
        {turn, PolytePlace(500.0, -120.0), plain},
        {Mat4d::Scale(Vec3d(2.0, 0.5, 1.2)) * other, PolytePlace(1000.0, 300.0), covered},
        {Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)) * turn, PolytePlace(900.0, -350.0), plain},
        // 축에 나란해 광선 방향의 한 성분이 0에 가깝다.
        {Mat4d::Identity(), PolytePlace(640.0, 0.0), plain},
        // 섹션 하나는 숨고 하나는 양면이다.
        {turn, PolytePlace(560.0, 170.0), covered, 1},
        // 머티리얼이 깊이를 정하는 섹션도 voxel은 고정 기능 래스터가 그린다(10.6.4절).
        {other, PolytePlace(700.0, -520.0), plain, 3},
        {other, PolytePlace(790.0, 790.0), plain},
        {turn, PolytePlace(4000.0, 100.0), plain},
        {other, PolytePlace(6000.0, 900.0), covered},
        {Mat4d::Scale(Vec3d(0.06, 0.06, 0.06)), PolytePlace(13.0, 10.0) - Vec3d(0.0, 0.0, 6.0),
         plain, 0, true},
        {turn, PolytePlace(620.0, 430.0), plain, 0, false, true},
        {other, PolytePlace(1500.0, 700.0), covered, 0, false, true, true}};
    return AddInstances(drawn, Span<const RasterInstance>(all));
}

bool PolyteRasterRun::AddInstances(const RasterCase& drawn,
                                   Span<const RasterInstance> all) noexcept {
    scene_.Clear();
    custom_.Clear();
    candidates_.Clear();
    instances_.Clear();
    if (drawn.skinned && !skin_.Fill()) {
        return false;
    }

    uint32 row = 0;
    for (const RasterInstance& instance : all) {
        if (instance.cut && drawn.mode == PolyteRasterMode::Software) {
            continue;
        }

        if (!AppendPolyteInstance(scene_, instance.linear, instance.position, instance.mesh) ||
            (instance.bent && !Bend(instance.mirroredCurve)) ||
            !candidates_.TryPushBack(render::PolyteCullCandidate{row, 0}) ||
            !instances_.TryPushBack(instance)) {
            return false;
        }

        const usize entry = usize{row} * render::GpuSceneInstanceFloat4Count;
        scene_[entry + render::GpuSceneWorldOffsetFloat4].w = static_cast<float>(instance.section);
        if (drawn.skinned && !instance.bent) {
            // 넷째마다 자세가 없다. 그래도 처음 모양으로 보여야 한다.
            PolyteTestSkin::Attach(scene_,
                                   row % 4 == 3 ? PolyteTestPose::None : PolyteTestPose::Moved);
        }

        ++row;
    }

    view_ = MakePolyteTestView(drawn.ortho);
    view_.raster = drawn.mode;
    view_.occlusion = drawn.hidden;
    renderer_.LinkAttachments(scene_);
    // 가림의 잡음이 프레임을 읽는지 0이 아닌 값으로 본다.
    view_.noiseFrame = drawn.voxels ? 5 : 0;
    return true;
}

bool PolyteRasterRun::AddPasses(const render::SceneGpuFrame& frame, const RasterCase& drawn,
                                Exported& out) noexcept {
    render::RenderGraph& graph = frame.graph;
    auto scene = render::UploadFloat4Buffer(graph, scene_.View(), "PolyteTestScene");
    auto groups = UploadNoInstanceValues(graph);
    auto custom = render::UploadFloat4Buffer(graph, custom_.View(), "PolyteTestCurves");
    auto sections =
        render::UploadUintBuffer(graph, Span<const uint32>(RasterSections), "PolyteTestSections");
    auto skin = drawn.skinned ? render::UploadFloat4Buffer(graph, skin_.Values(), "PolyteTestSkin")
                              : Result<render::GraphBufferView>::Success(render::GraphBufferView{});
    graphics::TextureDesc depthDesc;
    depthDesc.width = static_cast<uint32>(PolyteTestScreen.x);
    depthDesc.height = static_cast<uint32>(PolyteTestScreen.y);
    depthDesc.format = graphics::PixelFormat::D32Float;
    depthDesc.usage = graphics::TextureUsage::DepthStencil;
    auto depth = graph.CreateTexture(depthDesc, "PolyteTestDepth");
    auto target = raster_.CreateTarget(frame, PolyteTestScreen);
    auto closed = MakePolyteTestHzb(graph, view_.current, 1.0f);
    auto open = MakePolyteTestHzb(graph, view_.current, 0.0f);
    if (!test_.Check(scene && groups && custom && sections && skin && depth && target && closed &&
                         open,
                     "the test inputs are made")) {
        return false;
    }

    render::PolyteCullInputs inputs;
    inputs.scene = scene.Value();
    inputs.instanceGroups = groups.Value();
    inputs.instanceCustomData = custom.Value();
    inputs.skin = skin.Value();
    inputs.meshes = renderer_.Binding();
    inputs.candidates = candidates_.View();
    inputs.views = Span<const render::PolyteCullView>(&view_, 1);
    inputs.previousHzb = drawn.hidden ? closed.Value() : render::GraphTextureView{};
    render::PolyteSettings settings = renderer_.Polyte().Settings();
    settings.maxPixelsPerEdge = drawn.pixelsPerEdge;
    auto culled = culling_.AddMain(frame, settings, inputs);
    if (!test_.Check(culled.IsOk() && !culled.Value().IsEmpty(), "the culling is recorded")) {
        return false;
    }

    render::PolyteRasterInputs draw;
    draw.culled = &culled.Value();
    draw.meshes = renderer_.Binding();
    draw.sections = sections.Value();
    draw.depth = depth.Value();
    draw.depthFormat = depthDesc.format;
    draw.clearDepth = true;
    bool ok = raster_.AddRaster(frame, draw, target.Value()).IsOk();
    if (drawn.hidden) {
        draw.clearDepth = false;
        ok = ok && culling_.AddPost(frame, open.Value()).IsOk() &&
             raster_.AddRaster(frame, draw, target.Value()).IsOk();
    }

    ok = test_.Check(ok, "the raster passes are recorded") &&
         renderer_.AddVisibilityRead(graph, target.Value(), out.words);
    auto state = graph.ExportBuffer(culled.Value().state, graphics::ResourceAccess::CopySource);
    auto visible = graph.ExportBuffer(culled.Value().visible, graphics::ResourceAccess::CopySource);
    out.state = state ? state.Value() : render::RenderHandle{};
    out.visible = visible ? visible.Value() : render::RenderHandle{};
    out.capacity = culled.Value().capacity.visible;
    return ok && test_.Check(state && visible, "the lists are exported");
}

bool PolyteRasterRun::Read(const Exported& from, RasterImage& out) noexcept {
    const bool ok = renderer_.ReadWords(from.state, 0, Span<uint32>(out.state)) &&
                    out.visible.TryResize(usize{from.capacity} * layout::PolyteItemWords) &&
                    renderer_.ReadWords(from.visible, 0, out.visible.View()) &&
                    renderer_.ReadVisibility(from.words, PolyteTestScreen, out.pixels);
    return test_.Check(ok, "the image and the lists read back");
}

// 숨지도 잘리지도 않은 구의 실루엣 안에 있는 빈 픽셀 수다.
uint32 PolyteRasterRun::CountHoles(const RasterCase& drawn,
                                   Span<const uint64> pixels) const noexcept {
    const render::PolyteCullCamera& camera = view_.current;
    const Vec3d eye = PolytePlace(0.0, 0.0);
    const Vec3d forward = PolytePlace(1.0, 0.0) - eye;
    const Vec3d right = PolytePlace(0.0, 1.0) - eye;
    const Vec3d up(0.0, 0.0, 1.0);
    const double halfWidth = 1.0 / camera.viewToClip[0][0];
    const double halfHeight = 1.0 / camera.viewToClip[1][1];
    uint32 holes = 0;
    for (const RasterInstance& instance : instances_) {
        auto inverse = instance.linear.TryInverse();
        if (instance.cut || instance.bent || instance.IsSkipped() || !inverse) {
            continue;
        }

        const double distance = drawn.ortho ? 1.0 : Dot(instance.position - eye, forward);
        const double pixelSize = distance * halfWidth * 2.0 / PolyteTestScreen.x;
        // 눌린 축에서는 한 픽셀이 local에서 더 길다.
        double smallest = 1.0;
        for (const Vec3d& axis :
             {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)}) {
            smallest = math::Min(smallest, instance.linear.TransformVector(axis).Length());
        }

        const double radius = RasterHoleRadius - RasterHolePixels * pixelSize / smallest;
        for (int32 y = 0; y < PolyteTestScreen.y; ++y) {
            const double tall = (1.0 - (y + 0.5) * 2.0 / PolyteTestScreen.y) * halfHeight;
            for (int32 x = 0; x < PolyteTestScreen.x; ++x) {
                const double wide = ((x + 0.5) * 2.0 / PolyteTestScreen.x - 1.0) * halfWidth;
                const Vec3d offset = right * wide + up * tall;
                const Vec3d from = drawn.ortho ? eye + offset : eye;
                const Vec3d along = drawn.ortho ? forward : forward + offset;
                const Vec3d start = inverse.Value().TransformVector(from - instance.position);
                const Vec3d ray = inverse.Value().TransformVector(along);
                const double middle = Dot(start, ray);
                const double squared = Dot(ray, ray);
                const bool hit = Dot(start, start) - middle * middle / squared < radius * radius;
                const usize pixel = static_cast<usize>(y) * static_cast<usize>(PolyteTestScreen.x) +
                                    static_cast<usize>(x);
                holes += hit && pixels[pixel] == 0 ? 1u : 0u;
            }
        }
    }

    return holes;
}

void PolyteRasterRun::CompareVoxelCounters(const RasterImage& image) noexcept {
    const Span<const uint32> pages = renderer_.Pages();
    const uint32 front = image.state[layout::PolyteStateSoftware];
    const uint32 back = image.state[layout::PolyteStateHardware];
    const usize capacity = image.visible.Size() / layout::PolyteItemWords;
    uint32 clusters = 0;
    uint32 bricks = 0;
    for (uint32 index = 0; index < front + back; ++index) {
        const usize item = index < front ? usize{index} : capacity - 1 - (index - front);
        const uint32 place = image.visible[item * layout::PolyteItemWords + 1];
        const usize header =
            usize{place >> layout::PolytePlaceUnitShift} * layout::PolyteRootPageWords +
            layout::PolytePageHeaderWords +
            usize{place & layout::PolytePlaceClusterBits} * layout::PolyteClusterWords;
        if ((pages[header + layout::PolyteClusterVertexWord] & layout::PolyteVoxels) != 0) {
            ++clusters;
            bricks += (pages[header + layout::PolyteClusterTriangleWord] >>
                           layout::PolyteTriangleCountShift &
                       layout::PolyteTriangleCountMask) +
                      1;
        }
    }

    (void)test_.Check(image.state[layout::PolyteStateVoxelClusters] == clusters &&
                          image.state[layout::PolyteStateBricks] == bricks,
                      "the voxel counters match the visible clusters");
}

void PolyteRasterRun::CheckAttachments(const RasterCase& drawn, const RasterImage& image) noexcept {
    const Span<const uint32> pages = renderer_.Pages();
    uint32 triangles = 0;
    uint32 voxels = 0;
    for (const uint64 pixel : image.pixels) {
        const uint32 number = static_cast<uint32>(pixel) >> layout::PolyteVisibilityTriangleBits;
        if (number == 0) {
            continue;
        }

        const uint32* const item = &image.visible[usize{number - 1} * layout::PolyteItemWords];
        // 맨 위 bit는 하드웨어가 그렸다는 표시라 붙임 번호가 아니다.
        if ((item[2] >> layout::PolyteItemAttachmentShift & layout::PolyteItemAttachmentMask) ==
            0) {
            continue;
        }

        const usize header =
            usize{item[1] >> layout::PolytePlaceUnitShift} * layout::PolyteRootPageWords +
            layout::PolytePageHeaderWords +
            usize{item[1] & layout::PolytePlaceClusterBits} * layout::PolyteClusterWords;
        const bool brick =
            (pages[header + layout::PolyteClusterVertexWord] & layout::PolyteVoxels) != 0;
        ++(brick ? voxels : triangles);
    }

    if (drawn.assembly) {
        printf("    %s Polyte raster %s: %u triangle and %u voxel pixels of attached parts\n",
               test_.backend, drawn.name, triangles, voxels);
    }

    (void)test_.Check(drawn.assembly == (triangles > 0) && drawn.assembly == (voxels > 0),
                      "only an assembly draws attached parts, as triangles and as voxels");
}

void PolyteRasterRun::Compare(const RasterCase& drawn, const RasterImage& image) noexcept {
    const uint32 software = image.state[layout::PolyteStateSoftware];
    const uint32 hardware = image.state[layout::PolyteStateHardware];
    (void)test_.Check(drawn.mode == PolyteRasterMode::Hardware ? software == 0 : software > 0,
                      "the software rasterizer draws what the mode allows");
    (void)test_.Check(drawn.mode == PolyteRasterMode::Software ? hardware == 0 : hardware > 0,
                      "the hardware rasterizer draws what the mode allows");
    render::PolyteRasterReferenceInputs inputs;
    inputs.pages = renderer_.Pages();
    inputs.sectionCount = drawn.voxels ? PolyteTestShape::SectionCount : 1;
    inputs.boneCount = drawn.skinned ? PolyteTestShape::BoneCount : 0u;
    inputs.scene = scene_.View();
    inputs.skin = drawn.skinned ? skin_.Values() : Span<const ShaderFloat4>();
    inputs.instanceCustomData = custom_.View();
    inputs.assembly = drawn.assembly;
    inputs.attachments = renderer_.Polyte().Streaming().Attachments();
    inputs.sections = Span<const uint32>(RasterSections);
    inputs.view = &view_;
    inputs.visible = image.visible.View();
    inputs.softwareClusters = software;
    inputs.hardwareClusters = hardware;
    auto compared = render::ComparePolyteRaster(inputs, allocator_, image.pixels.View());
    if (!test_.Check(compared.IsOk(), "the CPU reference reads the lists")) {
        return;
    }

    CompareVoxelCounters(image);
    CheckAttachments(drawn, image);
    const render::PolyteRasterMismatch& mismatch = compared.Value();
    if (drawn.voxels) {
        const uint32 hardwareVoxels = image.state[layout::PolyteStateHardwareVoxels];
        printf("    %s Polyte raster %s: %u software and %u hardware clusters (%u of voxels), %u "
               "pixels (%u voxels), wrong surface %u, wrong depth %u, missing %u\n",
               test_.backend, drawn.name, software, hardware, hardwareVoxels, mismatch.covered,
               mismatch.voxels, mismatch.wrongSurface, mismatch.wrongDepth, mismatch.missing);
        (void)test_.Check(mismatch.IsMatch(), "every pixel matches the CPU reference");
        (void)test_.Check(mismatch.voxels > 0, "voxels are drawn");
        (void)test_.Check(drawn.mode == PolyteRasterMode::Hardware ? hardwareVoxels > 0
                                                                   : hardwareVoxels <= hardware,
                          "the voxel list holds the hardware voxels");
        return;
    }

    const uint32 holes = CountHoles(drawn, image.pixels.View());
    printf(
        "    %s Polyte raster %s: %u software and %u hardware clusters, %u pixels, wrong surface "
        "%u, wrong depth %u, missing %u, holes %u\n",
        test_.backend, drawn.name, software, hardware, mismatch.covered, mismatch.wrongSurface,
        mismatch.wrongDepth, mismatch.missing, holes);
    (void)test_.Check(mismatch.IsMatch(), "every pixel matches the CPU reference");
    (void)test_.Check(holes == 0, "the spheres have no holes");
}

void PolyteRasterRun::Run(const RasterCase& drawn, RasterImage& out) noexcept {
    if (!test_.Check(AddScene(drawn), "the instances are written")) {
        return;
    }

    Exported exported;
    bool ok = renderer_.RunFrame([&](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame, drawn, exported);
    });
    ok = ok && Read(exported, out);
    renderer_.Retire(exported.state);
    renderer_.Retire(exported.visible);
    renderer_.Retire(exported.words);
    if (renderer_.EndFrame() && ok) {
        Compare(drawn, out);
    }
}

void PolyteRasterRun::Close() noexcept {
    culling_.Release(renderer_.Device(), renderer_.Retired());
    renderer_.Close();
}

void RunPolyteVoxelRaster(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                          render::ShaderSet& set, bool skinned) noexcept {
    PolyteTestShape leaves(allocator);
    PolyteTestMesh plain(allocator);
    PolyteTestMesh covered(allocator);
    PolyteVoxelSettings voxels;
    voxels.enabled = true;
    voxels.level = 1;
    PolyteVoxelSettings opacity = voxels;
    opacity.opacity = true;
    if (!test.Check(leaves.MakeLeaves(3000, 12.0f) && (!skinned || leaves.AddBones()) &&
                        plain.BuildVoxels(leaves, voxels) && covered.BuildVoxels(leaves, opacity),
                    "the voxel meshes are built")) {
        return;
    }

    PolyteRasterRun run(test, device, allocator, set);
    if (run.Open(set, plain, covered)) {
        const RasterCase cases[] = {
            {"voxels mixed", false, PolyteRasterMode::Auto, false, true, 4.0f},
            {"voxels software", false, PolyteRasterMode::Software, false, true, 2.0f},
            {"voxels hardware", false, PolyteRasterMode::Hardware, false, true, 4.0f},
            // voxel이 커서 많은 다발이 하드웨어로 가고, 하나는 가까운 평면에 걸친다.
            {"coarse voxels", false, PolyteRasterMode::Auto, false, true, 32.0f},
            {"voxels in the second pass", false, PolyteRasterMode::Auto, true, true, 4.0f},
            {"orthographic voxels hardware", true, PolyteRasterMode::Hardware, false, true, 8.0f},
            {"orthographic voxels software", true, PolyteRasterMode::Software, false, true, 4.0f}};
        const RasterCase skinnedCases[] = {
            {"skinned voxels mixed", false, PolyteRasterMode::Auto, false, true, 4.0f, true},
            {"skinned voxels hardware", false, PolyteRasterMode::Hardware, false, true, 4.0f, true},
            {"skinned voxels in the second pass", false, PolyteRasterMode::Auto, true, true, 4.0f,
             true},
            {"orthographic skinned voxels", true, PolyteRasterMode::Auto, false, true, 8.0f, true},
            {"orthographic skinned voxels software", true, PolyteRasterMode::Software, false, true,
             4.0f, true}};
        RasterImage image(allocator);
        for (const RasterCase& drawn :
             skinned ? Span<const RasterCase>(skinnedCases) : Span<const RasterCase>(cases)) {
            run.Run(drawn, image);
        }
    }

    run.Close();
    (void)test.Check(plain.IsReleased() && covered.IsReleased(),
                     "the renderer released every voxel source");
}

// 구와 잎 다발을 붙인 조립 메시다. 붙임에는 거울상과 기울인 것이 있다.
void RunPolyteAssemblyRaster(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                             render::ShaderSet& set, bool skinned) noexcept {
    constexpr uint32 Attachments = 24;
    PolyteTestShape base(allocator);
    PolyteTestShape sphere(allocator);
    PolyteTestShape leaves(allocator);
    PolyteTestMesh plain(allocator);
    PolyteTestMesh covered(allocator);
    PolyteVoxelSettings voxels;
    voxels.enabled = true;
    voxels.level = 1;
    PolyteVoxelSettings opacity = voxels;
    opacity.opacity = true;
    const PolyteTestShape* const parts[] = {&sphere, &leaves};
    PolyteTestAssembly assembly(allocator, base, parts);
    // 바탕이 성겨 안쪽의 부품이 보인다.
    if (!test.Check(base.MakeLeaves(400, 12.0f) && (!skinned || base.AddBones()) &&
                        sphere.MakeSphere(48, 96) && leaves.MakeLeaves(1000, 12.0f) &&
                        assembly.Place(Attachments) &&
                        plain.BuildAssembly(assembly, false, voxels) &&
                        covered.BuildAssembly(assembly, false, opacity),
                    "the assemblies are built")) {
        return;
    }

    PolyteRasterRun run(test, device, allocator, set);
    if (run.Open(set, plain, covered)) {
        const RasterCase cases[] = {
            {"assembly mixed", false, PolyteRasterMode::Auto, false, true, 1.0f, false, true},
            {"assembly software", false, PolyteRasterMode::Software, false, true, 1.0f, false,
             true},
            {"assembly hardware", false, PolyteRasterMode::Hardware, false, true, 1.0f, false,
             true},
            {"assembly in the second pass", false, PolyteRasterMode::Auto, true, true, 1.0f, false,
             true},
            {"orthographic assembly", true, PolyteRasterMode::Auto, false, true, 1.0f, false,
             true}};
        const RasterCase skinnedCases[] = {
            {"skinned assembly mixed", false, PolyteRasterMode::Auto, false, true, 1.0f, true,
             true},
            {"skinned assembly software", false, PolyteRasterMode::Software, false, true, 1.0f,
             true, true},
            {"skinned assembly hardware", false, PolyteRasterMode::Hardware, false, true, 1.0f,
             true, true},
            {"skinned assembly in the second pass", false, PolyteRasterMode::Auto, true, true, 1.0f,
             true, true}};
        RasterImage image(allocator);
        for (const RasterCase& drawn :
             skinned ? Span<const RasterCase>(skinnedCases) : Span<const RasterCase>(cases)) {
            run.Run(drawn, image);
        }
    }

    run.Close();
    (void)test.Check(plain.IsReleased() && covered.IsReleased(),
                     "the renderer released every assembly");
}

} // namespace

uint32 RunPolyteRasterChecks(const char* name, graphics::Device& device,
                             Allocator& allocator) noexcept {
    PolyteTestLog test;
    test.backend = name;
    test.area = "Polyte raster";
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s Polyte raster: the device has no 64 bit image atomics for Polyte\n",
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
        PolyteRasterRun run(test, device, allocator, *set);
        if (run.Open(*set, large, small)) {
            const RasterCase cases[] = {
                {"mixed", false, PolyteRasterMode::Auto, false},
                {"software", false, PolyteRasterMode::Software, false},
                {"hardware", false, PolyteRasterMode::Hardware, false},
                {"second pass", false, PolyteRasterMode::Auto, true},
                {"orthographic hardware", true, PolyteRasterMode::Hardware, false},
                {"orthographic software", true, PolyteRasterMode::Software, false}};
            RasterImage image(allocator);
            for (const RasterCase& drawn : cases) {
                run.Run(drawn, image);
            }
        }

        run.Close();
    }

    RunPolyteVoxelRaster(test, device, allocator, *set, false);
    RunPolyteVoxelRaster(test, device, allocator, *set, true);
    RunPolyteAssemblyRaster(test, device, allocator, *set, false);
    RunPolyteAssemblyRaster(test, device, allocator, *set, true);
    (void)test.Check(large.IsReleased() && small.IsReleased(),
                     "the renderer released every source");
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunPolyteRasterChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s Polyte raster: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
