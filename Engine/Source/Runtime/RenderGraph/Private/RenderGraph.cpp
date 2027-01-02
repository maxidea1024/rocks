#include "RenderGraphInternal.h"

#include <Graphics/EmptyPass.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderLane.h>
#include <TraceCapture/TraceCpuScope.h>

namespace rocks::render {

using graphics::ResourceAccess;
using namespace detail;

namespace {

// 그래프 일련번호다(다른 그래프 handle 검사). 0은 쓰지 않는다.
uint32 NextGraphSerial() noexcept {
    static uint32 counter = 0;
    uint32 serial = platform::AtomicFetchAdd(&counter, 1u) + 1u;
    if (serial == 0) {
        serial = platform::AtomicFetchAdd(&counter, 1u) + 1u;
    }

    return serial;
}

// 그래프 수명 arena는 필수다(없으면 그래프를 만들 수 없는 호출자 오류다).
FrameArena& RequireArena(const RenderGraphDesc& desc) noexcept {
    if (desc.arena == nullptr) {
        platform::Fatal("RenderGraphDesc::arena is null");
    }

    return *desc.arena;
}

// 최대 mip 수다(장치 텍스처 한계와 같다, 2^15 크기까지).
constexpr uint32 MaxGraphTextureMips = 16;
// 그래프 텍스처 slice 수 상한이다(장치 한도 textureArrayLayers의 D3D 최소값 2048).
constexpr uint32 MaxGraphTextureSlices = 2048;

} // namespace

uint32 detail::SubresourceIndex(const ResourceRecord& resource, uint32 mip, uint32 slice) noexcept {
    return slice * resource.mipLevels + mip;
}

namespace {

// 접근 이름을 담을 임시 버퍼 크기다.
constexpr usize AccessNameBytes = 160;

const char* PassKindName(GraphPassKind kind) noexcept {
    switch (kind) {
    case GraphPassKind::Raster:
        return "raster";
    case GraphPassKind::Compute:
        return "compute";
    case GraphPassKind::AsyncCompute:
        return "async compute";
    case GraphPassKind::Copy:
        return "copy";
    }

    return "unknown";
}

// 가속 구조 view의 접근이다. 빌드 pass도 결과를 view로 받는다(TopLevelBuild::destination).
constexpr ResourceAccess StructureAccessMask =
    ResourceAccess::AccelerationStructureRead | ResourceAccess::AccelerationStructureWrite;

// pass 종류가 허용하지 않는 접근 비트다(GraphPassKind 주석). 렌더 타깃·깊이 attachment와 resolve
// 대상은 렌더 타깃 binding으로만 선언한다.
ResourceAccess ForbiddenAccess(GraphPassKind kind) noexcept {
    const ResourceAccess attachments = ResourceAccess::RenderTarget | graphics::DepthAccessMask |
                                       ResourceAccess::Present | ResourceAccess::ResolveDestination;
    switch (kind) {
    case GraphPassKind::Raster:
        return attachments | graphics::UavAccessMask | ResourceAccess::SrvCompute |
               ResourceAccess::CopySource | ResourceAccess::CopyDestination |
               ResourceAccess::AccelerationStructureWrite;
    case GraphPassKind::Compute:
    case GraphPassKind::AsyncCompute:
        return attachments | ResourceAccess::VertexOrIndex | ResourceAccess::SrvGraphics |
               ResourceAccess::UavGraphics | ResourceAccess::CopySource |
               ResourceAccess::CopyDestination;
    case GraphPassKind::Copy:
        return ~(ResourceAccess::CopySource | ResourceAccess::CopyDestination);
    }

    return ResourceAccess::Unknown;
}

// import한 텍스처의 차원이다. 깊이를 받았으면 3D이고, 그 밖은 slice 수만 아는 2D로 본다.
graphics::TextureDimension ImportedDimension(const ResourceRecord& resource) noexcept {
    return resource.textureDesc.depth > 1 ? graphics::TextureDimension::Texture3D
                                          : graphics::TextureDimension::Texture2D;
}

GraphAccessFlags CombineFlags(GraphAccessFlags left, GraphAccessFlags right) noexcept {
    // 생략 표시는 두 선언이 모두 가질 때만 남는다(하나라도 순서가 필요하면 barrier).
    return left == GraphAccessFlags::NoUavBarrier && right == GraphAccessFlags::NoUavBarrier
               ? GraphAccessFlags::NoUavBarrier
               : GraphAccessFlags::None;
}

} // namespace

namespace detail {

void PublishGraphError(GraphState& state, usize length) noexcept {
    state.messageLength = length;
    state.message[length] = '\0';
    Log::Warning(LogRenderGraph, "Render graph: {Message}", StringView(state.message, length));
}

} // namespace detail

// --- GraphPassAccesses ---

GraphPassAccesses::GraphPassAccesses(RenderGraph& graph) noexcept : arena_(graph.Arena()) {
}

void GraphPassAccesses::Push(const GraphResourceAccess& access) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (size_ == capacity_) {
        const usize capacity = capacity_ == 0 ? 8 : capacity_ * 2;
        auto memory = arena_.TryAllocate(capacity * sizeof(GraphResourceAccess),
                                         alignof(GraphResourceAccess));
        if (!memory) {
            error_ = memory.Error();
            return;
        }

        auto* replacement = static_cast<GraphResourceAccess*>(memory.Value());
        if (size_ != 0) {
            platform::MemoryCopy(replacement, data_, size_ * sizeof(GraphResourceAccess));
        }

        data_ = replacement;
        capacity_ = capacity;
    }

    platform::MemoryCopy(data_ + size_, &access, sizeof(GraphResourceAccess));
    ++size_;
}

GraphPassAccesses& GraphPassAccesses::Texture(GraphTexture texture, ResourceAccess access,
                                              const graphics::SubresourceRange& range,
                                              GraphAccessFlags flags) noexcept {
    GraphResourceAccess entry;
    entry.kind = GraphResourceKind::Texture;
    entry.resource = texture.index;
    entry.graph = texture.graph;
    entry.range = range;
    entry.access = access;
    entry.flags = flags;
    Push(entry);
    return *this;
}

GraphPassAccesses& GraphPassAccesses::TextureView(GraphTextureView view, ResourceAccess access,
                                                  GraphAccessFlags flags) noexcept {
    GraphResourceAccess entry;
    entry.kind = GraphResourceKind::Texture;
    entry.graph = view.graph;
    entry.access = access;
    entry.flags = flags;
    entry.view = view.index;
    Push(entry);
    return *this;
}

GraphPassAccesses& GraphPassAccesses::BufferView(GraphBufferView view, ResourceAccess access,
                                                 GraphAccessFlags flags) noexcept {
    GraphResourceAccess entry;
    entry.kind = GraphResourceKind::Buffer;
    entry.graph = view.graph;
    entry.access = access;
    entry.flags = flags;
    entry.view = view.index;
    Push(entry);
    return *this;
}

GraphPassAccesses& GraphPassAccesses::Buffer(GraphBuffer buffer, ResourceAccess access,
                                             GraphAccessFlags flags) noexcept {
    GraphResourceAccess entry;
    entry.kind = GraphResourceKind::Buffer;
    entry.resource = buffer.index;
    entry.graph = buffer.graph;
    entry.access = access;
    entry.flags = flags;
    Push(entry);
    return *this;
}

GraphPassAccesses& GraphPassAccesses::RenderTarget(GraphTexture texture, GraphLoadAction load,
                                                   const graphics::ClearColor& clear) noexcept {
    GraphColorTarget color;
    color.texture = texture;
    color.load = load;
    color.clear = clear;
    return ColorTarget(color);
}

GraphPassAccesses& GraphPassAccesses::ColorTarget(const GraphColorTarget& target) noexcept {
    if (target_.kind == GraphTargetKind::SwapChain) {
        target_ = {};
    }

    target_.kind = GraphTargetKind::Texture;
    // 넘친 색 attachment는 담지 않고 개수만 MaxColorTargets + 1로 남긴다(AddPass가 검증 오류로
    // 거부한다).
    if (target_.colorCount >= graphics::MaxColorTargets) {
        target_.colorCount = graphics::MaxColorTargets + 1;
        return *this;
    }

    target_.colors[target_.colorCount++] = target;
    return *this;
}

GraphPassAccesses& GraphPassAccesses::DepthTarget(const GraphDepthTarget& target) noexcept {
    if (target_.kind == GraphTargetKind::SwapChain) {
        target_ = {};
    }

    target_.kind = GraphTargetKind::Texture;
    target_.depth = target;
    target_.hasDepth = true;
    return *this;
}

