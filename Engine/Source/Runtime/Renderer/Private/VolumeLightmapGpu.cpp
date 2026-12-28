#include <Renderer/VolumeLightmapGpu.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"
#include "EngineComputeDispatch.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/VolumeLightmapShaderParameters.h>
#include <RendererShaders/VolumeLightmapShaderParameters.shaderparams.h>

// 볼륨 라이트맵 텍스처 두 장을 만들고 쓰는 pass다(Docs/Design/Renderer 30.6.10절 RS7e4 — UE
// FVolumetricLightmapBrickAtlas·FPrecomputedVolumetricLightmapData::AddToSceneData의 GPU 쪽).
namespace rocks::render {

namespace volume_lightmap_gpu_cpp {

TraceScopeName CopyPassName("Renderer.VolumeLightmapCopy");
TraceScopeName UploadPassName("Renderer.VolumeLightmapUpload");
TraceScopeName IndirectionPassName("Renderer.VolumeLightmapIndirection");

constexpr uint64 BytesPerKib = 1024;
constexpr uint64 StackTexelBytes = 4;
constexpr uint64 HalfAmbientTexelBytes = 8;

graphics::PipelineBindingNames TargetNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "volumeLightmapStackTarget";
    return names;
}

// 고른 ambient 대상 하나만 slot 1에 묶는다(다른 하나는 셰이더에 남지 않는다).
graphics::PipelineBindingNames AmbientTargetNames(VolumeLightmapAmbientFormat format) noexcept {
    graphics::PipelineBindingNames names = TargetNames();
    names.writableTextures[1] = format == VolumeLightmapAmbientFormat::R11g11b10f
                                    ? "volumeLightmapAmbientTarget"
                                    : "volumeLightmapAmbientHalfTarget";
    return names;
}

graphics::PipelineBindingNames UploadNames(VolumeLightmapAmbientFormat format) noexcept {
    graphics::PipelineBindingNames names = AmbientTargetNames(format);
    names.bufferViews[0] = "volumeLightmapUploadSlots";
    names.bufferViews[1] = "volumeLightmapUploadTexels";
    return names;
}

graphics::PipelineBindingNames IndirectionNames() noexcept {
    graphics::PipelineBindingNames names = TargetNames();
    names.bufferViews[0] = "volumeLightmapIndirectionCells";
    return names;
}

// 셰이더 하나를 연다. 집합에 없으면 비워 둔다.
Result<void> OpenOptional(Allocator& allocator, ShaderSet& shaders,
                          const shader::ShaderTypeName& type, uint32 permutation,
                          const shader::ShaderParameterLayout& layout,
                          const graphics::PipelineBindingNames& names,
                          PostShaderPass& out) noexcept {
    auto opened = post_pass::OpenPass(allocator, shaders, type, permutation, layout, names);
    if (opened) {
        out = Move(opened.Value());
        return Result<void>::Success();
    }

    return opened.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                 : Result<void>::Failure(opened.Error());
}

bool IsReady(const RenderHandleTable& handles, RenderHandle handle) noexcept {
    auto state = handles.State(handle);
    return state && state.Value() == RenderResourceState::Ready;
}

Result<GraphTexture> CreateVolume(RenderGraph& graph, const IntVec3& size,
                                  graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.depth = static_cast<uint32>(size.z);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

// 두 텍스처의 쓰기 view를 파라미터에 채운다.
template <typename Parameters>
Result<void> BindTargets(RenderGraph& graph, GraphTexture stack, GraphTexture ambient,
                         VolumeLightmapAmbientFormat format, Parameters& parameters) noexcept {
    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    auto stackView = graph.CreateTextureView(stack, desc);
    if (!stackView) {
        return Result<void>::Failure(stackView.Error());
    }

    auto ambientView = graph.CreateTextureView(ambient, desc);
    if (!ambientView) {
        return Result<void>::Failure(ambientView.Error());
    }

    parameters.volumeLightmapStackTarget.view = stackView.Value();
    if (format == VolumeLightmapAmbientFormat::R11g11b10f) {
        parameters.volumeLightmapAmbientTarget.view = ambientView.Value();
    } else {
        parameters.volumeLightmapAmbientHalfTarget.view = ambientView.Value();
    }

    return Result<void>::Success();
}

uint64 TexelCount(const IntVec3& size) noexcept {
    return static_cast<uint64>(size.x) * static_cast<uint64>(size.y) * static_cast<uint64>(size.z);
}

} // namespace volume_lightmap_gpu_cpp

graphics::PixelFormat
VolumeLightmapAmbientPixelFormat(VolumeLightmapAmbientFormat format) noexcept {
    return format == VolumeLightmapAmbientFormat::R11g11b10f ? graphics::PixelFormat::RG11B10Ufloat
                                                             : graphics::PixelFormat::RGBA16Float;
}

Result<void> OpenVolumeLightmap(Allocator& allocator, ShaderSet& shaders,
                                VolumeLightmapShaders& out) noexcept {
    using namespace volume_lightmap_gpu_cpp;
    VolumeLightmapShaders opened;
    for (uint32 index = 0; index < VolumeLightmapAmbientFormatCount; ++index) {
        const auto format = static_cast<VolumeLightmapAmbientFormat>(index);
        if (auto upload =
                OpenOptional(allocator, shaders, VolumeLightmapUploadComputeType, index,
                             shader::ShaderParameterLayoutOf<VolumeLightmapUploadParameters>(),
                             UploadNames(format), opened.upload[index]);
            !upload) {
            return upload;
        }

        if (auto copy =
                OpenOptional(allocator, shaders, VolumeLightmapCopyComputeType, index,
                             shader::ShaderParameterLayoutOf<VolumeLightmapCopyParameters>(),
                             AmbientTargetNames(format), opened.copy[index]);
            !copy) {
            return copy;
        }
    }

    if (auto indirection =
            OpenOptional(allocator, shaders, VolumeLightmapIndirectionComputeType, 0,
                         shader::ShaderParameterLayoutOf<VolumeLightmapIndirectionParameters>(),
                         IndirectionNames(), opened.indirection);
        !indirection) {
        return indirection;
    }

    out = Move(opened);
    return Result<void>::Success();
}

bool SelectVolumeLightmapAmbientFormat(const graphics::Device& device,
                                       const VolumeLightmapShaders& shaders,
                                       VolumeLightmapAmbientFormat& out,
                                       const char*& reason) noexcept {
    const auto isUsable = [&device](graphics::PixelFormat format) noexcept {
        return graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format),
                                            graphics::PixelFormatCaps::Texture3D |
                                                graphics::PixelFormatCaps::Filterable |
                                                graphics::PixelFormatCaps::StorageWrite);
    };
    if (!isUsable(graphics::PixelFormat::RGBA8Unorm)) {
        reason = "the device cannot write or filter RGBA8Unorm 3D textures";
        return false;
    }

    reason = "the engine shader set has no volume lightmap shaders for this device";
    for (uint32 index = 0; index < VolumeLightmapAmbientFormatCount; ++index) {
        const auto format = static_cast<VolumeLightmapAmbientFormat>(index);
        if (!shaders.IsOpen(format)) {
            continue;
        }

        if (isUsable(VolumeLightmapAmbientPixelFormat(format))) {
            out = format;
            return true;
        }

        reason = "the device cannot write or filter the ambient 3D texture formats";
    }

    return false;
}

