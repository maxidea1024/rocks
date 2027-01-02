#include <Graphics/ShaderBindings.h>
#include <RenderBase/ComputeDispatch.h>
#include <TextureGraphGpu/TextureGraphGpuRunner.h>
#include <TextureGraphGpu/TextureGraphShaderTypes.h>

// 텍스처 그래프의 GPU 실행이다(Docs/Design/TextureGraph.ko.md 6.4절).
namespace rocks::texturegraph {

namespace {

using graphics::PixelFormatCaps;
using graphics::ResourceAccess;

// 셰이더의 TextureGraphNodeConstants와 같은 배치다.
struct NodeConstants {
    uint32 pass[4];
    uint32 words[TexturePassWords];
    LinearColor colors[TexturePassInputs];
};

static_assert(sizeof(NodeConstants) == 128, "NodeConstants must match TextureGraphNodeConstants");

constexpr StringView InputNames[TexturePassInputs] = {"TextureGraphInput0", "TextureGraphInput1",
                                                      "TextureGraphInput2", "TextureGraphInput3"};
constexpr uint32 GroupSide = 8;

Span<const uint8> BytesOf(const TextureImage& image) noexcept {
    const Span<const LinearColor> texels = image.Texels();
    return Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                             texels.Size() * sizeof(LinearColor));
}

graphics::ResourceTransition TransitionTo(graphics::TextureHandle texture,
                                          ResourceAccess after) noexcept {
    graphics::ResourceTransition transition;
    transition.texture = texture;
    transition.after = after;
    return transition;
}

} // namespace

TextureGraphGpuRunner::TextureGraphGpuRunner(Allocator& allocator,
                                             graphics::Device& device) noexcept
    : allocator_(allocator), device_(device), textures_(allocator) {
}

TextureGraphGpuRunner::~TextureGraphGpuRunner() noexcept {
    ReleaseTextures();
}

bool TextureGraphGpuRunner::CanRun(const graphics::Device& device) noexcept {
    const graphics::Backend backend = device.Info().backend;
    const bool hasShaders = backend == graphics::Backend::D3D12 ||
                            backend == graphics::Backend::Vulkan ||
                            backend == graphics::Backend::Metal;
    return hasShaders && graphics::HasPixelFormatCaps(
                             device.GetPixelFormatCaps(graphics::PixelFormat::RGBA32Float),
                             PixelFormatCaps::Sampled | PixelFormatCaps::RenderTarget |
                                 PixelFormatCaps::StorageWrite);
}

void TextureGraphGpuRunner::ReleaseTextures() noexcept {
    for (const PooledTexture& pooled : textures_) {
        device_.Retire(pooled.writeView);
        device_.Retire(pooled.texture);
    }

    textures_.Reset();
}

