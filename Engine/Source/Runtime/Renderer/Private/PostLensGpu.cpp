#include <Renderer/PostLensGpu.h>

#include "ComputeParametersPass.h"
#include "PostLensFlarePasses.h"
#include "PostPassHelpers.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostUpscale.h>
#include <RendererShaders/LensShaderParameters.shaderparams.h>

// 렌즈·필름 pass(Docs/Design/Renderer 51.7절 PP4)다.
namespace rocks::render {

namespace {

using post_pass::CreateTarget;
using post_pass::GroupsOf;
using post_pass::OpenPass;

TraceScopeName FilmGrainReducePassName("Renderer.FilmGrainReduce");

// CS 하나가 출력 texel 하나에 더하는 입력의 한 변이다.
constexpr int32 GrainReduceSide = 8;
// grain 텍스처의 texel 하나가 픽셀 하나가 되는 화면 폭이다(UE).
constexpr float GrainScreenWidth = 1920.0f;
// 0으로 나누지 않게 하는 크기 하한이다(UE).
constexpr float MinLensScale = 0.001f;
constexpr float ScreenHalf = 0.5f;
constexpr uint32 GrainHaltonBaseX = 2;
constexpr uint32 GrainHaltonBaseY = 3;

graphics::PipelineBindingNames FilmGrainReduceBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "filmGrainReduceTarget";
    return names;
}

float SafeInverse(float value) noexcept {
    return 1.0f / math::Max(value, MinLensScale);
}

} // namespace

Result<void> OpenPostLens(Allocator& allocator, ShaderSet& shaders, PostLensShaders& out) noexcept {
    PostLensShaders opened;
    auto reduce = OpenPass(allocator, shaders, FilmGrainReduceComputeType, 0,
                           shader::ShaderParameterLayoutOf<FilmGrainReduceParameters>(),
                           FilmGrainReduceBindingNames());
    if (!reduce) {
        return Result<void>::Failure(reduce.Error());
    }

    opened.filmGrainReduce = Move(reduce.Value());
    if (auto flares = OpenLensFlarePasses(allocator, shaders, opened); !flares) {
        return flares;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<PostLensTexture> AddBuiltinFilmGrain(RenderGraph& graph) noexcept {
    using ResultType = Result<PostLensTexture>;
    auto pixels = graph.Arena().TryNewArray<uint8>(BuiltinFilmGrainBytes);
    if (!pixels) {
        return ResultType::Failure(pixels.Error());
    }

    (void)MakeBuiltinFilmGrain(pixels.Value());
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(BuiltinFilmGrainSize);
    desc.height = static_cast<uint32>(BuiltinFilmGrainSize);
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "BuiltinFilmGrain");
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, pixels.Value()); !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    PostLensTexture result;
    result.texture = texture.Value();
    result.size = IntVec2(BuiltinFilmGrainSize, BuiltinFilmGrainSize);
    return ResultType::Success(result);
}

Result<GraphTexture> AddFilmGrainSumPasses(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const PostLensShaders& opened,
                                           const PostLensTexture& grain) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || !grain.Present()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    GraphTexture source = grain.texture;
    IntVec2 size = grain.size;
    // 1 × 1 텍스처도 한 번은 돌아 결과 형식이 늘 같다.
    do {
        const IntVec2 reduced((size.x + GrainReduceSide - 1) / GrainReduceSide,
                              (size.y + GrainReduceSide - 1) / GrainReduceSide);
        auto target = CreateTarget(graph, true, reduced, FilmGrainSumFormat, "FilmGrainSum");
        auto* parameters = graph.AllocateParameters<FilmGrainReduceParameters>();
        if (!target || parameters == nullptr) {
            return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
        }

        parameters->filmGrainReduceSource.texture = source;
        parameters->filmGrainReduceTarget.view = target.Value().write;
        FilmGrainReduceConstants constants{};
        constants.grainReduceSizes = {size.x, size.y, reduced.x, reduced.y};
        const PostShaderPass& pass = opened.filmGrainReduce;
        if (auto added = AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                                  FilmGrainReduceBindingNames(), parameters,
                                                  &constants, GroupsOf(reduced),
                                                  FilmGrainReducePassName, "film grain reduce");
            !added) {
            return ResultType::Failure(added.Error());
        }

        source = target.Value().texture;
        size = reduced;
    } while (size.x > 1 || size.y > 1);

    return ResultType::Success(source);
}

VignetteSpace ComputeVignetteSpace(VignetteType type, IntVec2 viewSize) noexcept {
    const double width = static_cast<double>(viewSize.x);
    const double height = static_cast<double>(viewSize.y);
    VignetteSpace space;
    if (type == VignetteType::Texture) {
        space.scaleX = static_cast<float>(math::Min(width / height, 1.0));
        space.scaleY = -static_cast<float>(math::Min(height / width, 1.0));
        return space;
    }

    const double aspect = height / width;
    const double scale =
        platform::PlatformMath::Sqrt(2.0) / platform::PlatformMath::Sqrt(1.0 + aspect * aspect);
    space.scaleX = static_cast<float>(scale);
    space.scaleY = -static_cast<float>(aspect * scale);
    return space;
}

