#include <Renderer/PostColorGpu.h>

#include "ComputeParametersPass.h"
#include "PostColorValues.h"
#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderData/PostSettings.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/ColorShaderParameters.h>
#include <RendererShaders/ColorShaderParameters.shaderparams.h>
#include <RendererShaders/ColorShaderTypes.h>

// 톤 매핑 LUT pass(Docs/Design/Renderer 51.8절 PP5a)다.
namespace rocks::render {

namespace {

using post_pass::BilinearSampler;
using post_pass::OpenPass;
using post_pass::PassTarget;

TraceScopeName CombineLutPassName("Renderer.CombineLut");
TraceScopeName AcesOutputLutPassName("Renderer.AcesOutputLut");

// LUT CS group의 한 변(thread)이다.
constexpr uint32 LutGroupSide = 4;
constexpr int32 AcesVersion2 = 2;
// ACES 장면 배율이 맞춰진 paper white(nit)다.
constexpr float ReferencePaperWhite = 203.0f;

graphics::PipelineBindingNames CombineBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "combineLutTarget";
    return names;
}

graphics::PipelineBindingNames AcesBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "acesLutTarget";
    return names;
}

ComputeGroupCount LutGroups(uint32 size) noexcept {
    return GroupCountFor(size, size, size, LutGroupSide, LutGroupSide, LutGroupSide);
}

// 남는 자리에 묶는 상수 텍스처의 형식(RGBA32Float)은 보간하지 못하는 장치가 있다.
SamplerOverride GradingSampler(bool used) noexcept {
    SamplerOverride sampler = BilinearSampler(graphics::AddressMode::Clamp);
    sampler.desc.filter = used ? sampler.desc.filter : graphics::Filter::Point;
    return sampler;
}

// float 넷짜리 texel을 담은 2D 텍스처를 올린다.
Result<GraphTexture> UploadFloats(RenderGraph& graph, uint32 width, uint32 height,
                                  Span<const uint8> bytes, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = graphics::PixelFormat::RGBA32Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, bytes); !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<Span<color_lut::Value>> AllocateValues(RenderGraph& graph, uint32 count) noexcept {
    return graph.Arena().TryNewArray<color_lut::Value>(count);
}

Result<GraphTexture> UploadValues(RenderGraph& graph, Span<const color_lut::Value> values,
                                  const char* name) noexcept {
    return UploadFloats(graph, static_cast<uint32>(values.Size()), 1,
                        Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                          values.Size() * sizeof(color_lut::Value)),
                        name);
}

Result<PassTarget> CreateLut(RenderGraph& graph, uint32 size, const char* name) noexcept {
    using ResultType = Result<PassTarget>;
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = size;
    desc.height = size;
    desc.depth = size;
    desc.format = ColorLutFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto view = graph.CreateTextureView(texture.Value(), viewDesc);
    if (!view) {
        return ResultType::Failure(view.Error());
    }

    PassTarget target;
    target.texture = texture.Value();
    target.write = view.Value();
    return ResultType::Success(target);
}

bool UsesHdrSignal(const PostColorInputs& inputs) noexcept {
    return inputs.output.encoding == DisplayEncoding::Hdr;
}

// ACES 2.0으로 낼 것인가다. Filmic 색을 HDR 화면으로 옮기는 것은 고른 판과 상관없이 2.0이다.
bool UsesAces2(const PostColorInputs& inputs, bool aces) noexcept {
    return inputs.settings.acesVersion == AcesVersion2 || !aces;
}

AcesDisplay DisplayOf(const ViewDisplayOutput& output) noexcept {
    AcesDisplay display;
    if (output.encoding == DisplayEncoding::Hdr) {
        display.peakNits = output.peakNits;
        display.limiting = output.limiting;
        display.output = ColorGamut::Rec2020;
    } else if (!IsFloatDisplayOutput(output)) {
        display.limiting = GamutChromaticities(output.gamut);
        display.output = output.gamut;
    }

    return display;
}