Result<TextureGraphGpuRunner::Family>
TextureGraphGpuRunner::PrepareFamily(TextureShaderFamily family, render::ShaderSet& shaders,
                                     render::PipelineCache& pipelines) noexcept {
    using Prepared = Result<Family>;
    auto entry = shaders.FindEntry(TextureGraphNodeComputeType.hash, shader::NoVertexInputType,
                                   static_cast<uint32>(family));
    if (!entry) {
        return Prepared::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (layout == nullptr) {
        return Prepared::Failure(ErrorCode::NotFound);
    }

    Family prepared;
    for (usize at = 0; at < TexturePassInputs; ++at) {
        // 묶음에 따라 읽지 않는 입력은 컴파일러가 지운다.
        if (auto slot = graphics::FindTextureSlot(*layout, InputNames[at])) {
            prepared.inputSlots[at] = slot.Value();
        }
    }

    render::ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry.Value();
    request.state.drawConstantBytes = sizeof(NodeConstants);
    request.state.bindings.writableTextures[0] = "TextureGraphResult";
    auto pipeline = pipelines.FindOrCreate(request);
    if (!pipeline) {
        return Prepared::Failure(pipeline.Error());
    }

    prepared.pipeline = pipeline.Value();
    return Prepared::Success(prepared);
}

Result<usize> TextureGraphGpuRunner::AcquireTexture(uint32 width, uint32 height) noexcept {
    using Acquired = Result<usize>;
    for (usize at = 0; at < textures_.Size(); ++at) {
        PooledTexture& pooled = textures_[at];
        if (!pooled.used && pooled.width == width && pooled.height == height) {
            pooled.used = true;
            return Acquired::Success(at);
        }
    }

    // 만든 뒤에 목록에 넣지 못하는 일이 없게 자리를 먼저 잡는다.
    if (auto added = textures_.TryPushBack(PooledTexture{}); !added) {
        return Acquired::Failure(added.Error());
    }

    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = graphics::PixelFormat::RGBA32Float;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto texture = device_.CreateTexture(desc, {});
    if (!texture) {
        (void)textures_.TryPopBack();
        return Acquired::Failure(texture.Error());
    }

    graphics::TextureViewDesc writable;
    writable.mipCount = 1;
    writable.access = graphics::ViewAccess::ReadWrite;
    auto view = device_.CreateTextureView(texture.Value(), writable);
    if (!view) {
        device_.Retire(texture.Value());
        (void)textures_.TryPopBack();
        return Acquired::Failure(view.Error());
    }

    textures_.Last() = {.texture = texture.Value(),
                        .writeView = view.Value(),
                        .width = width,
                        .height = height,
                        .used = true};
    return Acquired::Success(textures_.Size() - 1);
}

Result<void> TextureGraphGpuRunner::UploadImages(const TextureGraphProgram& program,
                                                 Array<usize>& targets) noexcept {
    for (usize at = 0; at < program.passes.Size(); ++at) {
        const TextureGraphPass& pass = program.passes[at];
        if (pass.kernel != TextureShaderKernel::Upload) {
            continue;
        }

        auto acquired = AcquireTexture(pass.width, pass.height);
        if (!acquired) {
            return Result<void>::Failure(acquired.Error());
        }

        targets[at] = acquired.Value();
        auto uploaded = device_.UpdateTexture(textures_[acquired.Value()].texture, 0,
                                              BytesOf(program.images[pass.image]));
        if (!uploaded) {
            return uploaded;
        }
    }

    return Result<void>::Success();
}

Result<void> TextureGraphGpuRunner::RecordPass(graphics::CommandContext& commands,
                                               const TextureGraphPass& pass, const Family& family,
                                               Span<const usize> targets,
                                               const PooledTexture& target) noexcept {
    NodeConstants constants{};
    constants.pass[0] = pass.width;
    constants.pass[1] = pass.height;
    constants.pass[2] = TextureShaderIndexOf(pass.kernel);
    for (usize at = 0; at < TexturePassWords; ++at) {
        constants.words[at] = pass.words[at];
    }

    graphics::ResourceTransition transitions[TexturePassInputs + 1];
    usize transitionCount = 0;
    transitions[transitionCount++] = TransitionTo(target.texture, ResourceAccess::UavCompute);
    graphics::TextureHandle inputs[TexturePassInputs];
    for (usize at = 0; at < TexturePassInputs; ++at) {
        constants.colors[at] = pass.colors[at];
        if (pass.inputs[at] == IndexNone) {
            constants.pass[3] |= 1u << at;
            // 색 하나인 입력도 셰이더가 선언한 자리는 채운다. targets의 마지막이 그 텍스처다.
            inputs[at] = textures_[targets[targets.Size() - 1]].texture;
            continue;
        }

        inputs[at] = textures_[targets[pass.inputs[at]]].texture;
        transitions[transitionCount++] = TransitionTo(inputs[at], ResourceAccess::SrvCompute);
    }

    commands.Transition(Span<const graphics::ResourceTransition>(transitions, transitionCount));
    commands.SetPipeline(family.pipeline);
    for (usize at = 0; at < TexturePassInputs; ++at) {
        if (family.inputSlots[at] != IndexNone) {
            commands.SetTexture(graphics::ShaderStage::Compute,
                                static_cast<uint32>(family.inputSlots[at]), inputs[at]);
        }
    }

    commands.SetWritableTexture(0, target.writeView);
    if (auto bound = commands.SetDrawConstants(graphics::DrawConstantBytes(constants)); !bound) {
        return bound;
    }

    const render::ComputeGroupCount groups =
        render::GroupCountFor(pass.width, pass.height, 1, GroupSide, GroupSide, 1);
    commands.Dispatch(groups.x, groups.y, groups.z);
    return Result<void>::Success();
}

Result<void> TextureGraphGpuRunner::RecordPasses(const TextureGraphProgram& program,
                                                 const Family (&families)[TextureShaderFamilyCount],
                                                 Array<usize>& targets) noexcept {
    // 그림마다 마지막으로 읽는 계산이다. 그 뒤에는 같은 크기의 다른 그림이 텍스처를 이어 쓴다.
    Array<usize> lastReads(allocator_);
    if (auto sized = lastReads.TryResize(program.passes.Size()); !sized) {
        return sized;
    }

    for (usize at = 0; at < program.passes.Size(); ++at) {
        lastReads[at] = program.passes.Size();
        for (const usize input : program.passes[at].inputs) {
            if (input != IndexNone) {
                lastReads[input] = at;
            }
        }
    }

    auto frame = device_.BeginPass(graphics::PassDesc{});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    graphics::CommandContext& commands = *frame.Value();
    const graphics::ResourceTransition blank =
        TransitionTo(textures_[targets.Last()].texture, ResourceAccess::SrvCompute);
    commands.Transition(Span<const graphics::ResourceTransition>(&blank, 1));
    Result<void> recorded = Result<void>::Success();
    for (usize at = 0; at < program.passes.Size() && recorded; ++at) {
        const TextureGraphPass& pass = program.passes[at];
        if (pass.kernel == TextureShaderKernel::Upload) {
            continue;
        }

        auto acquired = AcquireTexture(pass.width, pass.height);
        if (!acquired) {
            recorded = Result<void>::Failure(acquired.Error());
            break;
        }

        targets[at] = acquired.Value();
        const Family& family = families[static_cast<usize>(TextureShaderFamilyOf(pass.kernel))];
        recorded = RecordPass(commands, pass, family, targets.View(), textures_[targets[at]]);
        for (const usize input : pass.inputs) {
            if (input != IndexNone && lastReads[input] == at) {
                textures_[targets[input]].used = false;
            }
        }
    }

    auto ended = device_.EndFrame();
    if (!recorded) {
        return recorded;
    }

    return ended ? Result<void>::Success() : Result<void>::Failure(ended.Error());
}

Result<TextureGraphGpuRunner::Pending>
TextureGraphGpuRunner::Submit(const TextureGraphProgram& program, render::ShaderSet& shaders,
                              render::PipelineCache& pipelines) noexcept {
    using Submitted = Result<Pending>;
    if (program.IsConstant()) {
        return Submitted::Failure(ErrorCode::InvalidArgument);
    }

    if (!CanRun(device_)) {
        return Submitted::Failure(ErrorCode::Unsupported);
    }

    if (shaders.State() != render::ShaderSetState::Ready) {
        return Submitted::Failure(ErrorCode::NotReady);
    }

    // 만들기에 실패할 수 있는 것은 기록을 시작하기 전에 모두 만든다.
    Family families[TextureShaderFamilyCount];
    for (const TextureGraphPass& pass : program.passes) {
        const TextureShaderFamily kind = TextureShaderFamilyOf(pass.kernel);
        if (kind == TextureShaderFamily::Upload ||
            !families[static_cast<usize>(kind)].pipeline.IsNull()) {
            continue;
        }

        auto prepared = PrepareFamily(kind, shaders, pipelines);
        if (!prepared) {
            return Submitted::Failure(prepared.Error());
        }

        families[static_cast<usize>(kind)] = prepared.Value();
    }

    for (PooledTexture& pooled : textures_) {
        pooled.used = false;
    }

    // 계산마다 결과를 둔 textures_의 색인이다. 마지막 하나는 색 하나인 입력 자리에 묶는
    // 텍스처다.
    Array<usize> targets(allocator_);
    if (auto sized = targets.TryResize(program.passes.Size() + 1); !sized) {
        return Submitted::Failure(sized.Error());
    }

    auto blank = AcquireTexture(1, 1);
    if (!blank) {
        return Submitted::Failure(blank.Error());
    }

    targets.Last() = blank.Value();
    if (auto uploaded = UploadImages(program, targets); !uploaded) {
        return Submitted::Failure(uploaded.Error());
    }

    if (auto recorded = RecordPasses(program, families, targets); !recorded) {
        return Submitted::Failure(recorded.Error());
    }

    const PooledTexture& result = textures_[targets[program.passes.Size() - 1]];
    auto request = device_.RequestReadback(result.texture);
    if (!request) {
        return Submitted::Failure(request.Error());
    }

    return Submitted::Success(
        {.readback = request.Value().handle, .width = result.width, .height = result.height});
}

Result<bool> TextureGraphGpuRunner::TryRead(const Pending& pending, TextureImage& out) noexcept {
    if (auto sized = out.TryAllocate(pending.width, pending.height); !sized) {
        Cancel(pending);
        return Result<bool>::Failure(sized.Error());
    }

    const Span<uint8> bytes(reinterpret_cast<uint8*>(out.Row(0)),
                            out.Texels().Size() * sizeof(LinearColor));
    auto read = device_.TryReadback(pending.readback, bytes);
    if (!read || read.Value()) {
        Cancel(pending);
    }

    return read;
}

void TextureGraphGpuRunner::Cancel(const Pending& pending) noexcept {
    device_.ReleaseReadback(pending.readback);
}

} // namespace rocks::texturegraph
