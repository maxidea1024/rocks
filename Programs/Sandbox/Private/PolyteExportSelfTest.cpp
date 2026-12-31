#include "PolyteExportSelfTest.h"

#include <stdio.h>

#if SANDBOX_POLYTE_BUILD
#include "PolyteTestAssembly.h"
#include "PolyteTestMesh.h"
#include "PolyteTestRenderer.h"
#include "PolyteTestSkin.h"
#include "PolyteTestSpline.h"
#include "PolyteVisualizeCompare.h"
#include "SandboxShaders.h"
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SplineMeshReference.h>
#include <Renderer/SplineMeshValues.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <Shared/SplineMeshLayout.h>
#include <Shared/VelocityLayout.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace layout = polyte_layout;
using shader::ShaderFloat4;

// 장면 깊이와 그 안의 view 사각형이다.
constexpr IntVec2 ExportBufferSize{1400, 800};
constexpr IntVec2 ExportOrigin{72, 40};
// 두 번째 경우에 먼저 있던 깊이의 거리(cm)다.
constexpr double ExportWallDistance = 700.0;
// 현재 프레임의 jitter(clip 공간)다.
constexpr Vec2 ExportJitter{0.0006f, -0.0009f};
// 섹션 상태 표에서 화소 애니메이션이 있는 줄의 자리 + 1이다.
constexpr uint32 ExportAnimatedSection = 1;
// half로 적은 값의 상대 오차에, 깊이에서 되살린 자리의 오차를 더한 것이다.
constexpr double ExportRelativeTolerance = 2.0e-3;
constexpr double ExportVelocityTolerance = 1.0e-4;
constexpr double ExportRatioTolerance = 1.0e-3;
// 기준을 구하지 못한 픽셀의 velocity다. 그린 어떤 값과도 다르다.
constexpr double ExportUnknownVelocity = 1.0e6;
// None 뒤의 모든 종류를 칠한다. 차례가 종류 − 1이다.
constexpr usize ExportVisualizationCount = render::LastPolyteVisualization;
// 화소 애니메이션 섹션의 셰이딩 bin이다.
constexpr uint32 ExportAnimatedBin = 3;
// 보통 메시로 그린 인스턴스의 색과, 상자의 크기(PolyteFallback.rsf의 식)다. 벽이 그 안을 지난다.
constexpr Color ExportFallbackColor{250, 40, 130};
constexpr double ExportFallbackExtent = 100.5 * 1.01;
constexpr double ExportFallbackPad = 1.0;
// 상자의 면에 이 비율보다 가까운 픽셀은 안팎을 가리지 않는다.
constexpr double ExportFallbackMargin = 0.01;

constexpr render::PolyteVisualization ExportVisualizationAt(usize index) noexcept {
    return static_cast<render::PolyteVisualization>(index + 1);
}

struct ExportInstance {
    Mat4d linear;
    Vec3d position;
    Mat4d previousLinear;
    Vec3d previousPosition;
    uint32 mesh = 0;
    uint32 section = 0;
    bool writesVelocity = true;
    // 곡선을 따라 놓는다: 지금은 구 그대로이고 이전 프레임은 PreviousExportSpline이다.
    bool bent = false;
    // 스킨 다발에서 본이 움직인다.
    bool posed = false;
};

// 구를 줄이고 기울인 채 옮긴 곡선이다. 접선이 두 끝을 이은 벡터라 점마다의 변환이 1차식이고,
// 삼각형 안에서 보간한 자리와 정확히 같다.
render::RenderSplineMeshDesc PreviousExportSpline() noexcept {
    render::RenderSplineMeshDesc spline = StraightPolyteTestSphere();
    spline.startPosition = Vec3(-85.0f, -15.0f, 5.0f);
    spline.endPosition = Vec3(105.0f, 20.0f, -10.0f);
    spline.startTangent = spline.endTangent = spline.endPosition - spline.startPosition;
    spline.startScale = spline.endScale = Vec2(0.9f, 1.05f);
    return spline;
}

struct ExportCase {
    const char* name = "";
    // 이전 HZB가 모두 가리고, Post 앞에 더 가까운 깊이가 들어온다.
    bool second = false;
    // 큰 구 대신 voxel로 줄인 잎 다발을 그린다(10.7절).
    bool voxels = false;
    // 그 다발이 스킨 메시이고 본이 이전 프레임과 다르다.
    bool skinned = false;
    // 그 다발이 구와 잎 다발을 붙인 조립 메시다(11장).
    bool assembly = false;
};

struct ExportImage {
    explicit ExportImage(Allocator& allocator) noexcept
        : visible(allocator), pixels(allocator), depth(allocator), velocity(allocator),
          painted(allocator), fallback(allocator) {
    }

    Array<uint32> visible;
    Array<uint64> pixels;
    // 장면 버퍼 전체다.
    Array<float> depth;
    Array<Float16> velocity;
    // 시각화를 차례로 이은 것이다.
    Array<uint8> painted;
    // view의 픽셀마다 PolyteVisualizeImage::fallback이다.
    Array<uint8> fallback;
};

class PolyteExportRun {
public:
    PolyteExportRun(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
                    render::ShaderSet& shaders) noexcept
        : test_(test), renderer_(test, device, allocator, shaders), views_(allocator),
          scene_(allocator), custom_(allocator), skin_(allocator), candidates_(allocator),
          instances_(allocator), fallbacks_(allocator), allocator_(allocator) {
    }