PostLensConstants MakePostLensConstants(const PostSettings& settings,
                                        const PostLensPlan& plan) noexcept {
    const PostLensSettings& lens = settings.lens;
    PostLensConstants constants{};
    constants.lensVignetteColor = {lens.vignetteColor[0], lens.vignetteColor[1],
                                   lens.vignetteColor[2], static_cast<float>(lens.vignetteType)};
    constants.lensVignetteShape = {
        lens.vignetteCenter[0] - ScreenHalf, lens.vignetteCenter[1] - ScreenHalf,
        SafeInverse(lens.vignetteSize[0]), SafeInverse(lens.vignetteSize[1])};
    constants.lensVignetteOptions = {lens.vignetteSoftness,
                                     static_cast<float>(math::Max(plan.vignette.size.x, 1)),
                                     static_cast<float>(math::Max(plan.vignette.size.y, 1)), 0.0f};
    const FringeScales fringe = ComputeFringeScales(lens);
    const bool fringeEnabled = lens.fringeIntensity > MinFringeIntensity;
    constants.lensFringe = {fringe.red, fringe.green, lens.fringeStartOffset,
                            fringeEnabled ? 1.0f : 0.0f};
    const bool grain = lens.filmGrainIntensity > 0.0f && plan.filmGrain.Present();
    constants.lensTint = {lens.sceneColorTint[0], lens.sceneColorTint[1], lens.sceneColorTint[2],
                          grain ? 1.0f : 0.0f};
    if (plan.hasBloom && settings.bloomIntensity > 0.0f && lens.bloomDirtMaskIntensity > 0.0f &&
        plan.bloomDirtMask.Present()) {
        const PostLensTexture& dirt = plan.bloomDirtMask;
        const float scale = lens.bloomDirtMaskIntensity / settings.bloomIntensity;
        const uint32 mip = NearestScreenMip(dirt.size, dirt.mips, plan.viewSize);
        constants.lensDirtTint = {lens.bloomDirtMaskTint[0] * scale,
                                  lens.bloomDirtMaskTint[1] * scale,
                                  lens.bloomDirtMaskTint[2] * scale, 1.0f};
        constants.lensDirtSize = {static_cast<float>(math::Max(dirt.size.x >> mip, 1)),
                                  static_cast<float>(math::Max(dirt.size.y >> mip, 1)),
                                  static_cast<float>(mip), 0.0f};
    }

    if (grain) {
        const float width = static_cast<float>(plan.filmGrain.size.x);
        const float height = static_cast<float>(plan.filmGrain.size.y);
        const float screenHeight = GrainScreenWidth * static_cast<float>(plan.viewSize.y) /
                                   static_cast<float>(plan.viewSize.x);
        const uint32 index =
            plan.frameIndex % static_cast<uint32>(math::Max(plan.filmGrainSequenceLength, 1));
        constants.lensGrainIntensity = {lens.filmGrainIntensity * lens.filmGrainIntensityShadows,
                                        lens.filmGrainIntensity * lens.filmGrainIntensityMidtones,
                                        lens.filmGrainIntensity * lens.filmGrainIntensityHighlights,
                                        0.0f};
        constants.lensGrainRange = {lens.filmGrainShadowsMax, lens.filmGrainHighlightsMin,
                                    lens.filmGrainHighlightsMax, 0.0f};
        constants.lensGrainUv = {GrainScreenWidth / width * SafeInverse(lens.filmGrainScale[0]),
                                 screenHeight / height * SafeInverse(lens.filmGrainScale[1]),
                                 static_cast<float>(PostHalton(index + 1, GrainHaltonBaseX)),
                                 static_cast<float>(PostHalton(index + 1, GrainHaltonBaseY))};
        constants.lensGrainSize = {width, height, width * height, 0.0f};
    }

    return constants;
}

Result<TonemapLens> PrepareTonemapLens(RenderGraph& graph, PipelineCache& cache,
                                       const PostSettings& settings, const PostLensInputs* lens,
                                       PostLensPlan plan, GraphTexture empty) noexcept {
    using ResultType = Result<TonemapLens>;
    TonemapLens out;
    for (GraphTexture& texture : out.textures) {
        texture = empty;
    }

    plan.bloomDirtMask = PostLensTexture{};
    plan.vignette = PostLensTexture{};
    plan.filmGrain = PostLensTexture{};
    if (lens != nullptr) {
        plan.filmGrainSequenceLength = lens->settings.filmGrainSequenceLength;
        plan.bloomDirtMask = lens->bloomDirtMask;
        plan.vignette = lens->vignette;
        if (settings.lens.filmGrainIntensity > 0.0f && lens->shaders != nullptr &&
            lens->shaders->IsOpen() && lens->shaderSet != nullptr) {
            plan.filmGrain = lens->filmGrain;
            if (!plan.filmGrain.Present()) {
                auto grain = AddBuiltinFilmGrain(graph);
                if (!grain) {
                    return ResultType::Failure(grain.Error());
                }

                plan.filmGrain = grain.Value();
            }

            auto sum = AddFilmGrainSumPasses(graph, cache, *lens->shaderSet, *lens->shaders,
                                             plan.filmGrain);
            if (!sum) {
                return ResultType::Failure(sum.Error());
            }

            out.textures[2] = plan.filmGrain.texture;
            out.textures[3] = sum.Value();
        }
    }

    if (plan.bloomDirtMask.Present()) {
        out.textures[0] = plan.bloomDirtMask.texture;
    }

    // 텍스처가 없는 Texture vignette는 흰 텍스처와 같다.
    if (settings.lens.vignetteType == VignetteType::Texture) {
        out.vignette = plan.vignette.Present();
        if (out.vignette) {
            out.textures[1] = plan.vignette.texture;
        }
    }

    out.constants = MakePostLensConstants(settings, plan);
    return ResultType::Success(out);
}

} // namespace rocks::render
