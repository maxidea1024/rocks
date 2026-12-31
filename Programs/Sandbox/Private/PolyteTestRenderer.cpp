#include "PolyteTestRenderer.h"

#if SANDBOX_POLYTE_BUILD
#include "SandboxShaders.h"
#include <Platform/Memory.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/RenderView.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;
using shader::ShaderFloat4;

namespace {

namespace layout = polyte_layout;

constexpr IntVec2 PolyteTestHzbSize{640, 360};
constexpr uint32 PolyteTestHzbMips = 10;
constexpr float PolyteOrthoFar = 5000.0f;
constexpr uint32 MaxPolyteLoadFrames = 32;
// 읽는 CS의 그룹 한 변이다(ImageAtomic64.rsf ReadCS).
constexpr uint32 PolyteReadGroupSide = 4;
// 아래 word와 위 word다.
constexpr uint32 PolyteWordSlices = 2;
// world 자리가 커도 카메라에 상대적으로 계산하는지 본다.
const Vec3d PolyteCameraPlace(1203040.0, -508030.0, 3020.0);

} // namespace

bool PolyteTestLog::Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s %s, frame %u: %s\n", backend, area, frame, what);
    }

    return condition;
}

render::PolyteCullView MakePolyteTestView(bool ortho) noexcept {
    // 앞, 오른쪽, 위다(서로 직교한다).
    const Vec3 forward(PolyteTestForward);
    const Vec3 right(PolyteTestRight);
    const float aspect =
        static_cast<float>(PolyteTestScreen.x) / static_cast<float>(PolyteTestScreen.y);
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
        camera.translatedToClip[axis][2] = ortho ? -along[axis] / PolyteOrthoFar : 0.0f;
        camera.translatedToClip[axis][3] = ortho ? 0.0f : along[axis];
    }

    camera.translatedToClip[3][2] = ortho ? 1.0f : PolyteTestNear;
    camera.translatedToClip[3][3] = ortho ? 1.0f : 0.0f;
    camera.viewToClip[0][0] = scaleX;
    camera.viewToClip[1][1] = scaleY;
    camera.viewToClip[2][2] = ortho ? -1.0f / PolyteOrthoFar : 0.0f;
    camera.viewToClip[2][3] = ortho ? 0.0f : 1.0f;
    camera.viewToClip[3][2] = ortho ? 1.0f : PolyteTestNear;
    camera.viewToClip[3][3] = ortho ? 1.0f : 0.0f;
    render::SplitDoubleFloat(PolyteCameraPlace, camera.positionHigh, camera.positionLow);
    camera.viewSize = PolyteTestScreen;
    camera.hzbSize = PolyteTestHzbSize;
    camera.hzbMips = PolyteTestHzbMips;
    view.previous = camera;
    view.forward = shader::ShaderFloat3{forward.x, forward.y, forward.z};
    view.nearPlane = PolyteTestNear;
    view.nearClip = !ortho;
    return view;
}

Vec3d PolytePlace(double ahead, double side) noexcept {
    return PolyteCameraPlace + PolyteTestForward * ahead + PolyteTestRight * side;
}