    bool Open(render::ShaderSet& shaders, PolyteTestMesh& large, PolyteTestMesh& small) noexcept;
    void Run(const ExportCase& drawn) noexcept;
    void Close() noexcept;

private:
    struct Exported {
        render::RenderHandle visible;
        render::RenderHandle words;
        render::RenderHandle depth;
        render::RenderHandle velocity;
        render::RenderHandle painted[ExportVisualizationCount];
        uint32 capacity = 0;
    };

    bool AddScene(const ExportCase& drawn) noexcept;
    void MakeView() noexcept;
    bool AddColorClear(render::RenderGraph& graph, render::GraphTexture texture,
                       const graphics::ClearColor& clear) noexcept;
    bool AddWall(render::RenderGraph& graph, render::GraphTexture depth) noexcept;
    // code가 그린 것이 voxel의 brick인가다.
    bool IsVoxel(const ExportImage& image, uint32 code) const noexcept;
    // 큰 메시의 붙임 표다. 조립 메시가 아니면 비어 있다.
    Span<const uint32> AttachmentTable() const noexcept;
    bool AddVisualizations(const render::SceneGpuFrame& frame, const render::PolyteViewInputs& view,
                           const render::PolyteViewOutput& drawn, render::GraphTexture depth,
                           Exported& out) noexcept;
    bool AddPasses(const render::SceneGpuFrame& frame, const ExportCase& drawn,
                   Exported& out) noexcept;
    bool Read(const Exported& from, ExportImage& out) noexcept;
    // code가 그린 것이 자세로 움직인 표면이면 local(인스턴스 안의 자리)을 이전 자세로 옮긴다.
    bool Repose(const ExportImage& image, uint32 code, Vec3d& local) noexcept;
    void Compare(const ExportCase& drawn, const ExportImage& image) noexcept;
    void CompareVisualizations(const ExportCase& drawn, const Exported& from,
                               ExportImage& image) noexcept;
    // 벽의 픽셀마다 보통 메시의 상자 안인지 적는다.
    bool FillFallback(bool wall, Array<uint8>& out) const noexcept;
    // 픽셀의 깊이에서 되살린 world 자리다.
    Vec3d WorldAt(int32 x, int32 y, double depth) const noexcept;
    // 픽셀의 깊이에서 되살린 자리의 velocity(xy)와 깊이 비(z)다. code는 그 픽셀이 가리키는
    // 표면이다.
    Vec3d VelocityAt(const ExportInstance& instance, const ExportImage& image, uint32 code, int32 x,
                     int32 y, double depth) noexcept;

    PolyteTestLog& test_;
    PolyteTestRenderer renderer_;
    render::PolyteViewGpu views_;
    render::ViewConstants constants_{};
    render::PolyteCullCamera hzbCamera_;
    Vec3d previousCamera_;
    Array<ShaderFloat4> scene_;
    // 휘는 구의 값이다.
    Array<ShaderFloat4> custom_;
    PolyteTestSkin skin_;
    Array<render::PolyteCullCandidate> candidates_;
    // 차례가 행이다.
    Array<ExportInstance> instances_;
    // Polyte로 그리지 않은 인스턴스다. 행이 instances_ 뒤다.
    render::PolyteFallbackRows fallbacks_;
    Mat4d fallbackLinear_ = Mat4d::Identity();
    Vec3d fallbackPosition_;
    Allocator& allocator_;
};

bool PolyteExportRun::Open(render::ShaderSet& shaders, PolyteTestMesh& large,
                           PolyteTestMesh& small) noexcept {
    return test_.Check(views_.Open(shaders).IsOk(), "the Polyte shaders open") &&
           renderer_.Track(0, large) && renderer_.Track(1, small) && renderer_.LoadEveryPage();
}