VolumeLightmapGpu::VolumeLightmapGpu(Allocator& allocator) noexcept : plan_(allocator) {
}

Result<void> VolumeLightmapGpu::Prepare(const graphics::Device& device,
                                        const RenderHandleTable& handles,
                                        const VolumeLightmapShaders& shaders,
                                        RenderVolumeLightmapTable& table,
                                        uint32 maxUploadKib) noexcept {
    using namespace volume_lightmap_gpu_cpp;
    if (isRecorded_) {
        Log::Error(LogRenderer,
                   "Volume lightmap uploads were not finished (FinishVolumeLightmaps was not "
                   "called after the graph); they are recorded again");
        isRecorded_ = false;
    }

    // 렌더러를 닫았다 다시 열면 테이블만 남으므로 테이블이 아는 배치로 판단한다.
    if (!table.ResidentLayout().IsEmpty() &&
        (resident_.IsNull() || !IsReady(handles, resident_.stack) ||
         !IsReady(handles, resident_.ambient))) {
        table.RejectAll(ErrorCode::DependencyFailed, "its textures were lost");
        lost_ = resident_;
        resident_ = Textures{};
    }

    if (table.PendingBrickCount() != 0) {
        // 텍스처가 있으면 그 형식을 이어 쓴다.
        const char* reason = "the engine shader set no longer has its shaders";
        const bool isSupported =
            resident_.IsNull()
                ? SelectVolumeLightmapAmbientFormat(device, shaders, ambientFormat_, reason)
                : shaders.IsOpen(ambientFormat_);
        if (!isSupported) {
            table.RejectUploading(ErrorCode::Unsupported, reason);
        }
    }

    const graphics::DeviceLimits& deviceLimits = device.Caps().limits;
    VolumeLightmapUploadLimits limits;
    limits.textureSize3D = deviceLimits.textureSize3D;
    limits.bufferBytes = deviceLimits.storageBufferBytes;
    limits.brickBytes =
        math::Min(uint64{maxUploadKib} * BytesPerKib, deviceLimits.storageBufferBytes);
    limits.bricks = math::Min(MaxWrappedGroupsPerAxis, deviceLimits.computeGroupCount[0]);
    return table.Plan(limits, plan_);
}