GraphPassAccesses& GraphPassAccesses::EmptyTarget(const graphics::PassExtent& extent) noexcept {
    if (target_.kind == GraphTargetKind::SwapChain) {
        target_ = {};
    }

    target_.kind = GraphTargetKind::Texture;
    target_.emptyExtent = extent;
    return *this;
}

GraphPassAccesses&
GraphPassAccesses::SwapChainTarget(graphics::SwapChainHandle swapChain, GraphLoadAction load,
                                   const graphics::ClearColor& clear,
                                   graphics::SwapChainEncoding encoding) noexcept {
    target_ = {};
    target_.kind = GraphTargetKind::SwapChain;
    target_.swapChain = swapChain;
    target_.load = load;
    target_.clear = clear;
    target_.encoding = encoding;
    return *this;
}

// --- GraphPassContext ---

graphics::Device& GraphPassContext::Device() const noexcept {
    return *graph_.state_->device;
}

graphics::TextureHandle GraphPassContext::Texture(GraphTexture texture) const noexcept {
    const GraphState& state = *graph_.state_;
    if (texture.graph != state.serial || texture.index >= state.resources.Size() ||
        state.resources[texture.index].kind != GraphResourceKind::Texture) {
        return {};
    }

    return state.passes[pass_].declaredResources.Contains(texture.index)
               ? graphics::TextureHandle{state.resources[texture.index].device}
               : graphics::TextureHandle{};
}

namespace {

// pass가 선언한 view의 기록이다(선언하지 않았거나 다른 그래프·다른 종류 handle이면 null).
const ViewRecord* FindPassView(const GraphState& state, uint32 pass, uint32 index, uint32 graph,
                               GraphResourceKind kind) noexcept {
    if (graph != state.serial || index >= state.views.Size() || state.views[index].kind != kind) {
        return nullptr;
    }

    return state.passes[pass].declaredViews.Contains(index) ? &state.views[index] : nullptr;
}

} // namespace

graphics::TextureHandle GraphPassContext::View(GraphTextureView view) const noexcept {
    const ViewRecord* record =
        FindPassView(*graph_.state_, pass_, view.index, view.graph, GraphResourceKind::Texture);
    return record != nullptr ? graphics::TextureHandle{record->device} : graphics::TextureHandle{};
}

graphics::BufferViewHandle GraphPassContext::View(GraphBufferView view) const noexcept {
    const ViewRecord* record =
        FindPassView(*graph_.state_, pass_, view.index, view.graph, GraphResourceKind::Buffer);
    return record != nullptr ? graphics::BufferViewHandle{record->device}
                             : graphics::BufferViewHandle{};
}

uint32 GraphPassContext::ViewBaseMip(GraphTextureView view) const noexcept {
    const GraphState& state = *graph_.state_;
    const ViewRecord* record =
        FindPassView(state, pass_, view.index, view.graph, GraphResourceKind::Texture);
    if (record == nullptr) {
        return 0;
    }

    // 개수 0(끝까지)을 푼 첫 mip을 기준으로 한다.
    graphics::TextureViewDesc desc = record->desc;
    desc.firstMip = record->range.firstMip;
    return graphics::TextureViewBaseMip(state.device->Caps().features, desc);
}

graphics::BufferHandle GraphPassContext::Buffer(GraphBuffer buffer) const noexcept {
    const GraphState& state = *graph_.state_;
    if (buffer.graph != state.serial || buffer.index >= state.resources.Size() ||
        state.resources[buffer.index].kind != GraphResourceKind::Buffer) {
        return {};
    }

    return state.passes[pass_].declaredResources.Contains(buffer.index)
               ? graphics::BufferHandle{state.resources[buffer.index].device}
               : graphics::BufferHandle{};
}

// --- RenderGraph ---

RenderGraphDesc MakeRenderGraphDesc(RenderFrameContext& frame, GraphResourcePool& pool,
                                    GpuTrace* trace, GraphMode mode) noexcept {
    RenderGraphDesc desc;
    desc.device = &frame.Device();
    desc.handles = &frame.Handles();
    desc.pool = &pool;
    desc.arena = &frame.Arena();
    desc.trace = trace;
    desc.frame = frame.FrameNumber();
    desc.mode = mode;
    desc.transientAliasing = pool.Config().transientAliasing;
    return desc;
}

RenderGraph::RenderGraph(const RenderGraphDesc& desc) noexcept : arena_(RequireArena(desc)) {
    if (desc.device == nullptr || desc.handles == nullptr || desc.pool == nullptr) {
        return;
    }

    auto state = arena_.TryNew<GraphState>();
    if (!state) {
        return;
    }

    state_ = state.Value();
    state_->device = desc.device;
    state_->handles = desc.handles;
    state_->pool = desc.pool;
    state_->trace = desc.trace;
    state_->computeTrace = desc.computeTrace;
    state_->frame = desc.frame;
    state_->mode = desc.mode;
    state_->splitEnabled = desc.splitTransitions && desc.mode == GraphMode::Deferred;
    state_->scheduler = desc.scheduler;
    state_->scratch = desc.scratch;
    state_->parallelRecording = desc.parallelRecording && desc.mode == GraphMode::Deferred &&
                                desc.scheduler != nullptr && desc.scratch != nullptr;
    // async compute(RG4): 즉시 실행 모드는 늘 끈다(UE와 같다). Auto는 장치의 효율 판단을, Always는
    // compute queue가 있는지만 본다. render pass 병합(GX13 뒤)을 넣으면 그때도 끈다(병합 구간 안에
    // fork·join 전이를 둘 수 없다).
    const graphics::DeviceFeatures& features = desc.device->Caps().features;
    const bool allowed =
        desc.asyncCompute == GraphAsyncCompute::Always
            ? features.asyncCompute
            : desc.asyncCompute == GraphAsyncCompute::Auto && features.efficientAsyncCompute;
    state_->asyncEnabled = allowed && desc.mode == GraphMode::Deferred;
    // transient aliasing(RG5): 즉시 실행 모드는 앞을 내다볼 수 없어 늘 끈다(UE와 같다).
    state_->transientEnabled =
        desc.transientAliasing && features.transientHeaps && desc.mode == GraphMode::Deferred;
    state_->asyncComputeAliasing = desc.asyncComputeAliasing;
    state_->serial = NextGraphSerial();
}

RenderGraph::~RenderGraph() noexcept {
    // 공유 값은 그래프 자원 정리 전에, 렌더 lane에서 만든 역순으로 소멸한다.
    sharedData_.DestroyAll();
    if (state_ == nullptr) {
        return;
    }

    // 실행하지 않은 그래프도 열린 기록·풀 자원·lease·export handle을 정리한다.
    if (!state_->executed) {
        state_->executed = true;
        auto finished = FinishGraph(arena_, *state_, false);
        (void)finished;
    }

    // pass 실행기(람다 캡처)는 렌더 lane에서 부순다(arena Reset은 게임 lane에서 일어난다).
    for (PassRecord& pass : state_->passes) {
        if (pass.executor != nullptr) {
            pass.executor->Destroy();
            pass.executor = nullptr;
        }
    }
}