bool PolyteExportRun::AddScene(const ExportCase& drawn) noexcept {
    const uint32 large = renderer_.MeshRow(0);
    const uint32 small = renderer_.MeshRow(1);
    const Mat4d turn = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7));
    const Mat4d turned = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.6));
    const Mat4d mirror = Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0));
    const ExportInstance all[] = {
        // 옆으로 가며 돌고, 다가온다.
        {turn, PolytePlace(500.0, -120.0), turned, PolytePlace(515.0, -140.0), large},
        // 멈춰 있고 velocity를 쓰지 않는다.
        {turn, PolytePlace(560.0, 170.0), turn, PolytePlace(560.0, 170.0), small, 0, false},
        // 뒤집었고 크기도 바뀐다. 두 번째 경우에는 먼저 있던 깊이 뒤다.
        {mirror * turn, PolytePlace(900.0, -350.0), Mat4d::Scale(Vec3d(0.9, 1.1, 1.0)) * turn,
         PolytePlace(900.0, -330.0), large, ExportAnimatedSection},
        // 카메라만 움직인다. 두 번째 경우에는 앞쪽 일부만 보인다.
        {turn, PolytePlace(720.0, 330.0), turn, PolytePlace(720.0, 330.0), large},
        // 곡선만 바뀐다. 이전 위치는 이전 곡선으로 휜 자리다.
        {turn, PolytePlace(640.0, -460.0), turn, PolytePlace(640.0, -460.0), large, 0, true, true}};
    scene_.Clear();
    custom_.Clear();
    candidates_.Clear();
    instances_.Clear();
    if (drawn.skinned && !skin_.Fill()) {
        return false;
    }

    Array<ShaderFloat4> previous(allocator_);
    for (ExportInstance instance : all) {
        // 휘는 다발에는 이번 프레임의 자세가 없다. 처음 모양으로 휘어야 한다.
        instance.posed = drawn.skinned && instance.mesh == large && !instance.bent;
        const uint32 row = static_cast<uint32>(instances_.Size());
        const uint32 flags = instance.writesVelocity ? layout::PolyteWritesVelocity : 0u;
        previous.Clear();
        if (!AppendPolyteInstance(scene_, instance.linear, instance.position, instance.mesh) ||
            !AppendPolyteInstance(previous, instance.previousLinear, instance.previousPosition,
                                  instance.mesh) ||
            (instance.bent && !AppendPolyteSpline(scene_, custom_, StraightPolyteTestSphere(),
                                                  PreviousExportSpline())) ||
            !candidates_.TryPushBack(render::PolyteCullCandidate{row | flags, 0}) ||
            !instances_.TryPushBack(instance)) {
            return false;
        }

        if (instance.posed) {
            PolyteTestSkin::Attach(scene_, PolyteTestPose::Moved);
        }

        ShaderFloat4* const entry = &scene_[usize{row} * render::GpuSceneInstanceFloat4Count];
        entry[render::GpuSceneWorldOffsetFloat4].w = static_cast<float>(instance.section);
        for (uint32 part = 0; part < 4; ++part) {
            entry[render::GpuScenePreviousPositionFloat4 + part] =
                previous[render::GpuSceneCurrentPositionFloat4 + part];
        }
    }

    renderer_.LinkAttachments(scene_);
    fallbackLinear_ = Mat4d::Scale(Vec3d(-1.5, 0.8, 1.1)) * turn;
    fallbackPosition_ = PolytePlace(ExportWallDistance, 20.0);
    fallbacks_.boxes.Clear();
    return AppendPolyteInstance(scene_, fallbackLinear_, fallbackPosition_, 0) &&
           fallbacks_.boxes.TryPushBack(render::PolyteFallbackBox{
               static_cast<uint32>(instances_.Size()), ExportFallbackColor.ToPackedABGR()});
}

void PolyteExportRun::MakeView() noexcept {
    const render::PolyteCullCamera camera = MakePolyteTestView(false).current;
    previousCamera_ = PolytePlace(-6.0, 4.0) + Vec3d(0.0, 0.0, 2.0);
    constants_.translatedWorldToClip = camera.translatedToClip;
    constants_.translatedWorldToClipNoJitter = camera.translatedToClip;
    constants_.prevTranslatedWorldToClip = camera.translatedToClip;
    constants_.prevTranslatedWorldToClipNoJitter = camera.translatedToClip;
    constants_.viewToClip = camera.viewToClip;
    constants_.prevViewToClip = camera.viewToClip;
    for (uint32 row = 0; row < 4; ++row) {
        const float w = camera.translatedToClip[row][3];
        constants_.translatedWorldToClip[row][0] += ExportJitter.x * w;
        constants_.translatedWorldToClip[row][1] += ExportJitter.y * w;
    }

    Mat4d clip;
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            clip.m[row * 4 + column] = constants_.translatedWorldToClip[row][column];
        }
    }

    auto inverse = clip.TryInverse();
    (void)test_.Check(inverse.IsOk(), "the view has an inverse");
    constants_.clipToTranslatedWorld =
        render::ToShaderMatrix(inverse ? inverse.Value() : Mat4d::Identity());
    constants_.cameraPositionHigh = camera.positionHigh;
    constants_.cameraPositionLow = camera.positionLow;
    render::SplitDoubleFloat(previousCamera_, constants_.prevCameraPositionHigh,
                             constants_.prevCameraPositionLow);
    constants_.nearPlane = PolyteTestNear;
    hzbCamera_ = camera;
    hzbCamera_.hzbSize = render::HzbSizeFor(PolyteTestScreen);
    hzbCamera_.hzbMips = render::HzbMipCountFor(hzbCamera_.hzbSize);
}

bool PolyteExportRun::AddColorClear(render::RenderGraph& graph, render::GraphTexture texture,
                                    const graphics::ClearColor& clear) noexcept {
    static TraceScopeName passName("Sandbox.PolyteExportClear");
    render::GraphPassAccesses accesses(graph);
    render::GraphColorTarget target;
    target.texture = texture;
    target.clear = clear;
    accesses.ColorTarget(target);
    return graph
        .AddPass(passName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
                 [](render::GraphPassContext&) noexcept {})
        .IsOk();
}

// 장면 깊이를 벽의 깊이로 지운다.
bool PolyteExportRun::AddWall(render::RenderGraph& graph, render::GraphTexture depth) noexcept {
    static TraceScopeName passName("Sandbox.PolyteExportWall");
    render::GraphPassAccesses accesses(graph);
    render::GraphDepthTarget target;
    target.texture = depth;
    target.clearDepth = static_cast<float>(PolyteTestNear / ExportWallDistance);
    accesses.DepthTarget(target);
    return graph
        .AddPass(passName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
                 [](render::GraphPassContext&) noexcept {})
        .IsOk();
}