void VolumeLightmapGpu::Retire(Textures& textures, Array<RenderHandle>& retired) noexcept {
    RenderHandle* const both[] = {&textures.stack, &textures.ambient};
    for (RenderHandle* handle : both) {
        if (handle->IsNull()) {
            continue;
        }

        if (auto pushed = retired.TryPushBack(*handle); !pushed) {
            Log::Error(LogRenderer,
                       "Volume lightmap texture handle {Index} could not be handed back for "
                       "retire",
                       handle->slot.index);
        }

        *handle = RenderHandle{};
    }

    textures.layout = VolumeLightmapLayout{};
}

Result<void> VolumeLightmapGpu::CreateTextures(RenderGraph& graph) noexcept {
    using namespace volume_lightmap_gpu_cpp;
    auto stack = CreateVolume(graph, plan_.layout.StackSize(), graphics::PixelFormat::RGBA8Unorm,
                              "VolumeLightmapStack");
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto ambient =
        CreateVolume(graph, plan_.layout.LayerSize(),
                     VolumeLightmapAmbientPixelFormat(ambientFormat_), "VolumeLightmapAmbient");
    if (!ambient) {
        return Result<void>::Failure(ambient.Error());
    }

    graphStack_ = stack.Value();
    graphAmbient_ = ambient.Value();
    const IntVec3 size = plan_.layout.StackSize();
    Log::Info(LogRenderer,
              "Volume lightmap textures: {Slots} brick slots, {Width}x{Height}x{Depth}, ambient "
              "format {Format}",
              plan_.layout.Capacity(), size.x, size.y, size.z,
              ambientFormat_ == VolumeLightmapAmbientFormat::R11g11b10f ? "RG11B10Ufloat"
                                                                        : "RGBA16Float");
    return Result<void>::Success();
}

Result<void> VolumeLightmapGpu::RecordCopy(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaderSet,
                                           const VolumeLightmapShaders& shaders) noexcept {
    using namespace volume_lightmap_gpu_cpp;
    auto stack = graph.ImportTexture(resident_.stack, "VolumeLightmapPreviousStack");
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto ambient = graph.ImportTexture(resident_.ambient, "VolumeLightmapPreviousAmbient");
    if (!ambient) {
        return Result<void>::Failure(ambient.Error());
    }

    auto* parameters = graph.AllocateParameters<VolumeLightmapCopyParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->volumeLightmapPreviousStack.texture = stack.Value();
    parameters->volumeLightmapPreviousAmbient.texture = ambient.Value();
    if (auto bound = BindTargets(graph, graphStack_, graphAmbient_, ambientFormat_, *parameters);
        !bound) {
        return bound;
    }

    const VolumeLightmapLayout& next = plan_.layout;
    const VolumeLightmapLayout& previous = plan_.previous;
    VolumeLightmapCopyConstants constants{};
    constants.copyBricks = {plan_.copiedSlots, next.PaddedBrickSize(),
                            static_cast<uint32>(next.bricks.x), static_cast<uint32>(next.bricks.y)};
    constants.copyLayers = {
        static_cast<uint32>(next.LayerSize().z), static_cast<uint32>(previous.LayerSize().z),
        static_cast<uint32>(previous.bricks.x), static_cast<uint32>(previous.bricks.y)};
    const PostShaderPass& pass = shaders.copy[static_cast<uint32>(ambientFormat_)];
    return AddComputeParametersPass(graph, cache, shaderSet, pass.entry, *pass.map,
                                    AmbientTargetNames(ambientFormat_), parameters, &constants,
                                    WrapGroupCount(plan_.copiedSlots), CopyPassName,
                                    "volume lightmap copy");
}