bool AppendPolyteInstance(Array<ShaderFloat4>& scene, const Mat4d& linear, const Vec3d& position,
                          uint32 meshRow, float worldPad) noexcept {
    const usize first = scene.Size();
    if (!scene.TryResize(first + render::GpuSceneInstanceFloat4Count)) {
        return false;
    }

    ShaderFloat4* const entry = &scene[first];
    const uint32 flags =
        linear.Determinant() < 0.0 ? render::GpuSceneInstanceFlagNegativeDeterminant : 0u;
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    render::SplitDoubleFloat(position, high, low);
    const float offsets[3] = {low.x, low.y, low.z};
    entry[render::GpuSceneCurrentPositionFloat4] =
        ShaderFloat4{high.x, high.y, high.z, static_cast<float>(flags)};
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

Result<render::GraphBufferView> UploadNoInstanceValues(render::RenderGraph& graph) noexcept {
    const ShaderFloat4 zero{0.0f, 0.0f, 0.0f, 0.0f};
    return render::UploadFloat4Buffer(graph, Span<const ShaderFloat4>(&zero, 1),
                                      "PolyteTestNoValues");
}

Result<render::GraphTextureView> MakePolyteTestHzb(render::RenderGraph& graph,
                                                   const render::PolyteCullCamera& camera,
                                                   float depth) noexcept {
    static TraceScopeName passName("Sandbox.PolyteTestHzb");
    using Out = Result<render::GraphTextureView>;
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(camera.hzbSize.x);
    desc.height = static_cast<uint32>(camera.hzbSize.y);
    desc.mipLevels = camera.hzbMips;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, "PolyteTestHzb");
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    for (uint32 mip = 0; mip < camera.hzbMips; ++mip) {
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
    view.mipCount = camera.hzbMips;
    return graph.CreateTextureView(texture.Value(), view);
}

PolyteTestRenderer::PolyteTestRenderer(PolyteTestLog& log, graphics::Device& device,
                                       Allocator& allocator, render::ShaderSet& shaders) noexcept
    : log_(log), allocator_(allocator), device_(device), shaders_(shaders), handles_(allocator),
      pool_(allocator, device), arena_(allocator), cache_(allocator, device), retired_(allocator),
      polyte_(allocator), gpu_(allocator), pages_(allocator) {
    polyte_.SetCaps(render::PolyteCapsOf(device));
    // 시험마다 화면이 달라도 모든 page를 본다. 요청은 page 스트리밍 시험이 따로 켠다.
    render::PolyteSettings settings;
    settings.loadAllPages = true;
    SetSettings(settings);
}

void PolyteTestRenderer::SetStreamingPages(uint32 pages) noexcept {
    polyte_.Streaming().SetCapacity(polyte_.PageSlotLimit(), pages);
}

uint32 PolyteTestRenderer::PagesNeededFor(Span<const uint32> words) noexcept {
    return polyte_.Streaming().SetRequests(words) ? polyte_.Streaming().Stats().requestedPages : 0;
}

bool PolyteTestRenderer::Track(uint32 slot, PolyteTestMesh& mesh) noexcept {
    if (!log_.Check(polyte_.TrackMesh(slot, mesh.Desc()).IsOk(), "the renderer takes the mesh")) {
        return false;
    }

    ++meshCount_;
    pageCount_ += mesh.PageCount();
    return true;
}

bool PolyteTestRenderer::BeginFrame() noexcept {
    ++log_.frame;
    gpu_.CollectRequests(device_, polyte_);
    return log_.Check(polyte_.Update(log_.frame).IsOk() && MirrorPages(),
                      "the page streaming is updated");
}

bool PolyteTestRenderer::MirrorPages() noexcept {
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

render::RenderGraphDesc PolyteTestRenderer::MakeGraphDesc() noexcept {
    render::RenderGraphDesc desc;
    desc.device = &device_;
    desc.handles = &handles_;
    desc.pool = &pool_;
    desc.arena = &arena_;
    desc.frame = log_.frame;
    return desc;
}

render::SceneGpuFrame PolyteTestRenderer::MakeFrame(render::RenderGraph& graph) noexcept {
    return render::SceneGpuFrame{device_, handles_, graph, cache_, shaders_, retired_, log_.frame};
}

bool PolyteTestRenderer::Prepare(const render::SceneGpuFrame& frame) noexcept {
    return log_.Check(gpu_.Prepare(frame, polyte_).IsOk() &&
                          (meshCount_ == 0 || gpu_.Binding() != nullptr),
                      "the Polyte buffers are ready");
}

bool PolyteTestRenderer::Execute(render::RenderGraph& graph) noexcept {
    const auto executed = graph.Execute();
    if (!executed) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return log_.Check(executed.IsOk(), "the graph executes");
}

bool PolyteTestRenderer::ReadWords(render::RenderHandle handle, uint64 firstWord,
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

bool PolyteTestRenderer::AddVisibilityRead(render::RenderGraph& graph,
                                           const render::PolyteVisibilityTarget& target,
                                           render::RenderHandle& out) noexcept {
    static TraceScopeName passName("Sandbox.PolyteVisibilityRead");
    if (readPipeline_.IsNull()) {
        graphics::ComputePipelineDesc readDesc;
        readDesc.bindings.writableTextures[0] = "Words";
        auto made = ::sandbox::shaders::CreateComputePipeline(
            device_, ::sandbox::shaders::ImageAtomic64ReadCS, readDesc);
        if (!log_.Check(made.IsOk(), "the read back pipeline is created")) {
            return false;
        }

        readPipeline_ = made.Value();
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(target.size.x);
    desc.height = static_cast<uint32>(target.size.y);
    desc.depth = PolyteWordSlices;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Storage;
    auto words = graph.CreateTexture(desc, "PolyteVisibilityWords");
    if (!log_.Check(words.IsOk(), "the read back texture is made")) {
        return false;
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.mipCount = 1;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(words.Value(), viewDesc);
    if (!log_.Check(write.IsOk(), "the read back view is made")) {
        return false;
    }

    const render::GraphTextureView wordsView = write.Value();
    const render::GraphTexture visibility = target.texture;
    const graphics::PipelineHandle pipeline = readPipeline_;
    // 텍스처 slot은 형식마다 다르다(Vulkan은 모든 자원이 한 번호를 나눠 쓴다).
    const uint32 visibilitySlot =
        ::sandbox::shaders::TextureSlot(::sandbox::shaders::ImageAtomic64ReadCS, "Written");
    render::GraphPassAccesses accesses(graph);
    accesses.Texture(visibility, graphics::ResourceAccess::SrvCompute)
        .TextureView(wordsView, graphics::ResourceAccess::UavCompute);
    const uint32 groups[2] = {(desc.width + PolyteReadGroupSide - 1) / PolyteReadGroupSide,
                              (desc.height + PolyteReadGroupSide - 1) / PolyteReadGroupSide};
    auto added = graph.AddPass(passName, render::GraphPassKind::Compute,
                               render::GraphPassFlags::None, accesses,
                               [pipeline, visibility, visibilitySlot, wordsView, x = groups[0],
                                y = groups[1]](render::GraphPassContext& pass) noexcept {
                                   graphics::CommandContext& commands = pass.Commands();
                                   commands.SetPipeline(pipeline);
                                   commands.SetTexture(graphics::ShaderStage::Compute,
                                                       visibilitySlot, pass.Texture(visibility));
                                   commands.SetWritableTexture(0, pass.View(wordsView));
                                   commands.Dispatch(x, y);
                               });
    auto exported = added ? graph.ExportTexture(words.Value())
                          : Result<render::RenderHandle>::Failure(added.Error());
    out = exported ? exported.Value() : render::RenderHandle{};
    return log_.Check(exported.IsOk(), "the read back is recorded");
}

bool PolyteTestRenderer::ReadTexture(render::RenderHandle handle, Span<uint8> out,
                                     uint32 plane) noexcept {
    auto texture = handles_.Texture(handle);
    return texture && device_.ReadTexture(texture.Value(), 0, plane, out).IsOk();
}

bool PolyteTestRenderer::ReadVisibility(render::RenderHandle handle, IntVec2 size,
                                        Array<uint64>& out) noexcept {
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    Array<uint32> words(allocator_);
    if (!words.TryResize(count * PolyteWordSlices) || !out.TryResize(count) ||
        !ReadTexture(handle, Span<uint8>(reinterpret_cast<uint8*>(words.Data()),
                                         words.Size() * sizeof(uint32)))) {
        return false;
    }

    for (usize pixel = 0; pixel < count; ++pixel) {
        out[pixel] = uint64{words[count + pixel]} << 32 | words[pixel];
    }

    return true;
}

void PolyteTestRenderer::Retire(render::RenderHandle handle) noexcept {
    if (!handle.IsNull()) {
        (void)log_.Check(retired_.TryPushBack(handle).IsOk(), "the handle is retired");
    }
}

bool PolyteTestRenderer::EndFrame() noexcept {
    RetireAll();
    return arena_.Reset().IsOk();
}

bool PolyteTestRenderer::IsStreaming() const noexcept {
    const render::PolyteStreamingStats stats = polyte_.Streaming().Stats();
    return stats.rootPages + stats.streamingPages < pageCount_;
}

void PolyteTestRenderer::LinkAttachments(Array<ShaderFloat4>& scene) const noexcept {
    for (usize first = 0; first < scene.Size(); first += render::GpuSceneInstanceFloat4Count) {
        const uint32 row = static_cast<uint32>(scene[first + render::GpuSceneWorldOffsetFloat4].z);
        scene[first + render::GpuSceneBoundsPadFloat4].z =
            row == 0 ? 0.0f : static_cast<float>(polyte_.Streaming().AttachmentsOf(row - 1));
    }
}

bool PolyteTestRenderer::LoadEveryPage() noexcept {
    for (uint32 frame = 0; frame < MaxPolyteLoadFrames; ++frame) {
        const bool ran = RunFrame([](const render::SceneGpuFrame&) noexcept { return true; });
        if (!EndFrame() || !ran) {
            return false;
        }

        if (!IsStreaming()) {
            return true;
        }
    }

    return log_.Check(false, "every page is loaded");
}

void PolyteTestRenderer::RetireAll() noexcept {
    for (const render::RenderHandle handle : retired_) {
        auto begun = handles_.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device_, handle, begun.Value());
            (void)handles_.Remove(handle);
        }
    }

    retired_.Clear();
}

void PolyteTestRenderer::Close() noexcept {
    for (uint32 slot = 0; slot < meshCount_; ++slot) {
        polyte_.UntrackMesh(slot);
    }

    if (!readPipeline_.IsNull()) {
        device_.Retire(readPipeline_);
        readPipeline_ = graphics::PipelineHandle{};
    }

    polyte_.Streaming().CollectReleased();
    gpu_.Release(device_, retired_);
    (void)log_.Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
    RetireAll();
    (void)log_.Check(handles_.Count() == 0, "the handle table is empty at the end");
}

} // namespace sandbox
#endif