// 한 가지 색인 화면에 모든 종류를 칠한다.
bool PolyteExportRun::AddVisualizations(const render::SceneGpuFrame& frame,
                                        const render::PolyteViewInputs& view,
                                        const render::PolyteViewOutput& drawn,
                                        render::GraphTexture depth, Exported& out) noexcept {
    render::RenderGraph& graph = frame.graph;
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(PolyteTestScreen.x * PolyteVisualizeScale);
    desc.height = static_cast<uint32>(PolyteTestScreen.y * PolyteVisualizeScale);
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto source = graph.CreateTexture(desc, "PolyteTestScreenColor");
    const LinearColor& color = PolyteVisualizeSource;
    if (!test_.Check(source.IsOk() &&
                         AddColorClear(graph, source.Value(),
                                       graphics::ClearColor{color.r, color.g, color.b, color.a}),
                     "the screen to paint is made")) {
        return false;
    }

    render::PolyteVisualizeInputs inputs;
    inputs.drawn = &drawn;
    inputs.view = &constants_;
    inputs.pages = view.meshes->pages;
    inputs.sections = view.sections;
    inputs.scene = view.scene;
    inputs.fallbacks = &fallbacks_;
    inputs.sceneDepth = depth;
    inputs.depthOrigin = ExportOrigin;
    inputs.renderSize = PolyteTestScreen;
    inputs.color = source.Value();
    inputs.targetSize = IntVec2(PolyteTestScreen.x * PolyteVisualizeScale,
                                PolyteTestScreen.y * PolyteVisualizeScale);
    inputs.targetFormat = desc.format;
    for (usize index = 0; index < ExportVisualizationCount; ++index) {
        auto target = graph.CreateTexture(desc, "PolyteTestPainted");
        if (!test_.Check(target.IsOk(), "the painted screen is made")) {
            return false;
        }

        inputs.mode = ExportVisualizationAt(index);
        inputs.target = target.Value();
        const bool added = views_.Visualizer().AddPass(frame, inputs).IsOk();
        auto exported = graph.ExportTexture(target.Value(), graphics::ResourceAccess::CopySource);
        if (!test_.Check(added && exported, "the visualization is recorded")) {
            return false;
        }

        out.painted[index] = exported.Value();
    }

    return true;
}

bool PolyteExportRun::AddPasses(const render::SceneGpuFrame& frame, const ExportCase& drawn,
                                Exported& out) noexcept {
    render::RenderGraph& graph = frame.graph;
    // 잎 다발은 섹션이 둘이라 같은 상태를 이어 둔다.
    constexpr uint32 AnimatedState =
        layout::PolyteSectionPixelAnimation | ExportAnimatedBin << layout::PolyteSectionBinShift;
    constexpr uint32 Sections[] = {AnimatedState, AnimatedState};
    render::PolyteSettings settings = renderer_.Polyte().Settings();
    if (drawn.assembly) {
        // 붙임의 삼각형과 voxel이 함께 나온다. 더 크면 붙임이 하나로 합쳐진 cluster만 남는다.
        settings.maxPixelsPerEdge = 2.0f;
    } else if (drawn.voxels) {
        // 가까운 다발도 voxel이 되게 한다.
        settings.maxPixelsPerEdge = 16.0f;
    }

    auto scene = render::UploadFloat4Buffer(graph, scene_.View(), "PolyteTestScene");
    auto groups = UploadNoInstanceValues(graph);
    auto custom = render::UploadFloat4Buffer(graph, custom_.View(), "PolyteTestCurves");
    auto sections =
        render::UploadUintBuffer(graph, Span<const uint32>(Sections), "PolyteTestSections");
    auto skin = drawn.skinned ? render::UploadFloat4Buffer(graph, skin_.Values(), "PolyteTestSkin")
                              : Result<render::GraphBufferView>::Success(render::GraphBufferView{});
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(ExportBufferSize.x);
    desc.height = static_cast<uint32>(ExportBufferSize.y);
    desc.format = graphics::PixelFormat::D32Float;
    desc.usage = graphics::TextureUsage::DepthStencil;
    auto depth = graph.CreateTexture(desc, "PolyteTestDepth");
    const graphics::PixelFormat depthFormat = desc.format;
    desc.format = render::RendererSceneVelocityFormatOf(frame.device.Info().backend);
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto velocity = graph.CreateTexture(desc, "PolyteTestVelocity");
    auto closed = MakePolyteTestHzb(graph, hzbCamera_, 1.0f);
    auto open = MakePolyteTestHzb(graph, hzbCamera_, 0.0f);
    if (!test_.Check(scene && groups && custom && sections && skin && depth && velocity && closed &&
                         open,
                     "the test inputs are made")) {
        return false;
    }

    const Vec3 forward(PolyteTestForward);
    render::PolyteViewInputs inputs;
    inputs.meshes = renderer_.Binding();
    inputs.view = &constants_;
    inputs.forward = shader::ShaderFloat3{forward.x, forward.y, forward.z};
    inputs.renderSize = PolyteTestScreen;
    inputs.candidates = candidates_.View();
    inputs.scene = scene.Value();
    inputs.skin = skin.Value();
    inputs.instanceGroups = groups.Value();
    inputs.instanceCustomData = custom.Value();
    inputs.sections = sections.Value();
    inputs.depth = render::PolyteExportDepth{depth.Value(), depthFormat, ExportOrigin};
    inputs.previousHzb = drawn.second ? closed.Value() : render::GraphTextureView{};
    views_.BeginFrame(frame, settings);
    auto main = views_.AddMain(frame, settings, inputs);
    if (!test_.Check(main.IsOk() && !main.Value().IsEmpty(), "the main pass is recorded")) {
        return false;
    }

    if (drawn.second &&
        !test_.Check(AddWall(graph, depth.Value()) &&
                         views_.AddPost(frame, settings, inputs, main.Value(), open.Value()).IsOk(),
                     "the second pass is recorded")) {
        return false;
    }

    const bool ok =
        test_.Check(
            AddColorClear(
                graph, velocity.Value(),
                graphics::ClearColor{render::VelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f}) &&
                views_.AddVelocity(frame, inputs, main.Value(), velocity.Value(), desc.format)
                    .IsOk(),
            "the velocity export is recorded") &&
        renderer_.AddVisibilityRead(graph, main.Value().visibility, out.words) &&
        AddVisualizations(frame, inputs, main.Value(), depth.Value(), out);
    const auto handleOf = [](const Result<render::RenderHandle>& exported) noexcept {
        return exported ? exported.Value() : render::RenderHandle{};
    };
    constexpr graphics::ResourceAccess ReadBack = graphics::ResourceAccess::CopySource;
    out.visible = handleOf(graph.ExportBuffer(main.Value().culled.visible, ReadBack));
    out.depth = handleOf(graph.ExportTexture(depth.Value(), ReadBack));
    out.velocity = handleOf(graph.ExportTexture(velocity.Value(), ReadBack));
    out.capacity = main.Value().culled.capacity.visible;
    return ok && test_.Check(!out.visible.IsNull() && !out.depth.IsNull() && !out.velocity.IsNull(),
                             "the results are exported");
}