Result<void> VolumeLightmapGpu::RecordUpload(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaderSet,
                                             const VolumeLightmapShaders& shaders,
                                             const VolumeLightmapBrickUpload& upload) noexcept {
    using namespace volume_lightmap_gpu_cpp;
    auto slots = engine_compute::UploadRawBuffer(graph, engine_compute::BytesOf(upload.slots),
                                                 "VolumeLightmapUploadSlots");
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    auto texels = engine_compute::UploadRawBuffer(graph, engine_compute::BytesOf(upload.texels),
                                                  "VolumeLightmapUploadTexels");
    if (!texels) {
        return Result<void>::Failure(texels.Error());
    }

    auto* parameters = graph.AllocateParameters<VolumeLightmapUploadParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->volumeLightmapUploadSlots.view = slots.Value();
    parameters->volumeLightmapUploadTexels.view = texels.Value();
    if (auto bound = BindTargets(graph, graphStack_, graphAmbient_, ambientFormat_, *parameters);
        !bound) {
        return bound;
    }

    const VolumeLightmapLayout& layout = plan_.layout;
    VolumeLightmapUploadConstants constants{};
    constants.uploadBricks = {upload.brickCount, layout.PaddedBrickSize(),
                              static_cast<uint32>(layout.bricks.x),
                              static_cast<uint32>(layout.bricks.y)};
    constants.uploadLayer = {static_cast<uint32>(layout.LayerSize().z), 0u, 0u, 0u};
    const PostShaderPass& pass = shaders.upload[static_cast<uint32>(ambientFormat_)];
    return AddComputeParametersPass(
        graph, cache, shaderSet, pass.entry, *pass.map, UploadNames(ambientFormat_), parameters,
        &constants, WrapGroupCount(upload.brickCount), UploadPassName, "volume lightmap upload");
}

Result<void> VolumeLightmapGpu::RecordIndirection(RenderGraph& graph, PipelineCache& cache,
                                                  ShaderSet& shaderSet,
                                                  const VolumeLightmapShaders& shaders) noexcept {
    using namespace volume_lightmap_gpu_cpp;
    const bool isWhole = !plan_.indirection.IsEmpty();
    auto cells =
        engine_compute::UploadRawBuffer(graph,
                                        isWhole ? engine_compute::BytesOf(plan_.indirection)
                                                : engine_compute::BytesOf(plan_.cellEdits),
                                        "VolumeLightmapIndirectionCells");
    if (!cells) {
        return Result<void>::Failure(cells.Error());
    }

    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    auto stack = graph.CreateTextureView(graphStack_, desc);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto* parameters = graph.AllocateParameters<VolumeLightmapIndirectionParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->volumeLightmapIndirectionCells.view = cells.Value();
    parameters->volumeLightmapStackTarget.view = stack.Value();
    const IntVec3 size = plan_.layout.StackSize();
    const uint32 count =
        static_cast<uint32>(isWhole ? plan_.indirection.Size() : plan_.cellEdits.Size());
    VolumeLightmapIndirectionConstants constants{};
    constants.indirectionRegion = {count, static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                                   plan_.layout.IndirectionFirstZ()};
    constants.indirectionInput = {isWhole ? 0u : 1u, 0u, 0u, 0u};
    return AddComputeParametersPass(
        graph, cache, shaderSet, shaders.indirection.entry, *shaders.indirection.map,
        IndirectionNames(), parameters, &constants,
        WrapGroupCount(GroupsFor(count, VolumeLightmapIndirectionGroupSize)), IndirectionPassName,
        "volume lightmap indirection");
}

