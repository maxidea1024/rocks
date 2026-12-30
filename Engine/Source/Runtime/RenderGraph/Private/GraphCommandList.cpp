#include "GraphCommandList.h"

namespace rocks::render::detail {

using graphics::BufferHandle;
using graphics::BufferViewHandle;
using graphics::PipelineHandle;
using graphics::ResourceTransition;
using graphics::TextureHandle;

void GraphCommandList::Fail(ErrorCode code) noexcept {
    if (error_ == ErrorCode::None) {
        error_ = code;
    }
}

void GraphCommandList::Push(const Command& command) noexcept {
    auto pushed = commands_.TryPushBack(arena_, command);
    if (!pushed) {
        Fail(pushed.Error());
    }
}

const void* GraphCommandList::Copy(const void* data, usize bytes, usize alignment) noexcept {
    if (bytes == 0) {
        return nullptr;
    }

    auto memory = arena_.TryAllocate(bytes, alignment);
    if (!memory) {
        Fail(memory.Error());
        return nullptr;
    }

    platform::MemoryCopy(memory.Value(), data, bytes);
    return memory.Value();
}

void GraphCommandList::SetPipeline(PipelineHandle pipeline) noexcept {
    Command command;
    command.op = Op::SetPipeline;
    command.first = pipeline.slot;
    Push(command);
}

void GraphCommandList::SetVertexBuffers(
    uint32 firstStream, Span<const graphics::VertexBufferBinding> buffers) noexcept {
    Command command;
    command.op = Op::SetVertexBuffers;
    command.a = firstStream;
    command.count = buffers.Size();
    command.data = Copy(buffers.Data(), buffers.Size() * sizeof(graphics::VertexBufferBinding),
                        alignof(graphics::VertexBufferBinding));
    Push(command);
}

void GraphCommandList::SetIndexBuffer(BufferHandle buffer, graphics::IndexFormat format,
                                      uint64 offset) noexcept {
    Command command;
    command.op = Op::SetIndexBuffer;
    command.first = buffer.slot;
    command.a = static_cast<uint32>(format);
    command.x = offset;
    Push(command);
}

void GraphCommandList::SetTexture(graphics::ShaderStage stage, uint32 slot,
                                  TextureHandle texture) noexcept {
    Command command;
    command.op = Op::SetTexture;
    command.a = static_cast<uint32>(stage);
    command.b = slot;
    command.first = texture.slot;
    Push(command);
}

void GraphCommandList::ClearTexture(graphics::ShaderStage stage, uint32 slot) noexcept {
    Command command;
    command.op = Op::ClearTexture;
    command.a = static_cast<uint32>(stage);
    command.b = slot;
    Push(command);
}

void GraphCommandList::SetBufferView(uint32 slot, BufferViewHandle view) noexcept {
    Command command;
    command.op = Op::SetBufferView;
    command.a = slot;
    command.first = view.slot;
    Push(command);
}

Result<void> GraphCommandList::SetDrawConstants(Span<const uint8> bytes) noexcept {
    Command command;
    command.op = Op::SetDrawConstants;
    command.count = bytes.Size();
    command.data = Copy(bytes.Data(), bytes.Size(), alignof(uint32));
    Push(command);
    return Result<void>::Success();
}

void GraphCommandList::SetConstantBuffer(graphics::ShaderStage stage, uint32 slot,
                                         graphics::ConstantBufferHandle buffer) noexcept {
    Command command;
    command.op = Op::SetConstantBuffer;
    command.a = static_cast<uint32>(stage);
    command.b = slot;
    command.first = buffer.slot;
    Push(command);
}

// byte는 arena에 복사하고 재생 때 장치 ring에 올린다(RenderBase 9.11절 8항).
Result<void> GraphCommandList::SetSampler(graphics::ShaderStage stage, uint32 slot,
                                          const graphics::SamplerDesc* sampler) noexcept {
    Command command;
    command.op = Op::SetSampler;
    command.a = static_cast<uint32>(stage);
    command.b = slot;
    command.data = sampler != nullptr
                       ? Copy(sampler, sizeof(*sampler), alignof(graphics::SamplerDesc))
                       : nullptr;
    Push(command);
    return Result<void>::Success();
}

Result<void> GraphCommandList::SetConstantData(graphics::ShaderStage stage, uint32 slot,
                                               Span<const uint8> bytes) noexcept {
    Command command;
    command.op = Op::SetConstantData;
    command.a = static_cast<uint32>(stage);
    command.b = slot;
    command.count = bytes.Size();
    command.data = Copy(bytes.Data(), bytes.Size(), alignof(uint32));
    Push(command);
    return Result<void>::Success();
}

void GraphCommandList::Draw(uint32 vertexCount, uint32 instanceCount, uint32 firstVertex) noexcept {
    Command command;
    command.op = Op::Draw;
    command.a = vertexCount;
    command.b = instanceCount;
    command.c = firstVertex;
    Push(command);
}

void GraphCommandList::DrawIndexed(uint32 indexCount, uint32 instanceCount,
                                   uint32 firstIndex) noexcept {
    Command command;
    command.op = Op::DrawIndexed;
    command.a = indexCount;
    command.b = instanceCount;
    command.c = firstIndex;
    Push(command);
}

void GraphCommandList::DrawIndirect(BufferHandle arguments, uint64 offset) noexcept {
    Command command;
    command.op = Op::DrawIndirect;
    command.first = arguments.slot;
    command.x = offset;
    Push(command);
}

void GraphCommandList::DrawIndexedIndirect(BufferHandle arguments, uint64 offset) noexcept {
    Command command;
    command.op = Op::DrawIndexedIndirect;
    command.first = arguments.slot;
    command.x = offset;
    Push(command);
}

void GraphCommandList::Dispatch(uint32 groupCountX, uint32 groupCountY,
                                uint32 groupCountZ) noexcept {
    Command command;
    command.op = Op::Dispatch;
    command.a = groupCountX;
    command.b = groupCountY;
    command.c = groupCountZ;
    Push(command);
}

void GraphCommandList::DispatchIndirect(BufferHandle arguments, uint64 offset) noexcept {
    Command command;
    command.op = Op::DispatchIndirect;
    command.first = arguments.slot;
    command.x = offset;
    Push(command);
}

void GraphCommandList::SetWritableBufferView(uint32 slot, BufferViewHandle view) noexcept {
    Command command;
    command.op = Op::SetWritableBufferView;
    command.a = slot;
    command.first = view.slot;
    Push(command);
}

void GraphCommandList::SetWritableTexture(uint32 slot, TextureHandle view) noexcept {
    Command command;
    command.op = Op::SetWritableTexture;
    command.a = slot;
    command.first = view.slot;
    Push(command);
}

void GraphCommandList::SetViewport(const graphics::Viewport& viewport) noexcept {
    Command command;
    command.op = Op::SetViewport;
    command.viewport = viewport;
    Push(command);
}

void GraphCommandList::SetScissor(const graphics::ScissorRect& scissor) noexcept {
    Command command;
    command.op = Op::SetScissor;
    command.scissor = scissor;
    Push(command);
}

void GraphCommandList::SetStencilReference(uint32 reference) noexcept {
    Command command;
    command.op = Op::SetStencilReference;
    command.a = reference;
    Push(command);
}

Result<void> GraphCommandList::CopyBuffer(BufferHandle destination, uint64 destinationOffset,
                                          BufferHandle source, uint64 sourceOffset,
                                          uint64 size) noexcept {
    Command command;
    command.op = Op::CopyBuffer;
    command.first = destination.slot;
    command.second = source.slot;
    command.x = destinationOffset;
    command.y = sourceOffset;
    command.z = size;
    Push(command);
    return Result<void>::Success();
}

Result<void> GraphCommandList::CopyTexture(TextureHandle destination,
                                           TextureHandle source) noexcept {
    Command command;
    command.op = Op::CopyTexture;
    command.first = destination.slot;
    command.second = source.slot;
    Push(command);
    return Result<void>::Success();
}

Result<void>
GraphCommandList::CopyTextureRegion(TextureHandle destination, TextureHandle source,
                                    const graphics::TextureCopyRegion& region) noexcept {
    const void* copied = Copy(&region, sizeof(region), alignof(graphics::TextureCopyRegion));
    if (copied == nullptr) {
        return Result<void>::Failure(error_);
    }

    Command command;
    command.op = Op::CopyTextureRegion;
    command.first = destination.slot;
    command.second = source.slot;
    command.data = copied;
    Push(command);
    return Result<void>::Success();
}

Result<void> GraphCommandList::ClearWritableBufferView(BufferViewHandle view,
                                                       uint32 value) noexcept {
    Command command;
    command.op = Op::ClearWritableBufferView;
    command.first = view.slot;
    command.a = value;
    Push(command);
    return Result<void>::Success();
}

Result<void> GraphCommandList::CopyPassTarget(TextureHandle destination) noexcept {
    Command command;
    command.op = Op::CopyPassTarget;
    command.first = destination.slot;
    Push(command);
    return Result<void>::Success();
}

Result<void>
GraphCommandList::BuildBottomLevels(Span<const graphics::BottomLevelBuild> builds) noexcept {
    Command command;
    command.op = Op::BuildBottomLevels;
    command.count = builds.Size();
    if (!builds.IsEmpty()) {
        // 빌드마다의 구획 목록도 복사하고, 복사한 빌드가 그것을 가리키게 한다.
        auto memory = arena_.TryAllocate(builds.Size() * sizeof(graphics::BottomLevelBuild),
                                         alignof(graphics::BottomLevelBuild));
        if (!memory) {
            Fail(memory.Error());
            return Result<void>::Failure(memory.Error());
        }

        auto* copies = static_cast<graphics::BottomLevelBuild*>(memory.Value());
        for (usize index = 0; index < builds.Size(); ++index) {
            const graphics::BottomLevelBuild& source = builds[index];
            auto* copy = new (&copies[index]) graphics::BottomLevelBuild(source);
            copy->geometry = Span<const graphics::RayTriangleGeometry>(
                static_cast<const graphics::RayTriangleGeometry*>(
                    Copy(source.geometry.Data(),
                         source.geometry.Size() * sizeof(graphics::RayTriangleGeometry),
                         alignof(graphics::RayTriangleGeometry))),
                source.geometry.Size());
            if (copy->geometry.Data() == nullptr && !source.geometry.IsEmpty()) {
                return Result<void>::Failure(error_);
            }
        }

        command.data = copies;
    }

    Push(command);
    return Result<void>::Success();
}

Result<void> GraphCommandList::BuildTopLevel(const graphics::TopLevelBuild& build) noexcept {
    Command command;
    command.op = Op::BuildTopLevel;
    command.data = Copy(&build, sizeof(build), alignof(graphics::TopLevelBuild));
    if (command.data == nullptr) {
        return Result<void>::Failure(error_);
    }

    Push(command);
    return Result<void>::Success();
}

void GraphCommandList::Transition(Span<const ResourceTransition> transitions) noexcept {
    Command command;
    command.op = Op::Transition;
    command.count = transitions.Size();
    command.data = Copy(transitions.Data(), transitions.Size() * sizeof(ResourceTransition),
                        alignof(ResourceTransition));
    Push(command);
}

graphics::SplitTransition
GraphCommandList::BeginTransitions(Span<const ResourceTransition> transitions) noexcept {
    // 분리 전이는 그래프가 소유 스레드에서 낸다(기록 목록에서는 쓸 수 없다).
    (void)transitions;
    Fail(ErrorCode::Unsupported);
    return {};
}

void GraphCommandList::EndTransitions(graphics::SplitTransition split,
                                      Span<const ResourceTransition> transitions) noexcept {
    (void)split;
    (void)transitions;
    Fail(ErrorCode::Unsupported);
}

Result<uint64> GraphCommandList::WriteTimestamp() noexcept {
    // GPU 구간은 그래프가 재생 위치에서 소유 스레드로 낸다.
    Fail(ErrorCode::Unsupported);
    return Result<uint64>::Failure(ErrorCode::Unsupported);
}

void GraphCommandList::PushMarker(StringView name) noexcept {
    Command command;
    command.op = Op::PushMarker;
    command.count = name.ByteCount();
    command.data = Copy(name.Data(), name.ByteCount(), alignof(char));
    Push(command);
}

void GraphCommandList::PopMarker() noexcept {
    Command command;
    command.op = Op::PopMarker;
    Push(command);
}

Result<void> GraphCommandList::Replay(graphics::CommandContext& target) const noexcept {
    ErrorCode first = ErrorCode::None;
    const auto keep = [&first](const Result<void>& result) noexcept {
        if (!result && first == ErrorCode::None) {
            first = result.Error();
        }
    };
    for (const Command& command : commands_) {
        switch (command.op) {
        case Op::SetPipeline:
            target.SetPipeline(PipelineHandle{command.first});
            break;
        case Op::SetVertexBuffers:
            target.SetVertexBuffers(
                command.a, Span<const graphics::VertexBufferBinding>(
                               static_cast<const graphics::VertexBufferBinding*>(command.data),
                               command.count));
            break;
        case Op::SetIndexBuffer:
            target.SetIndexBuffer(BufferHandle{command.first},
                                  static_cast<graphics::IndexFormat>(command.a), command.x);
            break;
        case Op::SetTexture:
            target.SetTexture(static_cast<graphics::ShaderStage>(command.a), command.b,
                              TextureHandle{command.first});
            break;
        case Op::ClearTexture:
            target.ClearTexture(static_cast<graphics::ShaderStage>(command.a), command.b);
            break;
        case Op::SetBufferView:
            target.SetBufferView(command.a, BufferViewHandle{command.first});
            break;
        case Op::SetDrawConstants:
            keep(target.SetDrawConstants(
                Span<const uint8>(static_cast<const uint8*>(command.data), command.count)));
            break;
        case Op::SetConstantBuffer:
            target.SetConstantBuffer(static_cast<graphics::ShaderStage>(command.a), command.b,
                                     graphics::ConstantBufferHandle{command.first});
            break;
        case Op::SetSampler:
            keep(target.SetSampler(static_cast<graphics::ShaderStage>(command.a), command.b,
                                   static_cast<const graphics::SamplerDesc*>(command.data)));
            break;
        case Op::SetConstantData:
            keep(target.SetConstantData(
                static_cast<graphics::ShaderStage>(command.a), command.b,
                Span<const uint8>(static_cast<const uint8*>(command.data), command.count)));
            break;
        case Op::Draw:
            target.Draw(command.a, command.b, command.c);
            break;
        case Op::DrawIndexed:
            target.DrawIndexed(command.a, command.b, command.c);
            break;
        case Op::DrawIndirect:
            target.DrawIndirect(BufferHandle{command.first}, command.x);
            break;
        case Op::DrawIndexedIndirect:
            target.DrawIndexedIndirect(BufferHandle{command.first}, command.x);
            break;
        case Op::Dispatch:
            target.Dispatch(command.a, command.b, command.c);
            break;
        case Op::DispatchIndirect:
            target.DispatchIndirect(BufferHandle{command.first}, command.x);
            break;
        case Op::SetWritableBufferView:
            target.SetWritableBufferView(command.a, BufferViewHandle{command.first});
            break;
        case Op::SetWritableTexture:
            target.SetWritableTexture(command.a, TextureHandle{command.first});
            break;
        case Op::SetViewport:
            target.SetViewport(command.viewport);
            break;
        case Op::SetScissor:
            target.SetScissor(command.scissor);
            break;
        case Op::SetStencilReference:
            target.SetStencilReference(command.a);
            break;
        case Op::CopyBuffer:
            keep(target.CopyBuffer(BufferHandle{command.first}, command.x,
                                   BufferHandle{command.second}, command.y, command.z));
            break;
        case Op::CopyTexture:
            keep(target.CopyTexture(TextureHandle{command.first}, TextureHandle{command.second}));
            break;
        case Op::CopyTextureRegion:
            keep(target.CopyTextureRegion(
                TextureHandle{command.first}, TextureHandle{command.second},
                *static_cast<const graphics::TextureCopyRegion*>(command.data)));
            break;
        case Op::ClearWritableBufferView:
            keep(target.ClearWritableBufferView(BufferViewHandle{command.first}, command.a));
            break;
        case Op::CopyPassTarget:
            keep(target.CopyPassTarget(TextureHandle{command.first}));
            break;
        case Op::BuildBottomLevels:
            keep(target.BuildBottomLevels(Span<const graphics::BottomLevelBuild>(
                static_cast<const graphics::BottomLevelBuild*>(command.data), command.count)));
            break;
        case Op::BuildTopLevel:
            keep(target.BuildTopLevel(*static_cast<const graphics::TopLevelBuild*>(command.data)));
            break;
        case Op::Transition:
            target.Transition(Span<const ResourceTransition>(
                static_cast<const ResourceTransition*>(command.data), command.count));
            break;
        case Op::PushMarker:
            target.PushMarker(StringView(static_cast<const char*>(command.data), command.count));
            break;
        case Op::PopMarker:
            target.PopMarker();
            break;
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

} // namespace rocks::render::detail