bool PolyteExportRun::Read(const Exported& from, ExportImage& out) noexcept {
    const usize count =
        static_cast<usize>(ExportBufferSize.x) * static_cast<usize>(ExportBufferSize.y);
    const auto bytesOf = [](auto& values) noexcept {
        return Span<uint8>(reinterpret_cast<uint8*>(values.Data()),
                           values.Size() * sizeof(values[0]));
    };
    return test_.Check(out.visible.TryResize(usize{from.capacity} * layout::PolyteItemWords) &&
                           renderer_.ReadWords(from.visible, 0, out.visible.View()) &&
                           renderer_.ReadVisibility(from.words, PolyteTestScreen, out.pixels) &&
                           out.depth.TryResize(count) && out.velocity.TryResize(count * 4) &&
                           renderer_.ReadTexture(from.depth, bytesOf(out.depth)) &&
                           renderer_.ReadTexture(from.velocity, bytesOf(out.velocity)),
                       "the images read back");
}

Vec3d PolyteExportRun::WorldAt(int32 x, int32 y, double depth) const noexcept {
    const double ndcX = (x + 0.5) * 2.0 / PolyteTestScreen.x - 1.0 - ExportJitter.x;
    const double ndcY = 1.0 - (y + 0.5) * 2.0 / PolyteTestScreen.y - ExportJitter.y;
    const Vec3d ray = PolyteTestForward + PolyteTestRight * (ndcX / constants_.viewToClip[0][0]) +
                      Vec3d(0.0, 0.0, ndcY / constants_.viewToClip[1][1]);
    return PolytePlace(0.0, 0.0) + ray * (PolyteTestNear / depth);
}

bool PolyteExportRun::FillFallback(bool wall, Array<uint8>& out) const noexcept {
    auto inverse = fallbackLinear_.TryInverse();
    if (!inverse || !out.TryResize(static_cast<usize>(PolyteTestScreen.x) *
                                   static_cast<usize>(PolyteTestScreen.y))) {
        return false;
    }

    // 키우는 길이는 world 길이다.
    const auto extentOf = [&](const Vec3d& axis) noexcept {
        return ExportFallbackExtent +
               ExportFallbackPad / fallbackLinear_.TransformVector(axis).Length();
    };
    const Vec3d extent(extentOf(Vec3d(1.0, 0.0, 0.0)), extentOf(Vec3d(0.0, 1.0, 0.0)),
                       extentOf(Vec3d(0.0, 0.0, 1.0)));
    usize place = 0;
    for (int32 y = 0; y < PolyteTestScreen.y; ++y) {
        for (int32 x = 0; x < PolyteTestScreen.x; ++x, ++place) {
            const Vec3d local = inverse.Value().TransformVector(
                WorldAt(x, y, PolyteTestNear / ExportWallDistance) - fallbackPosition_);
            const double reach =
                math::Max(math::Abs(local.x) / extent.x,
                          math::Max(math::Abs(local.y) / extent.y, math::Abs(local.z) / extent.z));
            const uint8 inside = reach < 1.0 ? PolyteFallbackInside : uint8{0};
            const bool unsure = math::Abs(reach - 1.0) < ExportFallbackMargin;
            // 벽이 없으면 깊이가 하늘이다.
            out[place] = !wall ? uint8{0} : unsure ? PolyteFallbackUnsure : inside;
        }
    }

    return true;
}