// ACES 출력 변환 LUT다. SDR 화면이면 sRGB 신호, HDR 화면이면 PQ 신호다. aces가 거짓이면 칸은 SDR로
// 톤 매핑한 색이다.
Result<GraphTexture> AddAcesOutputLut(RenderGraph& graph, PipelineCache& cache,
                                      const PostColorShaders& opened, const PostColorInputs& inputs,
                                      bool aces) noexcept {
    using ResultType = Result<GraphTexture>;
    const bool hdr = UsesHdrSignal(inputs);
    const bool version2 = UsesAces2(inputs, aces);
    // 역변환이 준 장면 색에는 배율이 이미 들어 있다.
    float multiplier = aces ? inputs.settings.acesSceneColorMultiplier : 1.0f;
    if (version2 && hdr) {
        multiplier *= inputs.output.paperWhiteNits / ReferencePaperWhite;
    }

    const AcesDisplay display = DisplayOf(inputs.output);
    auto values =
        AllocateValues(graph, version2 ? color_lut::Aces2ValueCount : color_lut::Aces1ValueCount);
    if (!values) {
        return ResultType::Failure(values.Error());
    }

    if (version2) {
        color_lut::FillAces2Values(MakeAces2Constants(display), multiplier, values.Value());
    } else {
        const Aces1ToneCurve curve =
            hdr ? MakeAces1ToneCurve(inputs.output.minNits, inputs.output.middleNits,
                                     inputs.output.peakNits)
                : MakeAces1ToneCurve(DefaultAces1MinNits, DefaultAces1MiddleNits,
                                     DefaultAces1MaxNits);
        color_lut::FillAces1Values(curve, display.output, multiplier,
                                   inputs.settings.acesGamutCompression, values.Value());
    }

    auto valuesTexture = UploadValues(graph, values.Value(), "AcesOutputLutValues");
    if (!valuesTexture) {
        return valuesTexture;
    }

    // ACES 1.3은 표를 읽지 않는다.
    GraphTexture tables = valuesTexture.Value();
    if (version2) {
        (void)inputs.acesTables->Update(display);
        const Span<const float> texels = inputs.acesTables->Texels();
        auto uploaded =
            UploadFloats(graph, AcesTransformTables::Width, AcesTransformTables::Height,
                         Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                           texels.Size() * sizeof(float)),
                         "AcesTransformTables");
        if (!uploaded) {
            return uploaded;
        }

        tables = uploaded.Value();
    }

    const uint32 size = static_cast<uint32>(inputs.settings.innerLutSize);
    auto target = CreateLut(graph, size, "AcesOutputLut");
    auto* parameters = graph.AllocateParameters<AcesOutputLutParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->acesLutValues.texture = valuesTexture.Value();
    parameters->acesLutTables.texture = tables;
    parameters->acesLutTarget.view = target.Value().write;
    AcesOutputLutConstants constants{};
    constants.acesLutOptions = {static_cast<int32>(size), hdr ? 1 : 0, aces ? 0 : 1, 0};
    const PostShaderPass& pass = version2 ? opened.acesOutput2 : opened.acesOutput1;
    if (auto added = AddComputeParametersPass(
            graph, cache, *opened.shaderSet, pass.entry, *pass.map, AcesBindingNames(), parameters,
            &constants, LutGroups(size), AcesOutputLutPassName, "ACES output lookup table");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

const char* ValidateInputs(const PostColorShaders& opened, const PostSettings& settings,
                           const PostColorInputs& inputs, bool inner, bool aces) noexcept {
    if (!opened.IsOpen()) {
        return "the color lookup table shaders are not open";
    }

    if (inputs.lutCount > GradingLutSelection::MaxLuts) {
        return "too many color grading lookup textures";
    }

    for (uint32 index = 0; index < inputs.lutCount; ++index) {
        // 세제곱표를 펼친 것이라 한 변이 2는 되어야 한다.
        if (inputs.luts[index].texture.IsNull() || inputs.luts[index].height < 2) {
            return "a color grading lookup texture is missing";
        }
    }

    if (inner && UsesAces2(inputs, aces) && inputs.acesTables == nullptr) {
        return "ACES 2.0 needs its transform tables";
    }

    if (const char* reason = ValidateDisplayOutput(inputs.output); reason != nullptr) {
        return reason;
    }

    return ValidateColorSettings(inputs.settings, inputs.fade, settings.color);
}

} // namespace

Result<void> OpenPostColor(Allocator& allocator, ShaderSet& shaders,
                           PostColorShaders& out) noexcept {
    auto combine =
        OpenPass(allocator, shaders, CombineLutComputeType, 0,
                 shader::ShaderParameterLayoutOf<CombineLutParameters>(), CombineBindingNames());
    if (!combine) {
        return Result<void>::Failure(combine.Error());
    }

    const shader::ShaderParameterLayout& acesLayout =
        shader::ShaderParameterLayoutOf<AcesOutputLutParameters>();
    auto aces1 =
        OpenPass(allocator, shaders, AcesOutputLut1ComputeType, 0, acesLayout, AcesBindingNames());
    if (!aces1) {
        return Result<void>::Failure(aces1.Error());
    }

    auto aces2 =
        OpenPass(allocator, shaders, AcesOutputLut2ComputeType, 0, acesLayout, AcesBindingNames());
    if (!aces2) {
        return Result<void>::Failure(aces2.Error());
    }

    out.shaderSet = &shaders;
    out.combineLut = Move(combine.Value());
    out.acesOutput1 = Move(aces1.Value());
    out.acesOutput2 = Move(aces2.Value());
    return Result<void>::Success();
}