Result<GraphTexture> RenderGraph::CreateTexture(const graphics::TextureDesc& desc,
                                                const char* name) noexcept {
    if (state_ == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    GraphState& state = *state_;
    if (state.executed) {
        return Result<GraphTexture>::Failure(ErrorCode::Busy);
    }

    // GPU가 채우는 그래프 텍스처(렌더 타깃·깊이·Storage)는 번호표 안의 비압축 형식이어야 한다(블록
    // 압축 형식은 렌더 타깃·UAV가 될 수 없다, PixelFormatInfo). Sampled 그래프 텍스처는 내용을
    // 업로드로만 받고(UploadTexture) CopyDestination은 복사로만 받으므로 압축 형식도 된다. 장치가
    // 그 형식·차원·표본 수를 지원하는지는 풀 할당 때 장치 생성이 판단한다(Unsupported).
    const graphics::PixelFormatInfo& format = graphics::GetPixelFormatInfo(desc.format);
    const bool sampled = desc.usage == graphics::TextureUsage::Sampled;
    const bool copied = desc.usage == graphics::TextureUsage::CopyDestination;
    // 차원·mip·표본 수 모양은 장치 규칙(ValidateTextureDesc)과 같다(RG1 남은 것 A부: 2D 밖 렌더
    // 타깃·mip 사슬·깊이·Storage·MSAA).
    const bool shaped = graphics::ValidateTextureDesc(desc).IsOk();
    if (desc.width == 0 || desc.height == 0 || desc.mipLevels == 0 ||
        desc.mipLevels > MaxGraphTextureMips || !shaped ||
        !graphics::IsValidPixelFormat(desc.format) ||
        (!sampled && !copied && format.compression != graphics::PixelCompression::None) ||
        // 업로드 자리(초기 데이터 byte)가 uint64·usize를 넘치는 Sampled desc는 받지 않는다.
        (sampled && (graphics::TextureDataBytes(desc) == 0 ||
                     graphics::TextureDataBytes(desc) > NumericLimits<usize>::Max())) ||
        graphics::TextureSliceCount(desc) > MaxGraphTextureSlices) {
        return Result<GraphTexture>::Failure(RecordGraphError(
            state, ErrorCode::InvalidArgument, true,
            "texture '{}' has an invalid description (graph textures are uncompressed render "
            "targets, depth stencils or storage textures, or textures filled by uploads or "
            "copies, format {})",
            name != nullptr ? name : "", graphics::PixelFormatName(desc.format)));
    }

    ResourceRecord record;
    record.kind = GraphResourceKind::Texture;
    record.name = name != nullptr ? name : "";
    record.textureDesc = desc;
    record.mipLevels = desc.mipLevels;
    record.slices = graphics::TextureSliceCount(desc);
    record.subresources = record.mipLevels * record.slices;
    record.firstTrack = static_cast<uint32>(state.tracks.Size());
    for (uint32 index = 0; index < record.subresources; ++index) {
        auto pushed = state.tracks.TryPushBack(arena_, SubresourceTrack{});
        if (!pushed) {
            return Result<GraphTexture>::Failure(pushed.Error());
        }
    }

    auto pushed = state.resources.TryPushBack(arena_, record);
    if (!pushed) {
        return Result<GraphTexture>::Failure(pushed.Error());
    }

    return Result<GraphTexture>::Success(
        GraphTexture{static_cast<uint32>(state.resources.Size() - 1), state.serial});
}

namespace {

void PushScopeRecord(FrameArena& arena, detail::GraphState* state, TraceScopeName& name,
                     uint32 index, bool hasIndex) noexcept {
    if (state == nullptr || state->executed) {
        return;
    }

    ScopeRecord record;
    record.name = &name;
    record.parent = state->currentScope;
    record.index = index;
    record.hasIndex = hasIndex;
    auto pushed = state->scopes.TryPushBack(arena, record);
    if (!pushed) {
        RecordGraphError(*state, pushed.Error(), false, "graph scope '{}' could not be recorded",
                         StringView(name.Name()));
        return;
    }

    state->currentScope = static_cast<uint32>(state->scopes.Size() - 1);
}

} // namespace

void RenderGraph::PushScope(TraceScopeName& name) noexcept {
    PushScopeRecord(arena_, state_, name, 0, false);
}

void RenderGraph::PushScope(TraceScopeName& name, uint32 index) noexcept {
    PushScopeRecord(arena_, state_, name, index, true);
}

void RenderGraph::PopScope() noexcept {
    if (state_ == nullptr || state_->executed) {
        return;
    }

    GraphState& state = *state_;
    if (state.currentScope == GraphIndexNone) {
        RecordGraphError(state, ErrorCode::InvalidArgument, true,
                         "PopScope has no matching PushScope");
        return;
    }

    state.currentScope = state.scopes[state.currentScope].parent;
}

Result<GraphTextureView>
RenderGraph::CreateTextureView(GraphTexture texture,
                               const graphics::TextureViewDesc& desc) noexcept {
    if (state_ == nullptr) {
        return Result<GraphTextureView>::Failure(ErrorCode::OutOfMemory);
    }

    GraphState& state = *state_;
    if (state.executed) {
        return Result<GraphTextureView>::Failure(ErrorCode::Busy);
    }

    if (texture.graph != state.serial || texture.index >= state.resources.Size() ||
        state.resources[texture.index].kind != GraphResourceKind::Texture) {
        return Result<GraphTextureView>::Failure(
            RecordGraphError(state, ErrorCode::InvalidArgument, true,
                             "a texture view refers to a texture from another graph"));
    }

    // 범위·쓰기 view 규칙은 장치 규칙(ResolveTextureViewRange)과 같다. import 텍스처는 차원·용도·
    // 형식을 모르므로 2D(배열)로 범위만 보고 나머지는 장치 view 생성이 확인한다.
    const ResourceRecord& resource = state.resources[texture.index];
    graphics::TextureDimension dimension = resource.textureDesc.dimension;
    graphics::TextureUsage usage = resource.textureDesc.usage;
    bool formatMatches = true;
    if (resource.imported) {
        dimension = resource.slices > 1 ? graphics::TextureDimension::Texture2DArray
                                        : ImportedDimension(resource);
        usage = desc.access == graphics::ViewAccess::ReadWrite ? graphics::TextureUsage::Storage
                                                               : graphics::TextureUsage::Sampled;
    } else {
        formatMatches =
            graphics::ResolveTextureViewFormat(resource.textureDesc.format, desc).IsOk();
    }

    graphics::TextureSubresources shape;
    shape.mipLevels = resource.mipLevels;
    shape.slices = resource.slices;
    auto range = graphics::ResolveTextureViewRange(dimension, usage, shape, desc);
    if (!range || !formatMatches) {
        return Result<GraphTextureView>::Failure(RecordGraphError(
            state, ErrorCode::InvalidArgument, true,
            "texture view of '{}' is invalid (mips {}+{}, slices {}+{}, {} access)", resource.name,
            desc.firstMip, desc.mipCount, desc.firstSlice, desc.sliceCount,
            desc.access == graphics::ViewAccess::ReadWrite ? "read-write" : "read"));
    }

    ViewRecord view;
    view.kind = GraphResourceKind::Texture;
    view.resource = texture.index;
    view.desc = desc;
    view.range = range.Value();
    auto pushed = state.views.TryPushBack(arena_, view);
    if (!pushed) {
        return Result<GraphTextureView>::Failure(pushed.Error());
    }

    GraphTextureView handle;
    handle.index = static_cast<uint32>(state.views.Size() - 1);
    handle.graph = state.serial;
    return Result<GraphTextureView>::Success(handle);
}

Result<GraphBuffer> RenderGraph::CreateBuffer(const graphics::BufferDesc& desc,
                                              const char* name) noexcept {
    if (state_ == nullptr) {
        return Result<GraphBuffer>::Failure(ErrorCode::OutOfMemory);
    }

    GraphState& state = *state_;
    if (state.executed) {
        return Result<GraphBuffer>::Failure(ErrorCode::Busy);
    }

    if (desc.size == 0) {
        return Result<GraphBuffer>::Failure(RecordGraphError(state, ErrorCode::InvalidArgument,
                                                             true, "buffer '{}' has size 0",
                                                             name != nullptr ? name : ""));
    }

    ResourceRecord record;
    record.kind = GraphResourceKind::Buffer;
    record.name = name != nullptr ? name : "";
    record.bufferDesc = desc;
    record.subresources = 1;
    record.firstTrack = static_cast<uint32>(state.tracks.Size());
    auto track = state.tracks.TryPushBack(arena_, SubresourceTrack{});
    if (!track) {
        return Result<GraphBuffer>::Failure(track.Error());
    }

    auto pushed = state.resources.TryPushBack(arena_, record);
    if (!pushed) {
        return Result<GraphBuffer>::Failure(pushed.Error());
    }

    return Result<GraphBuffer>::Success(
        GraphBuffer{static_cast<uint32>(state.resources.Size() - 1), state.serial});
}

namespace {

// import한 3D 텍스처의 깊이를 적는다(그 밖의 차원은 slice 수로 안다).
void SetImportDepth(ResourceRecord& record, uint32 depth) noexcept {
    if (depth > 1) {
        record.textureDesc.dimension = graphics::TextureDimension::Texture3D;
        record.textureDesc.depth = depth;
    }
}

// 이미 들인 handle의 import다. 같은 자원이므로 앞의 것을 돌려준다.
Result<uint32> ReuseImport(GraphState& state, ResourceRecord& known, uint32 index,
                           const char* label, const GraphImportOptions& options) noexcept {
    if (known.kind == GraphResourceKind::Texture) {
        const uint32 knownDepth = known.textureDesc.depth;
        // 장치의 mip 수를 쓰는 import는 선언한 수가 옛 값일 수 있어 견주지 않는다.
        const bool sameMips = options.mipLevelsFromDevice || known.mipLevels == options.mipLevels;
        if (!sameMips || known.slices != options.slices ||
            (knownDepth > 1 && options.depth > 1 && knownDepth != options.depth)) {
            return Result<uint32>::Failure(RecordGraphError(
                state, ErrorCode::InvalidArgument, true,
                "texture '{}' import declares {} mips x {} slices x {} deep but the graph already "
                "imported it as '{}' with {} x {} x {}",
                label, options.mipLevels, options.slices, options.depth, known.name,
                known.mipLevels, known.slices, knownDepth));
        }

        SetImportDepth(known, options.depth);
    }

    if (options.finalAccess != ResourceAccess::Unknown) {
        known.finalAccess = options.finalAccess;
    }

    return Result<uint32>::Success(index);
}

// import 설정을 본다.
Result<void> CheckImportOptions(GraphState& state, GraphResourceKind kind, const char* label,
                                const GraphImportOptions& options) noexcept {
    if (state.executed) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const bool texture = kind == GraphResourceKind::Texture;
    if (texture && (options.depth == 0 || (options.depth > 1 && options.slices > 1) ||
                    options.mipLevels == 0 || options.mipLevels > MaxGraphTextureMips ||
                    options.slices == 0 || options.slices > MaxGraphTextureSlices)) {
        return Result<void>::Failure(
            RecordGraphError(state, ErrorCode::InvalidArgument, true,
                             "texture '{}' import has {} mip levels, {} slices and depth {}", label,
                             options.mipLevels, options.slices, options.depth));
    }

    if ((options.initialAccess != ResourceAccess::Unknown &&
         !graphics::CanCombineAccess(options.initialAccess)) ||
        (options.finalAccess != ResourceAccess::Unknown &&
         !graphics::CanCombineAccess(options.finalAccess))) {
        return Result<void>::Failure(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                                      "'{}' import has an invalid access state",
                                                      label));
    }

    return Result<void>::Success();
}

// 장치 자원을 그래프 자원으로 적는다. 성공하면 자원 번호다. lease는 부르는 쪽이 놓는다(실패할 때).
Result<uint32> AddImportedResource(FrameArena& arena, GraphState& state, GraphResourceKind kind,
                                   SlotHandle device, const char* label,
                                   const GraphImportOptions& options, RenderHandle handle,
                                   const RenderResourceLease& lease) noexcept {
    const bool texture = kind == GraphResourceKind::Texture;
    ResourceRecord record;
    record.kind = kind;
    record.name = label;
    record.imported = true;
    record.produced = true;
    record.allocated = true;
    record.handle = handle;
    record.lease = lease;
    record.device = device;
    record.initialAccess = options.initialAccess;
    record.finalAccess = options.finalAccess;
    // 장치가 텍스처 구성을 알려 주면 선언과 대조한다(다르면 전이가 일부 subresource를 빠뜨리거나
    // 장치 범위 밖이 된다). 장치가 지원하지 않으면(Unsupported) 선언을 믿는다.
    uint32 mipLevels = options.mipLevels;
    if (texture && state.device != nullptr) {
        auto shape = state.device->GetTextureSubresources(graphics::TextureHandle{device});
        if (shape && options.mipLevelsFromDevice &&
            shape.Value().mipLevels <= MaxGraphTextureMips) {
            mipLevels = shape.Value().mipLevels;
        }

        if (shape &&
            (shape.Value().mipLevels != mipLevels || shape.Value().slices != options.slices)) {
            return Result<uint32>::Failure(RecordGraphError(
                state, ErrorCode::InvalidArgument, true,
                "texture '{}' import declares {} mips x {} slices but the device texture has {} x "
                "{}",
                label, mipLevels, options.slices, shape.Value().mipLevels, shape.Value().slices));
        }
    }

    record.mipLevels = texture ? mipLevels : 1u;
    record.slices = texture ? options.slices : 1u;
    if (texture) {
        SetImportDepth(record, options.depth);
    }

    record.subresources = record.mipLevels * record.slices;
    record.firstTrack = static_cast<uint32>(state.tracks.Size());
    SubresourceTrack initial;
    initial.access = options.initialAccess;
    for (uint32 index = 0; index < record.subresources; ++index) {
        auto pushed = state.tracks.TryPushBack(arena, initial);
        if (!pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    auto pushed = state.resources.TryPushBack(arena, record);
    if (!pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(state.resources.Size() - 1));
}

// 렌더 handle import의 공용 경로다. 성공하면 자원 번호다.
Result<uint32> ImportResource(FrameArena& arena, GraphState& state, GraphResourceKind kind,
                              RenderHandle handle, const char* name,
                              const GraphImportOptions& options) noexcept {
    const char* label = name != nullptr ? name : "";
    if (auto valid = CheckImportOptions(state, kind, label, options); !valid) {
        return Result<uint32>::Failure(valid.Error());
    }

    // 장치 텍스처 import는 렌더 handle이 비어 있으므로 빈 handle과 같다고 보지 않는다.
    for (usize index = 0; index < state.resources.Size() && !handle.IsNull(); ++index) {
        ResourceRecord& known = state.resources[index];
        if (known.imported && known.kind == kind && known.handle == handle) {
            return ReuseImport(state, known, static_cast<uint32>(index), label, options);
        }
    }

    auto lease = state.handles->AcquireLease(handle, kind == GraphResourceKind::Texture
                                                         ? RenderResourceKind::Texture
                                                         : RenderResourceKind::Buffer);
    if (!lease) {
        const char* reason = lease.Error() == ErrorCode::StaleHandle
                                 ? "the render handle is retired or unknown"
                             : lease.Error() == ErrorCode::NotFound
                                 ? "the render handle has no device resource yet"
                                 : "the render handle is of another resource kind";
        return Result<uint32>::Failure(RecordGraphError(
            state, lease.Error(), true, "'{}' cannot be imported: {}", label, reason));
    }

    auto added = AddImportedResource(arena, state, kind, lease.Value().device, label, options,
                                     handle, lease.Value());
    if (!added) {
        state.handles->ReleaseLease(lease.Value());
    }

    return added;
}

// export 공용 경로다.
Result<RenderHandle> ExportResource(GraphState& state, GraphResourceKind kind, uint32 index,
                                    uint32 graph, ResourceAccess finalAccess) noexcept {
    if (state.executed) {
        return Result<RenderHandle>::Failure(ErrorCode::Busy);
    }

    if (graph != state.serial || index >= state.resources.Size() ||
        state.resources[index].kind != kind) {
        return Result<RenderHandle>::Failure(RecordGraphError(
            state, ErrorCode::InvalidArgument, true, "export of a resource from another graph"));
    }

    ResourceRecord& record = state.resources[index];
    if (record.imported && record.handle.IsNull()) {
        return Result<RenderHandle>::Failure(RecordGraphError(
            state, ErrorCode::InvalidArgument, true,
            "'{}' is a device texture without a render handle and cannot be exported (set "
            "GraphImportOptions::finalAccess instead)",
            record.name));
    }

    if (record.exported) {
        return Result<RenderHandle>::Failure(RecordGraphError(
            state, ErrorCode::InvalidArgument, true, "'{}' is exported twice", record.name));
    }

    if (finalAccess == ResourceAccess::Unknown || !graphics::CanCombineAccess(finalAccess)) {
        return Result<RenderHandle>::Failure(
            RecordGraphError(state, ErrorCode::InvalidArgument, true,
                             "'{}' export has an invalid final access state", record.name));
    }

    if (!record.imported && kind == GraphResourceKind::Buffer &&
        !graphics::IsBufferAccessAllowed(record.bufferDesc.usage, finalAccess)) {
        return Result<RenderHandle>::Failure(RecordGraphError(
            state, ErrorCode::InvalidArgument, true,
            "'{}' export has a final access state its buffer usage does not take", record.name));
    }

    if (!record.imported) {
        auto reserved =
            state.handles->Reserve(kind == GraphResourceKind::Texture ? RenderResourceKind::Texture
                                                                      : RenderResourceKind::Buffer);
        if (!reserved) {
            return Result<RenderHandle>::Failure(reserved.Error());
        }

        record.handle = reserved.Value();
    }

    record.exported = true;
    record.released = false;
    record.finalAccess = finalAccess;
    return Result<RenderHandle>::Success(record.handle);
}

} // namespace

Result<GraphTexture> RenderGraph::ImportTexture(RenderHandle handle, const char* name,
                                                const GraphImportOptions& options) noexcept {
    if (state_ == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    auto imported =
        ImportResource(arena_, *state_, GraphResourceKind::Texture, handle, name, options);
    if (!imported) {
        return Result<GraphTexture>::Failure(imported.Error());
    }

    return Result<GraphTexture>::Success(GraphTexture{imported.Value(), state_->serial});
}

bool RenderGraph::CanImport(RenderHandle handle) const noexcept {
    if (state_ == nullptr || state_->executed || handle.IsNull()) {
        return false;
    }

    const auto status = state_->handles->State(handle);
    return status && status.Value() == RenderResourceState::Ready;
}

Result<GraphTexture> RenderGraph::ImportDeviceTexture(graphics::TextureHandle texture,
                                                      const char* name,
                                                      const GraphImportOptions& options) noexcept {
    if (state_ == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    GraphState& state = *state_;
    const char* label = name != nullptr ? name : "";
    if (auto valid = CheckImportOptions(state, GraphResourceKind::Texture, label, options);
        !valid) {
        return Result<GraphTexture>::Failure(valid.Error());
    }

    // 렌더 handle 표가 지켜 주지 않으므로 여기서 살아 있는지 본다. 장치가 답하지
    // 않으면(Unsupported) 부른 쪽을 믿는다.
    const ErrorCode known = texture.IsNull() ? ErrorCode::InvalidArgument
                            : state.device != nullptr
                                ? state.device->GetTextureSubresources(texture).Error()
                                : ErrorCode::None;
    if (known != ErrorCode::None && known != ErrorCode::Unsupported) {
        return Result<GraphTexture>::Failure(RecordGraphError(
            state, known, true, "'{}' cannot be imported: the device texture is null or retired",
            label));
    }

    auto added = AddImportedResource(arena_, state, GraphResourceKind::Texture, texture.slot, label,
                                     options, {}, {});
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(GraphTexture{added.Value(), state.serial});
}

uint32 RenderGraph::MipLevels(GraphTexture texture) const noexcept {
    const bool known = state_ != nullptr && texture.graph == state_->serial &&
                       texture.index < state_->resources.Size() &&
                       state_->resources[texture.index].kind == GraphResourceKind::Texture;
    return known ? state_->resources[texture.index].mipLevels : 0;
}

Result<GraphBuffer> RenderGraph::ImportBuffer(RenderHandle handle, const char* name,
                                              const GraphImportOptions& options) noexcept {
    if (state_ == nullptr) {
        return Result<GraphBuffer>::Failure(ErrorCode::OutOfMemory);
    }

    auto imported =
        ImportResource(arena_, *state_, GraphResourceKind::Buffer, handle, name, options);
    if (!imported) {
        return Result<GraphBuffer>::Failure(imported.Error());
    }

    return Result<GraphBuffer>::Success(GraphBuffer{imported.Value(), state_->serial});
}

GraphTexture RenderGraph::FindImportedTexture(RenderHandle handle) const noexcept {
    if (state_ == nullptr || handle.IsNull()) {
        return {};
    }

    for (usize index = 0; index < state_->resources.Size(); ++index) {
        const ResourceRecord& known = state_->resources[index];
        if (known.imported && known.kind == GraphResourceKind::Texture && known.handle == handle) {
            return GraphTexture{static_cast<uint32>(index), state_->serial};
        }
    }

    return {};
}

bool RenderGraph::IsProduced(GraphTexture texture) const noexcept {
    if (state_ == nullptr || texture.graph != state_->serial ||
        texture.index >= state_->resources.Size()) {
        return false;
    }

    const ResourceRecord& known = state_->resources[texture.index];
    return known.kind == GraphResourceKind::Texture && known.produced;
}

Result<RenderHandle> RenderGraph::ExportTexture(GraphTexture texture,
                                                ResourceAccess finalAccess) noexcept {
    if (state_ == nullptr) {
        return Result<RenderHandle>::Failure(ErrorCode::OutOfMemory);
    }

    return ExportResource(*state_, GraphResourceKind::Texture, texture.index, texture.graph,
                          finalAccess);
}

Result<RenderHandle> RenderGraph::ExportBuffer(GraphBuffer buffer,
                                               ResourceAccess finalAccess) noexcept {
    if (state_ == nullptr) {
        return Result<RenderHandle>::Failure(ErrorCode::OutOfMemory);
    }

    return ExportResource(*state_, GraphResourceKind::Buffer, buffer.index, buffer.graph,
                          finalAccess);
}

namespace {

// 한 pass의 subresource 접근 하나를 더한다(같은 subresource의 앞 선언과 합치고 상충을 검사한다).
Result<void> AddUse(FrameArena& arena, GraphState& state, const char* passName, usize firstUse,
                    uint32 resource, uint32 subresource, ResourceAccess access,
                    GraphAccessFlags flags, bool attachment = false) noexcept {
    // 이 pass가 이미 더한 접근이면 합친다. 거부한 pass의 번호가 남아 있을 수 있으므로 그 자리가
    // 같은 subresource인지 본다.
    uint32& lastUse = state.tracks[state.resources[resource].firstTrack + subresource].lastUse;
    if (lastUse != GraphIndexNone && lastUse >= firstUse && lastUse < state.uses.Size() &&
        state.uses[lastUse].resource == resource &&
        state.uses[lastUse].subresource == subresource) {
        SubresourceUse& use = state.uses[lastUse];
        if (!CanMergeWithinPass(use.access, access)) {
            char first[AccessNameBytes];
            char second[AccessNameBytes];
            FormatAccess(use.access, first, sizeof(first));
            FormatAccess(access, second, sizeof(second));
            return Result<void>::Failure(
                RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                 "pass '{}' has conflicting accesses {} and {} to '{}' mip {}",
                                 passName, StringView(first), StringView(second),
                                 state.resources[resource].name, subresource));
        }

        use.access |= access;
        use.flags = CombineFlags(use.flags, flags);
        use.attachment = use.attachment || attachment;
        return Result<void>::Success();
    }

    SubresourceUse use;
    use.resource = resource;
    use.subresource = subresource;
    use.access = access;
    use.flags = flags;
    use.attachment = attachment;
    const uint32 added = static_cast<uint32>(state.uses.Size());
    auto pushed = state.uses.TryPushBack(arena, use);
    if (pushed) {
        lastUse = added;
    }

    return pushed;
}

// 생산자 간선을 더한다(같은 생산자는 한 번).
Result<void> AddProducer(FrameArena& arena, GraphState& state, PassRecord& pass,
                         uint32 producer) noexcept {
    for (uint32 link = pass.firstProducer; link != GraphIndexNone;
         link = state.producers[link].next) {
        if (state.producers[link].pass == producer) {
            return Result<void>::Success();
        }
    }

    ProducerLink link;
    link.pass = producer;
    link.next = pass.firstProducer;
    auto pushed = state.producers.TryPushBack(arena, link);
    if (!pushed) {
        return pushed;
    }

    pass.firstProducer = static_cast<uint32>(state.producers.Size() - 1);
    return Result<void>::Success();
}

} // namespace

Result<GraphPass> RenderGraph::AddPassWithAccesses(TraceScopeName& name, GraphPassKind kind,
                                                   GraphPassFlags flags,
                                                   Span<const GraphResourceAccess> accesses,
                                                   const GraphRenderTarget& target,
                                                   GraphPassExecutor* executor) noexcept {
    // 실행기는 성공·실패와 무관하게 그래프가 소유한다. 실패하면 바로 부순다.
    auto reject = [executor](ErrorCode code) noexcept {
        if (executor != nullptr) {
            executor->Destroy();
        }

        return Result<GraphPass>::Failure(code);
    };

    if (state_ == nullptr) {
        return reject(ErrorCode::OutOfMemory);
    }

    GraphState& state = *state_;
    if (state.executed) {
        return reject(ErrorCode::Busy);
    }

    if (executor == nullptr) {
        return reject(ErrorCode::InvalidArgument);
    }

    const char* passName = name.Name() != nullptr ? name.Name() : "";
    // 렌더 타깃 검사다.
    const bool raster = kind == GraphPassKind::Raster;
    if (raster && target.kind == GraphTargetKind::None) {
        return reject(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                       "raster pass '{}' has no render target", passName));
    }

    if (!raster && target.kind != GraphTargetKind::None) {
        return reject(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                       "{} pass '{}' cannot bind a render target",
                                       PassKindName(kind), passName));
    }

    if (target.kind == GraphTargetKind::Texture) {
        if (target.colorCount > graphics::MaxColorTargets ||
            (target.colorCount == 0 && !target.hasDepth && target.emptyExtent.IsZero())) {
            return reject(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                           "pass '{}' has no attachments or more than {} color "
                                           "attachments",
                                           passName, graphics::MaxColorTargets));
        }

        const char* emptyDetail = nullptr;
        if (auto empty =
                graphics::CheckEmptyPass(state.device->Caps().limits, target.emptyExtent,
                                         target.colorCount != 0 || target.hasDepth, emptyDetail);
            !empty) {
            return reject(RecordGraphError(
                state, empty.Error(), true, "pass '{}' cannot rasterize {}x{} without targets: {}",
                passName, target.emptyExtent.width, target.emptyExtent.height, emptyDetail));
        }

        const auto foreign = [&state](GraphTexture texture) noexcept {
            return texture.graph != state.serial || texture.index >= state.resources.Size() ||
                   state.resources[texture.index].kind != GraphResourceKind::Texture;
        };
        bool anyForeign = target.hasDepth && foreign(target.depth.texture);
        for (uint32 index = 0; index < target.colorCount; ++index) {
            const GraphColorTarget& color = target.colors[index];
            anyForeign = anyForeign || foreign(color.texture) ||
                         (!color.resolveTarget.IsNull() && foreign(color.resolveTarget));
        }

        if (anyForeign) {
            return reject(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                           "pass '{}' renders to a texture from another graph",
                                           passName));
        }
    }

    if (target.kind == GraphTargetKind::SwapChain && target.swapChain.IsNull()) {
        return reject(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                       "pass '{}' renders to a null swap chain", passName));
    }

    // 스왑체인 공유(RenderBase 8절 "스왑체인 공유 설계"): 같은 스왑체인의 pass들은 백버퍼 하나를
    // 쓴다. 이 그래프의 앞 pass가 그리지 않은 백버퍼를 load하면 생산 전 읽기와 같은 검증 오류다.
    usize swapChainUse = state.swapChains.Size();
    if (target.kind == GraphTargetKind::SwapChain) {
        for (usize index = 0; index < state.swapChains.Size(); ++index) {
            if (state.swapChains[index].swapChain == target.swapChain) {
                swapChainUse = index;
            }
        }

        const bool drawn = swapChainUse < state.swapChains.Size() &&
                           state.swapChains[swapChainUse].firstPass != GraphIndexNone;
        if (target.load == GraphLoadAction::Load && !drawn) {
            return reject(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                           "pass '{}' loads a swap chain back buffer no earlier "
                                           "pass of this graph drew",
                                           passName));
        }

        if (swapChainUse == state.swapChains.Size()) {
            SwapChainUse use;
            use.swapChain = target.swapChain;
            auto added = state.swapChains.TryPushBack(arena_, use);
            if (!added) {
                return reject(RecordGraphError(state, added.Error(), false,
                                               "pass '{}' could not be recorded ({})", passName,
                                               ErrorCodeName(added.Error())));
            }
        }
    }

    const uint32 passIndex = static_cast<uint32>(state.passes.Size());
    const usize firstUse = state.uses.Size();
    const usize firstView = state.passViews.Size();
    auto rollback = [&state, firstUse, firstView, &reject](ErrorCode code) noexcept {
        while (state.uses.Size() > firstUse) {
            state.uses.PopBack();
        }

        while (state.passViews.Size() > firstView) {
            state.passViews.PopBack();
        }

        return reject(code);
    };

    // 선언한 접근을 subresource 단위로 펼친다.
    const ResourceAccess forbidden = ForbiddenAccess(kind);
    for (const GraphResourceAccess& declared : accesses) {
        GraphResourceAccess access = declared;
        // view 선언은 view의 텍스처와 범위로 바꾼다. 읽기 view는 SRV, 쓰기 view는 UAV 접근만이다.
        // 가속 구조 view는 읽기와 빌드(쓰기)를 모두 받는다.
        if (access.view != GraphIndexNone) {
            if (access.graph != state.serial || access.view >= state.views.Size()) {
                return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                                 "pass '{}' declares a texture view from another "
                                                 "graph",
                                                 passName));
            }

            ViewRecord& view = state.views[access.view];
            if (view.kind != access.kind) {
                return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                                 "pass '{}' declares a view of another resource "
                                                 "kind",
                                                 passName));
            }

            const bool write = view.Writable();
            const bool structure =
                view.kind == GraphResourceKind::Buffer &&
                view.bufferDesc.kind == graphics::BufferViewKind::AccelerationStructure;
            const ResourceAccess allowed = write       ? graphics::UavAccessMask
                                           : structure ? StructureAccessMask
                                                       : graphics::SrvAccessMask;
            if (access.access == ResourceAccess::Unknown ||
                graphics::HasAnyAccess(access.access, ~allowed)) {
                char viewAccess[AccessNameBytes];
                FormatAccess(access.access, viewAccess, sizeof(viewAccess));
                return rollback(RecordGraphError(
                    state, ErrorCode::InvalidArgument, true,
                    "pass '{}' declares access {} through a {} view of '{}'", passName,
                    StringView(viewAccess), write ? "read-write" : "read",
                    state.resources[view.resource].name));
            }

            access.resource = view.resource;
            if (view.kind == GraphResourceKind::Texture) {
                access.range = {view.range.firstMip, view.range.mipCount, view.range.firstSlice,
                                view.range.sliceCount};
            }

            const bool listed = view.lastDeclared != GraphIndexNone &&
                                view.lastDeclared >= firstView &&
                                view.lastDeclared < state.passViews.Size() &&
                                state.passViews[view.lastDeclared] == access.view;
            if (!listed) {
                const uint32 slot = static_cast<uint32>(state.passViews.Size());
                auto pushed = state.passViews.TryPushBack(arena_, access.view);
                if (!pushed) {
                    return rollback(pushed.Error());
                }

                view.lastDeclared = slot;
            }
        }

        if (access.graph != state.serial || access.resource >= state.resources.Size() ||
            state.resources[access.resource].kind != access.kind) {
            return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                             "pass '{}' declares a resource from another graph",
                                             passName));
        }

        const ResourceRecord& resource = state.resources[access.resource];
        char accessName[AccessNameBytes];
        FormatAccess(access.access, accessName, sizeof(accessName));
        if (access.access == ResourceAccess::Unknown || access.access == ResourceAccess::Discard ||
            !graphics::CanCombineAccess(access.access)) {
            return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                             "pass '{}' declares invalid access {} to '{}'",
                                             passName, StringView(accessName), resource.name));
        }

        // Sampled 그래프 텍스처의 내용은 업로드뿐이다(장치 용도에 쓰기가 없다).
        if (resource.kind == GraphResourceKind::Texture && !resource.imported &&
            resource.textureDesc.usage == graphics::TextureUsage::Sampled &&
            graphics::IsWritableAccess(access.access)) {
            return rollback(RecordGraphError(
                state, ErrorCode::InvalidArgument, true,
                "pass '{}' writes sampled graph texture '{}'; its content comes from uploads only",
                passName, resource.name));
        }

        // 복사로 채우는 그래프 텍스처에 쓰는 접근은 복사뿐이다(장치 용도에 다른 쓰기가 없다).
        if (resource.kind == GraphResourceKind::Texture && !resource.imported &&
            resource.textureDesc.usage == graphics::TextureUsage::CopyDestination &&
            graphics::IsWritableAccess(access.access) &&
            access.access != ResourceAccess::CopyDestination) {
            return rollback(RecordGraphError(
                state, ErrorCode::InvalidArgument, true,
                "pass '{}' writes copy destination graph texture '{}'; only copy passes fill it",
                passName, resource.name));
        }

        // 가속 구조 버퍼는 가속 구조 접근만, 다른 버퍼는 그 밖의 접근만 받는다.
        if (resource.kind == GraphResourceKind::Buffer && !resource.imported &&
            !graphics::IsBufferAccessAllowed(resource.bufferDesc.usage, access.access)) {
            return rollback(RecordGraphError(
                state, ErrorCode::InvalidArgument, true,
                "pass '{}' declares access {} to buffer '{}'; acceleration structure accesses and "
                "acceleration structure buffers only go together",
                passName, StringView(accessName), resource.name));
        }

        // Raster pass의 텍스처 UavGraphics는 PS storage image다(RenderBase 개정 93). 버퍼 UAV와
        // UavCompute는 그대로 compute만이다.
        const ResourceAccess allowedHere = raster && access.kind == GraphResourceKind::Texture
                                               ? ResourceAccess::UavGraphics
                                               : ResourceAccess::Unknown;
        if (graphics::HasAnyAccess(access.access, forbidden & ~allowedHere)) {
            if (raster && graphics::HasAnyAccess(access.access, graphics::UavAccessMask)) {
                return rollback(RecordGraphError(
                    state, ErrorCode::InvalidArgument, true,
                    "raster pass '{}' declares UAV access {} to '{}'; raster passes write UAVs "
                    "only as textures with UavGraphics (pixel shader storage images)",
                    passName, StringView(accessName), resource.name));
            }

            return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                             "{} pass '{}' cannot declare access {} to '{}'",
                                             PassKindName(kind), passName, StringView(accessName),
                                             resource.name));
        }

        graphics::ResolvedSubresourceRange range{0, 1, 0, 1};
        if (access.kind == GraphResourceKind::Texture) {
            range = graphics::ResolveSubresourceRange(access.range, resource.mipLevels,
                                                      resource.slices);
            if (range.IsEmpty()) {
                return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                                 "pass '{}' declares an invalid range of '{}'",
                                                 passName, resource.name));
            }
        }

        for (uint32 slice = range.firstSlice; slice < range.firstSlice + range.sliceCount;
             ++slice) {
            for (uint32 mip = range.firstMip; mip < range.firstMip + range.mipCount; ++mip) {
                auto added =
                    AddUse(arena_, state, passName, firstUse, access.resource,
                           SubresourceIndex(resource, mip, slice), access.access, access.flags);
                if (!added) {
                    return rollback(added.Error());
                }
            }
        }
    }

    // attachment 접근이다(그 mip·slice의 subresource 하나, 전이는 장치 BeginPass가 낸다).
    if (target.kind == GraphTargetKind::Texture) {
        const auto attach = [&](GraphTexture texture, uint32 mip, uint32 slice, bool depth,
                                ResourceAccess access, bool load) noexcept -> Result<void> {
            ResourceRecord& resource = state.resources[texture.index];
            const graphics::TextureUsage usage =
                depth ? graphics::TextureUsage::DepthStencil : graphics::TextureUsage::RenderTarget;
            if (!resource.imported &&
                !graphics::HasTextureUsage(resource.textureDesc.usage, usage)) {
                return Result<void>::Failure(RecordGraphError(
                    state, ErrorCode::InvalidArgument, true,
                    "pass '{}' attaches '{}', which is not a {} graph texture", passName,
                    resource.name, depth ? "depth stencil" : "render target"));
            }

            // 3D는 mip 하나가 subresource 하나다(slice는 깊이 면).
            const graphics::TextureDimension dimension =
                resource.imported ? ImportedDimension(resource) : resource.textureDesc.dimension;
            if (!graphics::IsAttachmentInRange(dimension, resource.textureDesc.depth,
                                               resource.mipLevels, resource.slices, mip, slice)) {
                return Result<void>::Failure(
                    RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                     "pass '{}' attaches mip {} slice {} outside '{}'", passName,
                                     mip, slice, resource.name));
            }

            const graphics::ResolvedSubresourceRange used =
                graphics::AttachmentSubresource(dimension, mip, slice);
            const uint32 subresource = SubresourceIndex(resource, used.firstMip, used.firstSlice);
            // load는 이전 내용을 읽는다(생산 전 읽기 검사).
            const SubresourceTrack& track = state.tracks[resource.firstTrack + subresource];
            if (load && !resource.imported && track.lastProducer == GraphIndexNone &&
                !track.uploaded) {
                return Result<void>::Failure(
                    RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                     "pass '{}' loads '{}' mip {} before any pass produced it",
                                     passName, resource.name, mip));
            }

            resource.renderTarget = true;
            return AddUse(arena_, state, passName, firstUse, texture.index, subresource, access,
                          GraphAccessFlags::None, true);
        };
        for (uint32 index = 0; index < target.colorCount; ++index) {
            const GraphColorTarget& color = target.colors[index];
            for (uint32 other = 0; other < index; ++other) {
                const GraphColorTarget& previous = target.colors[other];
                if (previous.texture.index == color.texture.index &&
                    previous.mipLevel == color.mipLevel && previous.slice == color.slice) {
                    return rollback(RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                                     "pass '{}' attaches '{}' twice", passName,
                                                     state.resources[color.texture.index].name));
                }
            }

            auto added = attach(color.texture, color.mipLevel, color.slice, false,
                                ResourceAccess::RenderTarget, color.load == GraphLoadAction::Load);
            if (!added) {
                return rollback(added.Error());
            }

            if (color.resolveTarget.IsNull()) {
                continue;
            }

            // resolve: 원본은 MSAA, 대상은 1표본이며 3D가 아닌 렌더 타깃이고 같은 대상
            // subresource로 둘을 resolve하지 않는다. 형식·크기·attachment 겹침은 장치 BeginPass가
            // 본다.
            const ResourceRecord& source = state.resources[color.texture.index];
            const ResourceRecord& destination = state.resources[color.resolveTarget.index];
            bool duplicate = false;
            for (uint32 other = 0; other < index; ++other) {
                const GraphColorTarget& previous = target.colors[other];
                duplicate =
                    duplicate || (previous.resolveTarget.index == color.resolveTarget.index &&
                                  previous.resolveMipLevel == color.resolveMipLevel &&
                                  previous.resolveSlice == color.resolveSlice);
            }

            const bool sourceSingle = !source.imported && source.textureDesc.sampleCount < 2;
            const bool destinationInvalid =
                !destination.imported &&
                (destination.textureDesc.sampleCount > 1 ||
                 destination.textureDesc.dimension == graphics::TextureDimension::Texture3D);
            if (duplicate || sourceSingle || destinationInvalid) {
                return rollback(RecordGraphError(
                    state, ErrorCode::InvalidArgument, true,
                    "pass '{}' resolves '{}' into '{}', which needs an MSAA source and a distinct "
                    "single-sample non-3D render target subresource",
                    passName, source.name, destination.name));
            }

            auto resolved = attach(color.resolveTarget, color.resolveMipLevel, color.resolveSlice,
                                   false, ResourceAccess::ResolveDestination, false);
            if (!resolved) {
                return rollback(resolved.Error());
            }
        }

        if (target.hasDepth) {
            const GraphDepthTarget& depth = target.depth;
            const bool load = depth.readOnly || depth.depthLoad == GraphLoadAction::Load ||
                              depth.stencilLoad == GraphLoadAction::Load;
            auto added = attach(
                depth.texture, depth.mipLevel, depth.slice, true,
                depth.readOnly ? ResourceAccess::DepthRead : ResourceAccess::DepthWrite, load);
            if (!added) {
                return rollback(added.Error());
            }
        }
    }

    // 생산 전 읽기 검사다(만든 자원만, import는 처음부터 내용이 있다).
    for (usize index = firstUse; index < state.uses.Size(); ++index) {
        const SubresourceUse& use = state.uses[index];
        const ResourceRecord& resource = state.resources[use.resource];
        const SubresourceTrack& track = state.tracks[resource.firstTrack + use.subresource];
        if (!resource.imported && track.lastProducer == GraphIndexNone && !track.uploaded &&
            graphics::HasAnyAccess(use.access, graphics::ReadOnlyAccessMask)) {
            return rollback(
                RecordGraphError(state, ErrorCode::InvalidArgument, true,
                                 "pass '{}' reads '{}' mip {} before any pass produced it",
                                 passName, resource.name, use.subresource));
        }
    }

    // 확정: 생산자 간선·마지막 생산자·외부 출력을 기록한다.
    PassRecord pass;
    pass.name = &name;
    pass.kind = kind;
    pass.flags = flags;
    pass.target = target;
    pass.executor = executor;
    pass.firstUse = static_cast<uint32>(firstUse);
    pass.useCount = static_cast<uint32>(state.uses.Size() - firstUse);
    pass.firstView = static_cast<uint32>(firstView);
    pass.viewCount = static_cast<uint32>(state.passViews.Size() - firstView);
    auto declared = pass.declaredResources.Reset(arena_, state.resources.Size());
    if (declared) {
        declared = pass.declaredViews.Reset(arena_, state.views.Size());
    }

    if (!declared) {
        return rollback(RecordGraphError(state, declared.Error(), false,
                                         "pass '{}' could not be recorded ({})", passName,
                                         ErrorCodeName(declared.Error())));
    }

    for (usize index = firstUse; index < state.uses.Size(); ++index) {
        pass.declaredResources.Add(state.uses[index].resource);
    }

    for (usize index = firstView; index < state.passViews.Size(); ++index) {
        pass.declaredViews.Add(state.passViews[index]);
    }

    pass.scope = state.currentScope;
    pass.root = HasGraphPassFlag(flags, GraphPassFlags::HasSideEffects) ||
                target.kind == GraphTargetKind::SwapChain;
    pass.culled = state.mode == GraphMode::Deferred;
    // 생산자 간선을 먼저 모은다(상태를 바꾸지 않는다). 간선은 pass를 넣어야 닿으므로 실패해도 남지
    // 않는다.
    for (usize index = firstUse; index < state.uses.Size(); ++index) {
        const SubresourceUse use = state.uses[index];
        const ResourceRecord& resource = state.resources[use.resource];
        const SubresourceTrack& track = state.tracks[resource.firstTrack + use.subresource];
        if (track.lastProducer != GraphIndexNone) {
            auto linked = AddProducer(arena_, state, pass, track.lastProducer);
            if (!linked) {
                return rollback(RecordGraphError(state, linked.Error(), false,
                                                 "pass '{}' could not be recorded ({})", passName,
                                                 ErrorCodeName(linked.Error())));
            }
        }

        // 그래프 밖 자원에 쓰는 pass는 외부 출력이다.
        pass.root = pass.root || (resource.imported && graphics::IsWritableAccess(use.access));
    }

    auto pushed = state.passes.TryPushBack(arena_, pass);
    if (!pushed) {
        return rollback(RecordGraphError(state, pushed.Error(), false,
                                         "pass '{}' could not be recorded ({})", passName,
                                         ErrorCodeName(pushed.Error())));
    }

    if (target.kind == GraphTargetKind::SwapChain) {
        SwapChainUse& use = state.swapChains[swapChainUse];
        if (use.firstPass == GraphIndexNone) {
            use.firstPass = passIndex;
        }

        use.lastPass = passIndex;
    }

    // pass를 넣은 뒤에만 마지막 생산자를 바꾼다(실패한 pass가 생산자로 남지 않는다). 접근을 선언한
    // 자원에는 그 뒤 업로드를 받지 않는다(업로드는 첫 pass 앞에서 실행된다).
    for (usize index = firstUse; index < state.uses.Size(); ++index) {
        const SubresourceUse use = state.uses[index];
        ResourceRecord& resource = state.resources[use.resource];
        resource.accessed = true;
        if (graphics::IsWritableAccess(use.access)) {
            state.tracks[resource.firstTrack + use.subresource].lastProducer = passIndex;
            resource.produced = true;
        }
    }

    ++state.stats.passes;
    if (state.mode == GraphMode::Deferred) {
        if (pass.root) {
            auto uncull = UncullPass(arena_, state, passIndex);
            if (!uncull) {
                return Result<GraphPass>::Failure(uncull.Error());
            }
        }

        return Result<GraphPass>::Success(GraphPass{passIndex});
    }

    // 즉시 실행 모드다. 앞선 오류가 있으면 실행하지 않는다.
    if (state.failure != ErrorCode::None) {
        return Result<GraphPass>::Failure(state.failure);
    }

    auto executed = ExecutePass(*this, arena_, state, passIndex);
    if (!executed) {
        return Result<GraphPass>::Failure(executed.Error());
    }

    return Result<GraphPass>::Success(GraphPass{passIndex});
}