Span<const uint32> PolyteExportRun::AttachmentTable() const noexcept {
    const render::PolytePageStreaming& streaming = renderer_.Polyte().Streaming();
    const uint32 link = streaming.AttachmentsOf(renderer_.MeshRow(0) - 1);
    const Span<const ShaderFloat4> all = streaming.Attachments();
    if (link == 0) {
        return Span<const uint32>();
    }

    const Span<const ShaderFloat4> table = all.Slice(link - 1, all.Size() - (link - 1));
    return Span<const uint32>(reinterpret_cast<const uint32*>(table.Data()), table.Size() * 4);
}

bool PolyteExportRun::Repose(const ExportImage& image, uint32 code, Vec3d& local) noexcept {
    const usize item =
        usize{(code >> layout::PolyteVisibilityTriangleBits) - 1} * layout::PolyteItemWords;
    return skin_.FindPrevious(renderer_.Pages(), image.visible[item + 1],
                              code & layout::PolyteVisibilityTriangleMask, AttachmentTable(),
                              image.visible[item + 2] >> layout::PolyteItemAttachmentShift &
                                  layout::PolyteItemAttachmentMask,
                              local);
}

Vec3d PolyteExportRun::VelocityAt(const ExportInstance& instance, const ExportImage& image,
                                  uint32 code, int32 x, int32 y, double depth) noexcept {
    const Vec3d up(0.0, 0.0, 1.0);
    const double halfWidth = 1.0 / constants_.viewToClip[0][0];
    const double halfHeight = 1.0 / constants_.viewToClip[1][1];
    const double ndcX = (x + 0.5) * 2.0 / PolyteTestScreen.x - 1.0 - ExportJitter.x;
    const double ndcY = 1.0 - (y + 0.5) * 2.0 / PolyteTestScreen.y - ExportJitter.y;
    const double distance = PolyteTestNear / depth;
    const Vec3d world = WorldAt(x, y, depth);
    auto inverse = instance.linear.TryInverse();
    Vec3d local =
        inverse ? inverse.Value().TransformVector(world - instance.position) : Vec3d(0.0, 0.0, 0.0);
    if (instance.bent) {
        ShaderFloat4 rows[render::SplineMeshFloat4Count];
        render::PackSplineMesh(PreviousExportSpline(), rows);
        local = render::SplineMeshReference(rows).DeformPoint(local);
    }

    if (instance.posed && !Repose(image, code, local)) {
        return Vec3d::Splat(ExportUnknownVelocity);
    }

    const Vec3d before = instance.previousLinear.TransformVector(local) +
                         instance.previousPosition - previousCamera_;
    const double beforeDistance = Dot(before, PolyteTestForward);
    const double beforeX = Dot(before, PolyteTestRight) / (beforeDistance * halfWidth);
    const double beforeY = Dot(before, up) / (beforeDistance * halfHeight);
    return Vec3d((beforeX - ndcX) * 0.5, (beforeY - ndcY) * -0.5, distance / beforeDistance - 1.0);
}

bool PolyteExportRun::IsVoxel(const ExportImage& image, uint32 code) const noexcept {
    const usize item = usize{(code >> layout::PolyteVisibilityTriangleBits) - 1};
    const uint32 place = image.visible[item * layout::PolyteItemWords + 1];
    const usize header =
        usize{place >> layout::PolytePlaceUnitShift} * layout::PolyteRootPageWords +
        layout::PolytePageHeaderWords +
        usize{place & layout::PolytePlaceClusterBits} * layout::PolyteClusterWords;
    const Span<const uint32> pages = renderer_.Pages();
    const usize word = header + layout::PolyteClusterVertexWord;
    return word < pages.Size() && (pages[word] & layout::PolyteVoxels) != 0;
}

