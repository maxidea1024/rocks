#include <Renderer/UpscalerComputePass.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <Renderer/RendererLog.h>

// 외부 업스케일러 compute pass 하나다(Docs/Design/Renderer 50.7절 UP3d 구현 메모 — FSR host의 pass
// 넣기를 공용으로 뺀 것).
namespace rocks::render {

namespace {

// layout이 constants 구조체 cbuffer를 선언했는가다.
bool DeclaresConstants(const shader::ShaderBindingLayout& layout,
                       const shader::ShaderParameterLayout& constants) noexcept {
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        if (resource.kind == shader::ShaderResourceKind::ConstantBuffer &&
            resource.structId == constants.structId) {
            return true;
        }
    }

    return false;
}

// pass 람다가 값으로 잡는 기록이다.
struct UpscalerPassRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    const ShaderBindingMap* constantMap = nullptr;
    GraphConstantBuffer constants;
    graphics::PipelineHandle pipeline;
    uint8 root[UpscalerMaxRootBytes] = {};
    uint32 rootBytes = 0;
    ComputeGroupCount groups;
    const char* what = "";
    uint32* failures = nullptr;
};

} // namespace

Result<void> UpscalerComputePass::Open(Allocator& allocator, ShaderSet& set,
                                       const UpscalerComputePassInfo& info,
                                       const shader::ShaderParameterLayout* constants,
                                       bool& missingLogged) noexcept {
    Reset();
    if (info.type == nullptr || info.layout == nullptr || info.name == nullptr ||
        info.rootBytes > UpscalerMaxRootBytes) {
        Log::Error(LogRenderer, "Renderer {Pass} pass description is incomplete", info.what);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto entry = set.FindEntry(info.type->hash, shader::NoVertexInputType, info.permutation);
    if (!entry) {
        if (!missingLogged) {
            missingLogged = true;
            Log::Error(LogRenderer,
                       "Renderer {Pass} shader {Type} (permutation {Permutation}) is not in the "
                       "engine shader library ({Error}); cook the engine shaders for this format",
                       info.what, info.type->name, info.permutation, ErrorCodeName(entry.Error()));
        }

        return Result<void>::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* layout = set.BindingLayout(entry.Value());
    if (layout == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (layout->rootConstantBytes > info.rootBytes) {
        Log::Error(LogRenderer,
                   "Renderer {Pass} root constants are {Bytes} bytes but the host has {Expected}",
                   info.what, layout->rootConstantBytes, info.rootBytes);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const shader::ShaderBindingLayout* stages[] = {layout};
    const char* reason = nullptr;
    const bool hasConstants = constants != nullptr && DeclaresConstants(*layout, *constants);
    ShaderBindingMap constantMap;
    if (hasConstants) {
        auto map = ShaderBindingMap::Build(*constants, stages, &reason);
        if (!map) {
            Log::Error(LogRenderer, "Renderer {Pass} constant map failed: {Reason}", info.what,
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(map.Error());
        }

        constantMap = map.Value();
    }

    auto resourceMap =
        ShaderResourceMap::Build(allocator, *info.layout, stages, info.bindings, &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer {Pass} resource map failed: {Reason}", info.what,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    info_ = info;
    set_ = &set;
    entry_ = entry.Value();
    rootConstantBytes_ = layout->rootConstantBytes != 0 ? info.rootBytes : 0;
    hasConstants_ = hasConstants;
    constantMap_ = constantMap;
    resourceMap_ = Move(owned.Value());
    return Result<void>::Success();
}

void UpscalerComputePass::Reset() noexcept {
    resourceMap_ = UniquePtr<ShaderResourceMap>();
    constantMap_ = ShaderBindingMap{};
    hasConstants_ = false;
    rootConstantBytes_ = 0;
    entry_ = 0;
    set_ = nullptr;
    info_ = UpscalerComputePassInfo{};
}

Result<void> UpscalerComputePass::Add(RenderGraph& graph, PipelineCache& cache,
                                      GraphConstantBuffer constants, Span<const uint8> root,
                                      const void* parameters,
                                      ComputeGroupCount groups) const noexcept {
    if (!IsOpen() || (rootConstantBytes_ != 0 && root.Size() != rootConstantBytes_)) {
        Log::Error(LogRenderer,
                   "Renderer {Pass} pass is not open or its root constants are {Bytes} "
                   "bytes instead of {Expected}",
                   info_.what, root.Size(), rootConstantBytes_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = set_;
    request.computeEntry = entry_;
    request.state.drawConstantBytes = rootConstantBytes_;
    request.state.bindings = info_.bindings;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer {Pass} pipeline could not be created: {Error}",
                   info_.what, ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute, *info_.layout,
                                                  parameters, resourceMap_.Get());
        !collected) {
        return collected;
    }

    UpscalerPassRecord record;
    record.resourceMap = resourceMap_.Get();
    record.parameters = parameters;
    record.constantMap = hasConstants_ ? &constantMap_ : nullptr;
    record.constants = constants;
    record.pipeline = pipeline.Value();
    record.rootBytes = rootConstantBytes_;
    if (rootConstantBytes_ != 0) {
        platform::MemoryCopy(record.root, root.Data(), rootConstantBytes_);
    }

    record.groups = groups;
    record.what = info_.what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        *info_.name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(record.pipeline);
            const char* failed = nullptr;
            if (!context.SetParameters(*record.resourceMap, record.parameters)) {
                failed = "resources";
            } else if (record.constantMap != nullptr &&
                       !context.SetConstants(*record.constantMap, record.constants)) {
                failed = "constants";
            } else if (record.rootBytes != 0 && !commands.SetDrawConstants(Span<const uint8>(
                                                    record.root, record.rootBytes))) {
                failed = "root constants";
            }

            if (failed != nullptr) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 출력은 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer {Pass} could not bind its {What}; the pass does nothing",
                               record.what, failed);
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

graphics::SamplerDesc UpscalerLinearClampSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<GraphTexture> CreateUpscalerTexture(RenderGraph& graph, uint32 width, uint32 height,
                                           graphics::PixelFormat format, const char* name,
                                           uint32 mipLevels) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    desc.mipLevels = mipLevels;
    desc.sampler = UpscalerLinearClampSampler();
    return graph.CreateTexture(desc, name);
}

Result<GraphTexture> CreateUpscalerConstantTexture(RenderGraph& graph, uint32 width,
                                                   graphics::PixelFormat format,
                                                   Span<const uint8> pixels,
                                                   const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = 1;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    desc.sampler = UpscalerLinearClampSampler();
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, pixels); !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphTextureView> UpscalerWriteView(RenderGraph& graph, GraphTexture texture,
                                           uint32 mip) noexcept {
    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    desc.firstMip = mip;
    desc.mipCount = 1;
    return graph.CreateTextureView(texture, desc);
}

Result<void> AddUpscalerClear(RenderGraph& graph, UpscalerClearList& list, GraphTexture texture,
                              uint32 width, uint32 height, const ClearValue& value,
                              uint32 mip) noexcept {
    if (list.count >= UpscalerMaxClears) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto view = UpscalerWriteView(graph, texture, mip);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    UpscalerClear& clear = list.clears[list.count++];
    clear.view = view.Value();
    clear.value = value;
    clear.region.width = math::Max(width >> mip, 1u);
    clear.region.height = math::Max(height >> mip, 1u);
    return Result<void>::Success();
}

Result<void> AddUpscalerClearPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  TraceScopeName& name, const char* what,
                                  UpscalerClearList* list) noexcept {
    if (list->count == 0) {
        return Result<void>::Success();
    }

    GraphPassAccesses accesses(graph);
    for (uint32 index = 0; index < list->count; ++index) {
        accesses.TextureView(list->clears[index].view, graphics::ResourceAccess::UavCompute);
    }

    ShaderSet* set = &shaders;
    PipelineCache* pipelines = &cache;
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [set, pipelines, what, list](GraphPassContext& pass) noexcept {
            for (uint32 index = 0; index < list->count; ++index) {
                const UpscalerClear& clear = list->clears[index];
                auto cleared =
                    ClearWritableTexture(pass.Device(), pass.Commands(), *set, *pipelines,
                                         pass.View(clear.view), clear.value, clear.region);
                if (!cleared && platform::AtomicFetchAdd(&list->failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer {Pass} could not clear its history or work textures "
                               "({Error}); this frame's output is undefined",
                               what, ErrorCodeName(cleared.Error()));
                }
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