Result<void> VolumeLightmapGpu::Record(RenderGraph& graph, PipelineCache& cache,
                                       ShaderSet& shaderSet, const VolumeLightmapShaders& shaders,
                                       Array<RenderHandle>& retired) noexcept {
    graphStack_ = GraphTexture{};
    graphAmbient_ = GraphTexture{};
    // 확정하지 못한 채 남은 텍스처다(앞 프레임이 기록 도중에 실패했다).
    Retire(recorded_, retired);
    Retire(lost_, retired);
    if (plan_.layout.IsEmpty()) {
        // 남은 텍스처는 Finish가 놓는다.
        isRecorded_ = !resident_.IsNull();
        return Result<void>::Success();
    }

    const bool isGrown = resident_.IsNull() || resident_.layout != plan_.layout;
    const bool isWritten = isGrown || !plan_.uploads.IsEmpty() || plan_.WritesIndirection();
    if (isWritten && !shaders.IsOpen(ambientFormat_)) {
        Log::Error(LogRenderer, "The engine shader set has no volume lightmap shaders");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (isGrown) {
        if (auto created = CreateTextures(graph); !created) {
            return created;
        }

        if (plan_.copiedSlots != 0) {
            if (auto copied = RecordCopy(graph, cache, shaderSet, shaders); !copied) {
                return copied;
            }
        }
    } else {
        auto stack = graph.ImportTexture(resident_.stack, "VolumeLightmapStack");
        if (!stack) {
            return Result<void>::Failure(stack.Error());
        }

        auto ambient = graph.ImportTexture(resident_.ambient, "VolumeLightmapAmbient");
        if (!ambient) {
            return Result<void>::Failure(ambient.Error());
        }

        graphStack_ = stack.Value();
        graphAmbient_ = ambient.Value();
    }

    for (const VolumeLightmapBrickUpload& upload : plan_.uploads) {
        if (auto uploaded = RecordUpload(graph, cache, shaderSet, shaders, upload); !uploaded) {
            return uploaded;
        }
    }

    if (plan_.WritesIndirection()) {
        if (auto written = RecordIndirection(graph, cache, shaderSet, shaders); !written) {
            return written;
        }
    }

    if (isGrown) {
        auto stack = graph.ExportTexture(graphStack_);
        if (!stack) {
            return Result<void>::Failure(stack.Error());
        }

        recorded_.stack = stack.Value();
        auto ambient = graph.ExportTexture(graphAmbient_);
        if (!ambient) {
            return Result<void>::Failure(ambient.Error());
        }

        recorded_.ambient = ambient.Value();
        recorded_.layout = plan_.layout;
    }

    isRecorded_ = isWritten;
    return Result<void>::Success();
}

void VolumeLightmapGpu::Finish(bool executed, RenderVolumeLightmapTable& table,
                               Array<RenderHandle>& retired) noexcept {
    const bool isCommitted = isRecorded_ && executed;
    isRecorded_ = false;
    if (!isCommitted) {
        Retire(recorded_, retired);
        return;
    }

    if (!recorded_.IsNull() || plan_.layout.IsEmpty()) {
        Retire(resident_, retired);
        resident_ = recorded_;
        recorded_ = Textures{};
    }

    table.Commit(plan_);
}

void VolumeLightmapGpu::Release(Array<RenderHandle>& retired) noexcept {
    Retire(recorded_, retired);
    Retire(lost_, retired);
    Retire(resident_, retired);
    graphStack_ = GraphTexture{};
    graphAmbient_ = GraphTexture{};
    isRecorded_ = false;
}

VolumeLightmapStats
VolumeLightmapGpu::Stats(const RenderVolumeLightmapTable& table) const noexcept {
    using namespace volume_lightmap_gpu_cpp;
    VolumeLightmapStats stats;
    stats.bricks = table.UsedSlotCount();
    stats.pendingBricks = table.PendingBrickCount();
    stats.usedParts = table.UsedPartCount();
    stats.usedCellParts = table.UsedCellPartCount();
    if (!table.Layout().IsEmpty()) {
        stats.freeSlots = table.Layout().Capacity() - stats.bricks;
    }

    if (!resident_.IsNull()) {
        const uint64 ambientTexelBytes = ambientFormat_ == VolumeLightmapAmbientFormat::R11g11b10f
                                             ? StackTexelBytes
                                             : HalfAmbientTexelBytes;
        stats.textureBytes = TexelCount(resident_.layout.StackSize()) * StackTexelBytes +
                             TexelCount(resident_.layout.LayerSize()) * ambientTexelBytes;
    }

    return stats;
}

} // namespace rocks::render