void PolyteExportRun::Compare(const ExportCase& drawn, const ExportImage& image) noexcept {
    const float wall =
        drawn.second ? static_cast<float>(PolyteTestNear / ExportWallDistance) : 0.0f;
    uint32 covered = 0;
    uint32 wrongDepth = 0;
    uint32 written = 0;
    uint32 wrongVelocity = 0;
    uint32 hidden = 0;
    // velocity를 쓴 voxel의 픽셀이다.
    uint32 voxels = 0;
    // velocity를 쓴 붙임의 픽셀이다.
    uint32 attached = 0;
    double worst = 0.0;
    for (int32 y = 0; y < ExportBufferSize.y; ++y) {
        for (int32 x = 0; x < ExportBufferSize.x; ++x) {
            const usize place = static_cast<usize>(y) * static_cast<usize>(ExportBufferSize.x) +
                                static_cast<usize>(x);
            const IntVec2 inside(x - ExportOrigin.x, y - ExportOrigin.y);
            const bool contained = inside.x >= 0 && inside.y >= 0 &&
                                   inside.x < PolyteTestScreen.x && inside.y < PolyteTestScreen.y;
            const uint64 value = contained
                                     ? image.pixels[static_cast<usize>(inside.y) *
                                                        static_cast<usize>(PolyteTestScreen.x) +
                                                    static_cast<usize>(inside.x)]
                                     : 0;
            const uint32 code = static_cast<uint32>(value);
            const float drawnDepth = platform::BitCast<float>(static_cast<uint32>(value >> 32));
            const bool seen = code != 0 && drawnDepth >= wall;
            covered += code != 0 ? 1u : 0u;
            hidden += code != 0 && !seen ? 1u : 0u;
            wrongDepth += image.depth[place] != (seen ? drawnDepth : wall) ? 1u : 0u;

            const Float16* const texel = &image.velocity[place * 4];
            const uint32 cluster = (code >> layout::PolyteVisibilityTriangleBits) - 1;
            const uint32 word = seen ? image.visible[usize{cluster} * layout::PolyteItemWords] : 0;
            const uint32 row = word & layout::PolyteRowMask;
            if (!seen || (word & layout::PolyteWritesVelocity) == 0) {
                wrongVelocity += texel[0].ToFloat() != render::VelocityNotWrittenMarker ||
                                         texel[1].ToFloat() != 0
                                     ? 1u
                                     : 0u;
                continue;
            }

            ++written;
            voxels += IsVoxel(image, code) ? 1u : 0u;
            const uint32 attachment = image.visible[usize{cluster} * layout::PolyteItemWords + 2] >>
                                          layout::PolyteItemAttachmentShift &
                                      layout::PolyteItemAttachmentMask;
            attached += attachment != 0 ? 1u : 0u;
            if (row >= instances_.Size()) {
                ++wrongVelocity;
                continue;
            }

            const ExportInstance& instance = instances_[row];
            const Vec3d expected =
                VelocityAt(instance, image, code, inside.x, inside.y, drawnDepth);
            const double errors[3] = {math::Abs(texel[0].ToFloat() - expected.x),
                                      math::Abs(texel[1].ToFloat() - expected.y),
                                      math::Abs(texel[2].ToFloat() - expected.z)};
            const double limits[3] = {
                ExportVelocityTolerance + math::Abs(expected.x) * ExportRelativeTolerance,
                ExportVelocityTolerance + math::Abs(expected.y) * ExportRelativeTolerance,
                ExportRatioTolerance + math::Abs(expected.z) * ExportRelativeTolerance};
            const float flags =
                instance.section == ExportAnimatedSection ? render::VelocityPixelAnimation : 0.0f;
            worst = math::Max(worst, math::Max(errors[0], errors[1]));
            wrongVelocity += errors[0] > limits[0] || errors[1] > limits[1] ||
                                     errors[2] > limits[2] || texel[3].ToFloat() != flags
                                 ? 1u
                                 : 0u;
        }
    }

    printf("    %s Polyte export %s: %u pixels drawn, %u behind the wall, %u with velocity (%u "
           "voxels, %u of attached parts), wrong depth %u, wrong velocity %u, largest velocity "
           "error %.6f\n",
           test_.backend, drawn.name, covered, hidden, written, voxels, attached, wrongDepth,
           wrongVelocity, worst);
    (void)test_.Check(drawn.assembly == (attached > 0), "only an assembly draws attached parts");
    (void)test_.Check(drawn.voxels == (voxels > 0), "only the voxel mesh draws voxels");
    (void)test_.Check(covered > 0 && written > 0 && written < covered - hidden,
                      "some instances write velocity and some do not");
    (void)test_.Check(drawn.second == (hidden > 0), "the wall hides what is behind it");
    (void)test_.Check(wrongDepth == 0, "the scene depth is the visibility depth");
    (void)test_.Check(wrongVelocity == 0, "the velocity matches the CPU value");
}

void PolyteExportRun::CompareVisualizations(const ExportCase& drawn, const Exported& from,
                                            ExportImage& image) noexcept {
    const Vec3d center = instances_[0].position - PolytePlace(0.0, 0.0);
    PolyteVisualizeImage painted;
    painted.visibility = image.pixels.View();
    painted.visible = image.visible.View();
    painted.wall = drawn.second ? static_cast<float>(PolyteTestNear / ExportWallDistance) : 0.0f;
    painted.hasSphere = !drawn.voxels;
    painted.sphereCenter =
        Vec3d(Dot(center, PolyteTestForward), Dot(center, PolyteTestRight), center.z);
    const uint32 bins[] = {0, 0, ExportAnimatedBin, 0, 0};
    painted.pages = renderer_.Pages();
    // 1번 행만 작은 구다.
    const bool assemblies[] = {drawn.assembly, false, drawn.assembly, drawn.assembly,
                               drawn.assembly};
    painted.attachments = AttachmentTable();
    painted.assemblies = Span<const bool>(assemblies);
    painted.bins = Span<const uint32>(bins);
    painted.fallbackColor = ExportFallbackColor;
    const usize bytes = static_cast<usize>(PolyteTestScreen.x) *
                        static_cast<usize>(PolyteTestScreen.y) *
                        static_cast<usize>(PolyteVisualizeScale * PolyteVisualizeScale) * 4;
    if (!test_.Check(image.painted.TryResize(bytes * ExportVisualizationCount) &&
                         FillFallback(drawn.second, image.fallback),
                     "the painted screens fit in memory")) {
        return;
    }

    painted.fallback = image.fallback.View();
    for (usize index = 0; index < ExportVisualizationCount; ++index) {
        const Span<uint8> screen = image.painted.View().Slice(index * bytes, bytes);
        if (!test_.Check(renderer_.ReadTexture(from.painted[index], screen),
                         "the painted screen reads back")) {
            return;
        }

        painted.mode = ExportVisualizationAt(index);
        painted.painted = screen;
        if (painted.mode == render::PolyteVisualization::Overview) {
            ComparePolyteOverview(test_, image.painted.View().Left(index * bytes), screen);
        } else {
            ComparePolyteVisualization(test_, allocator_, painted);
        }
    }
}