Result<void> RenderGraph::Execute() noexcept {
    if (state_ == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphState& state = *state_;
    if (state.executed) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 열린 채 남은 구간은 검증 오류다(GraphScope는 Execute 전에 닫힌다).
    if (state.currentScope != GraphIndexNone) {
        RecordGraphError(state, ErrorCode::InvalidArgument, true,
                         "graph scope '{}' is still open at Execute",
                         StringView(state.scopes[state.currentScope].name->Name()));
    }

    state.executed = true;
    Result<void> outcome = Result<void>::Success();
    if (state.failure != ErrorCode::None) {
        outcome = Result<void>::Failure(state.failure);
    } else if (state.mode == GraphMode::Deferred) {
        {
            ROCKS_TRACE_CPU_SCOPE("RenderGraph.Compile");
            outcome = CompileGraph(arena_, state);
        }

        // 그래프 상수의 장치 버퍼를 만든다(병렬 기록 전, 소유 스레드 — 9.11절 8항).
        if (outcome) {
            outcome = CreateGraphConstants(state);
        }

        // 업로드는 첫 pass 앞에서 한다(UE SubmitBufferUploads와 같은 자리, 기록이 열리기 전).
        if (outcome) {
            ROCKS_TRACE_CPU_SCOPE("RenderGraph.Uploads");
            outcome = ExecuteUploads(arena_, state);
        }

        // transient heap(RG5)을 받는다(첫 할당 전에).
        if (outcome && !state.transientHeaps.IsEmpty()) {
            outcome = AcquireTransientHeaps(state);
        }

        // async compute: 그래프 시작 지점과 prologue fork 전이(RG4).
        if (outcome && state.hasAsyncPasses) {
            outcome = ExecutePrologue(arena_, state);
        }

        // 병렬 기록(RG3): 기록 함수를 worker에서 기록 목록에 기록한다(재생은 아래 선언 순서 실행).
        if (outcome && state.parallelRecording) {
            outcome = RecordPassesInParallel(*this, arena_, state);
        }

        if (outcome) {
            ROCKS_TRACE_CPU_SCOPE("RenderGraph.Execute");
            for (uint32 pass = 0; pass < state.passes.Size() && outcome; ++pass) {
                if (!state.passes[pass].culled) {
                    outcome = ExecutePass(*this, arena_, state, pass);
                }
            }
        }
    }

    ROCKS_TRACE_CPU_SCOPE("RenderGraph.Finish");
    auto finished = FinishGraph(arena_, state, outcome.IsOk());
    if (outcome && !finished) {
        return finished;
    }

    return outcome;
}

bool RenderGraph::IsCulled(GraphPass pass) const noexcept {
    if (state_ == nullptr || pass.index >= state_->passes.Size()) {
        return false;
    }

    return state_->passes[pass.index].culled;
}

GraphPassPipe RenderGraph::PassPipe(GraphPass pass) const noexcept {
    if (state_ == nullptr || pass.index >= state_->passes.Size()) {
        return GraphPassPipe::Graphics;
    }

    return state_->passes[pass.index].async ? GraphPassPipe::AsyncCompute : GraphPassPipe::Graphics;
}

uint32 RenderGraph::PassCount() const noexcept {
    return state_ == nullptr ? 0u : static_cast<uint32>(state_->passes.Size());
}

StringView RenderGraph::PassName(GraphPass pass) const noexcept {
    if (state_ == nullptr || pass.index >= state_->passes.Size() ||
        state_->passes[pass.index].name == nullptr) {
        return StringView();
    }

    return StringView(state_->passes[pass.index].name->Name());
}

namespace {

GraphLifetime LifetimeOf(const GraphState* state, GraphResourceKind kind, uint32 index,
                         uint32 graph) noexcept {
    GraphLifetime lifetime;
    if (state == nullptr || graph != state->serial || index >= state->resources.Size() ||
        state->resources[index].kind != kind) {
        return lifetime;
    }

    const ResourceRecord& record = state->resources[index];
    lifetime.firstPass = record.firstPass;
    lifetime.lastPass = record.lastPass;
    lifetime.references = record.references;
    lifetime.released = record.released;
    lifetime.reusedWithinGraph = record.reusedWithinGraph;
    return lifetime;
}

} // namespace

GraphLifetime RenderGraph::Lifetime(GraphTexture texture) const noexcept {
    return LifetimeOf(state_, GraphResourceKind::Texture, texture.index, texture.graph);
}

GraphLifetime RenderGraph::Lifetime(GraphBuffer buffer) const noexcept {
    return LifetimeOf(state_, GraphResourceKind::Buffer, buffer.index, buffer.graph);
}

Span<const GraphTransitionRecord> RenderGraph::Transitions() const noexcept {
    if (state_ == nullptr) {
        return {};
    }

    return state_->transitions.View();
}

GraphStats RenderGraph::Stats() const noexcept {
    return state_ == nullptr ? GraphStats{} : state_->stats;
}

StringView RenderGraph::LastError() const noexcept {
    if (state_ == nullptr) {
        return StringView("render graph state allocation failed");
    }

    return StringView(state_->message, state_->messageLength);
}

} // namespace rocks::render