Result<PostColorOutputs> AddColorLutPasses(RenderGraph& graph, PipelineCache& cache,
                                           const PostColorShaders& opened,
                                           const PostSettings& settings,
                                           const PostColorInputs& inputs) noexcept {
    using ResultType = Result<PostColorOutputs>;
    const bool aces = EffectiveTonemappingMethod(settings.color, inputs.settings) ==
                      TonemappingMethod::StandardAces;
    // 톤 곡선이 없는 출력은 ACES를 고르지 않는다. HDR 화면은 filmic도 출력 변환이 필요하다.
    const bool inner = inputs.output.encoding != DisplayEncoding::LinearNoToneCurve &&
                       (aces || UsesHdrSignal(inputs));
    if (const char* reason = ValidateInputs(opened, settings, inputs, inner, aces);
        reason != nullptr) {
        Log::Error(LogRenderer, "Renderer color lookup table inputs are not valid: {Reason}",
                   reason);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    PostColorOutputs outputs;
    outputs.size = static_cast<uint32>(inputs.settings.lutSize);
    outputs.pqShaper = inputs.settings.lutShaper == 1;
    GraphTexture innerLut;
    if (inner) {
        auto lut = AddAcesOutputLut(graph, cache, opened, inputs, aces);
        if (!lut) {
            return ResultType::Failure(lut.Error());
        }

        outputs.acesLut = lut.Value();
        innerLut = lut.Value();
    } else {
        auto empty = post_pass::AddEmptyTexture(graph, 1, ColorLutFormat, "AcesOutputLutEmpty",
                                                graphics::TextureDimension::Texture3D);
        if (!empty) {
            return ResultType::Failure(empty.Error());
        }

        innerLut = empty.Value();
    }

    auto values = AllocateValues(graph, color_lut::ValueCount);
    if (!values) {
        return ResultType::Failure(values.Error());
    }

    color_lut::FillCombineValues(settings, inputs, values.Value());
    auto valuesTexture = UploadValues(graph, values.Value(), "CombineLutValues");
    auto target = CreateLut(graph, outputs.size, "PostCombinedLut");
    auto* parameters = graph.AllocateParameters<CombineLutParameters>();
    if (!valuesTexture || !target || parameters == nullptr) {
        return ResultType::Failure(!valuesTexture ? valuesTexture.Error()
                                   : !target      ? target.Error()
                                                  : ErrorCode::OutOfMemory);
    }

    parameters->combineLutValues.texture = valuesTexture.Value();
    parameters->combineLutInner.texture = innerLut;
    parameters->combineLutTarget.view = target.Value().write;
    GraphTexture grading[GradingLutSelection::MaxLuts];
    for (uint32 index = 0; index < GradingLutSelection::MaxLuts; ++index) {
        // 남는 자리는 셰이더가 읽지 않는다.
        grading[index] =
            index < inputs.lutCount ? inputs.luts[index].texture : valuesTexture.Value();
    }

    parameters->combineLutGrading0.texture = grading[0];
    parameters->combineLutGrading0.sampler = GradingSampler(inputs.lutCount > 0);
    parameters->combineLutGrading1.texture = grading[1];
    parameters->combineLutGrading1.sampler = GradingSampler(inputs.lutCount > 1);
    parameters->combineLutGrading2.texture = grading[2];
    parameters->combineLutGrading2.sampler = GradingSampler(inputs.lutCount > 2);
    parameters->combineLutGrading3.texture = grading[3];
    parameters->combineLutGrading3.sampler = GradingSampler(inputs.lutCount > 3);
    CombineLutConstants constants{};
    constants.combineLutOptions = {static_cast<int32>(outputs.size), inputs.settings.lutShaper,
                                   aces ? 1 : 0, static_cast<int32>(inputs.lutCount)};
    if (auto added = AddComputeParametersPass(
            graph, cache, *opened.shaderSet, opened.combineLut.entry, *opened.combineLut.map,
            CombineBindingNames(), parameters, &constants, LutGroups(outputs.size),
            CombineLutPassName, "color lookup table");
        !added) {
        return ResultType::Failure(added.Error());
    }

    outputs.lut = target.Value().texture;
    return ResultType::Success(outputs);
}

} // namespace rocks::render