void PolyteExportRun::Run(const ExportCase& drawn) noexcept {
    if (!test_.Check(AddScene(drawn), "the instances are written")) {
        return;
    }

    MakeView();
    Exported exported;
    bool ok = renderer_.RunFrame([&](const render::SceneGpuFrame& frame) noexcept {
        return AddPasses(frame, drawn, exported);
    });
    ExportImage image(allocator_);
    ok = ok && Read(exported, image);
    if (ok) {
        CompareVisualizations(drawn, exported, image);
    }

    for (const render::RenderHandle painted : exported.painted) {
        renderer_.Retire(painted);
    }

    renderer_.Retire(exported.visible);
    renderer_.Retire(exported.words);
    renderer_.Retire(exported.depth);
    renderer_.Retire(exported.velocity);
    if (renderer_.EndFrame() && ok) {
        Compare(drawn, image);
    }
}

void PolyteExportRun::Close() noexcept {
    views_.Release(renderer_.Device(), renderer_.Retired());
    renderer_.Close();
}

// 구와 잎 다발을 붙인 조립 메시다. 본이 움직이는 것은 붙임의 이전 자리도 본다.
void RunPolyteAssemblyExport(PolyteTestLog& test, graphics::Device& device, Allocator& allocator,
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
    if (!test.Check(base.MakeLeaves(400, 12.0f) && sphere.MakeSphere(48, 96) &&
                        leaves.MakeLeaves(1000, 12.0f) && assembly.Place(Attachments) &&
                        plain.BuildAssembly(assembly, false, voxels) && base.AddBones() &&
                        assembly.Place(Attachments) &&
                        skinned.BuildAssembly(assembly, false, voxels),
                    "the assemblies are built")) {
        return;
    }

    for (const bool moving : {false, true}) {
        PolyteExportRun run(test, device, allocator, set);
        if (run.Open(set, moving ? skinned : plain, small)) {
            const ExportCase cases[] = {
                {moving ? "skinned assembly in the first pass" : "assembly in the first pass",
                 false, true, moving, true},
                {moving ? "skinned assembly in the second pass" : "assembly in the second pass",
                 true, true, moving, true}};
            for (const ExportCase& drawn : cases) {
                run.Run(drawn);
            }
        }

        run.Close();
    }

    (void)test.Check(plain.IsReleased() && skinned.IsReleased(),
                     "the renderer released the assemblies");
}

} // namespace

uint32 RunPolyteExportChecks(const char* name, graphics::Device& device,
                             Allocator& allocator) noexcept {
    PolyteTestLog test;
    test.backend = name;
    test.area = "Polyte export";
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s Polyte export: the device has no 64 bit image atomics for Polyte\n",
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
        PolyteExportRun run(test, device, allocator, *set);
        if (run.Open(*set, large, small)) {
            const ExportCase cases[] = {{"first pass", false}, {"second pass", true}};
            for (const ExportCase& drawn : cases) {
                run.Run(drawn);
            }
        }

        run.Close();
    }

    PolyteTestShape leaves(allocator);
    PolyteTestMesh bundle(allocator);
    PolyteTestMesh skinned(allocator);
    PolyteVoxelSettings voxels;
    voxels.enabled = true;
    voxels.level = 1;
    if (test.Check(leaves.MakeLeaves(3000, 12.0f) && bundle.BuildVoxels(leaves, voxels),
                   "the voxel mesh is built")) {
        PolyteExportRun run(test, device, allocator, *set);
        if (run.Open(*set, bundle, small)) {
            const ExportCase cases[] = {{"voxels in the first pass", false, true},
                                        {"voxels in the second pass", true, true}};
            for (const ExportCase& drawn : cases) {
                run.Run(drawn);
            }
        }

        run.Close();
    }

    if (test.Check(leaves.AddBones() && skinned.BuildVoxels(leaves, voxels),
                   "the skinned voxel mesh is built")) {
        PolyteExportRun run(test, device, allocator, *set);
        if (run.Open(*set, skinned, small)) {
            const ExportCase cases[] = {{"skinned voxels in the first pass", false, true, true},
                                        {"skinned voxels in the second pass", true, true, true}};
            for (const ExportCase& drawn : cases) {
                run.Run(drawn);
            }
        }

        run.Close();
    }

    RunPolyteAssemblyExport(test, device, allocator, *set, small);
    (void)test.Check(large.IsReleased() && small.IsReleased() && bundle.IsReleased() &&
                         skinned.IsReleased(),
                     "the renderer released every source");
    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.failures;
}
#else
uint32 RunPolyteExportChecks(const char* name, graphics::Device&, Allocator&) noexcept {
    printf("  [NOT RUN] %s Polyte export: this build has no Polyte builder\n", name);
    return 0;
}
#endif

} // namespace sandbox
