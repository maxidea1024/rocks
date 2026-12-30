#include "../Texture/BakeTextureSample.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"
#include "BakeMaterialEvalQuad.h"
#include "BakeMaterialTextureSlot.h"

#include <Core/Math/MathUtility.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

// 텍스처 표본이다(Docs/Design/Ignis 14.9.4절). 좌표·mip 수준·주소·filter는 표본 함수
// (BakeTextureSample.h)가, 샘플 종류 처리는 여기서 생성 원문(MaterialTexture.rsh
// MaterialProcess*Lookup)과 같은 식으로 한다. 공급은 텍스처 자료만 준다.
namespace rocks::bake_material {

namespace bake_eval_texture_file {

namespace {

using material::IrTextureGather;
using material::IrTextureKind;
using material::IrTextureMipMode;
using material::SamplerType;

// TextureSample 피연산자 자리다.
constexpr uint32 TextureOperand = 0;
constexpr uint32 CoordinateOperand = 1;
// Level·Bias 값 또는 ddx다.
constexpr uint32 MipOperand = 2;
constexpr uint32 GradientYOperand = 3;
// 미분 성분 수의 상한이다(cube·Texture3D).
constexpr uint32 MaxDerivatives = 3;
constexpr uint32 PlaneDerivatives = 2;
// mip bias를 자르는 범위다(D3D 샘플러 bias 범위).
constexpr double MinMipBias = -16.0;
constexpr double MaxMipBias = 15.99;

// TextureSample 값 하나의 표본 방식이다.
struct SampleMode {
    IrTextureMipMode mip = IrTextureMipMode::Implicit;
    IrTextureGather gather = IrTextureGather::None;
    SamplerType type = SamplerType::Color;
    uint32 coordinates = 0;
    uint32 derivatives = 0;
};

// quad 미분을 쓰는 표본인지다(gather는 mip 0을 읽는다).
bool UsesQuad(const SampleMode& mode) noexcept {
    return mode.gather == IrTextureGather::None &&
           (mode.mip == IrTextureMipMode::Implicit || mode.mip == IrTextureMipMode::Bias);
}

bake_texture::BakeTextureSampler SamplerOf(const bake_texture::BakeTexture& texture,
                                           uint64 source) noexcept {
    switch (static_cast<material::IrSamplerSource>(source)) {
    case material::IrSamplerSource::SharedWrap:
        return bake_texture::SharedBakeTextureSampler(TextureAddress::Wrap);
    case material::IrSamplerSource::SharedClamp:
        return bake_texture::SharedBakeTextureSampler(TextureAddress::Clamp);
    case material::IrSamplerSource::Own:
        break;
    }

    return texture.sampler;
}

// 좌표의 quad 미분이다. 정점 묶음에는 quad가 없어 부르지 않는다.
void QuadDerivative(const BakeMaterialSlot& coordinates, uint32 lane, bool horizontal, uint32 count,
                    float* out) noexcept {
    const EvalQuadPair pair = EvalQuadPairOf(lane, horizontal);
    const uint32* first = coordinates.Lane(pair.first);
    const uint32* second = coordinates.Lane(pair.second);
    for (uint32 component = 0; component < count; ++component) {
        out[component] = EvalFloat(second[component]) - EvalFloat(first[component]);
    }
}

void ReadFloats(const uint32* words, uint32 count, float* out) noexcept {
    for (uint32 component = 0; component < count; ++component) {
        out[component] = EvalFloat(words[component]);
    }
}

// 칸 하나의 mip 수준이다(14.9.4절 "mip 방식"). 정점 묶음의 Implicit은 0이다(근사 IGN021).
double LodOf(const BakeMaterialEvalContext& context, const material::IrValue& value,
             const bake_texture::BakeTexture& texture, const SampleMode& mode,
             const float* coordinates, uint32 lane) noexcept {
    if (mode.mip == IrTextureMipMode::Level) {
        return EvalFloat(context.Operand(value, MipOperand).Lane(lane)[0]);
    }

    float ddx[MaxDerivatives] = {};
    float ddy[MaxDerivatives] = {};
    if (mode.mip == IrTextureMipMode::Gradient) {
        ReadFloats(context.Operand(value, MipOperand).Lane(lane), mode.derivatives, ddx);
        ReadFloats(context.Operand(value, GradientYOperand).Lane(lane), mode.derivatives, ddy);
        return bake_texture::BakeTextureLod(texture, coordinates, ddx, ddy);
    }

    double lod = 0.0;
    if (context.batch->HasQuads()) {
        const BakeMaterialSlot& source = context.Operand(value, CoordinateOperand);
        QuadDerivative(source, lane, true, mode.derivatives, ddx);
        QuadDerivative(source, lane, false, mode.derivatives, ddy);
        lod = bake_texture::BakeTextureLod(texture, coordinates, ddx, ddy);
    }

    if (mode.mip != IrTextureMipMode::Bias) {
        return lod;
    }

    const double bias = EvalFloat(context.Operand(value, MipOperand).Lane(lane)[0]);
    return lod + math::Clamp(bias, MinMipBias, MaxMipBias);
}

// 노멀맵 풀기다(MaterialUnpackNormalMap).
LinearColor UnpackNormal(const LinearColor& color) noexcept {
    const float x = color.r * 2.0f - 1.0f;
    const float y = color.g * 2.0f - 1.0f;
    const float squared = EvalSaturate(1.0f - (x * x + y * y));
    return LinearColor(x, y, platform::PlatformMath::Sqrt(squared), 1.0f);
}

// 샘플 종류 처리다(가상 종류는 대응하는 일반 종류와 같다). 빌드 값은 sRGB를 이미 풀었으므로
// Grayscale의 수동 근사(MATERIAL_MANUAL_GRAYSCALE_SRGB)는 하지 않는다(결정 IGD45).
LinearColor Process(SamplerType type, const LinearColor& color) noexcept {
    switch (type) {
    case SamplerType::Grayscale:
    case SamplerType::Alpha:
    case SamplerType::DistanceFieldFont:
    case SamplerType::LinearGrayscale:
    case SamplerType::VirtualGrayscale:
    case SamplerType::VirtualAlpha:
    case SamplerType::VirtualLinearGrayscale:
        return LinearColor(color.r, color.r, color.r, color.r);
    case SamplerType::Normal:
    case SamplerType::VirtualNormal:
        return UnpackNormal(color);
    case SamplerType::Color:
    case SamplerType::Masks:
    case SamplerType::LinearColor:
    case SamplerType::Data:
    case SamplerType::External:
    case SamplerType::VirtualColor:
    case SamplerType::VirtualMasks:
    case SamplerType::VirtualLinearColor:
        break;
    }

    return color;
}

} // namespace

} // namespace bake_eval_texture_file

Result<void> OpTexture(const BakeMaterialEvalContext& context, const material::IrValue& value,
                       BakeMaterialSlot out) noexcept {
    const uint32 slot = BakeTextureSlotOf(value);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        out.Lane(lane)[0] = slot;
    }

    return Result<void>::Success();
}

Result<void> OpResidentTextureMip(const BakeMaterialEvalContext& context,
                                  const material::IrValue& value, BakeMaterialSlot out) noexcept {
    // 피연산자 [텍스처, 논리 크기, mip]이다. 굽는 텍스처는 원본의 모든 mip을 가지므로 셰이더의 식
    // (MaterialResidentTextureMip)에서 빼는 수가 0이다.
    constexpr uint32 ResidentMipOperand = 2;
    const BakeMaterialSlot& source = context.Operand(value, ResidentMipOperand);
    const bool level = value.immediate[0] == static_cast<uint64>(material::IrResidentMip::Level);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const float mip = EvalFloat(source.Lane(lane)[0]);
        out.Lane(lane)[0] = EvalBits(level && !(mip > 0.0f) ? 0.0f : mip);
    }

    return Result<void>::Success();
}

Result<void> OpTextureSample(const BakeMaterialEvalContext& context, const material::IrValue& value,
                             BakeMaterialSlot out) noexcept {
    using namespace bake_eval_texture_file;
    const material::IrValue& operand = context.OperandValue(value, TextureOperand);
    if (operand.op != material::IrOp::Texture) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 slot = context.Operand(value, TextureOperand).Lane(0)[0];
    const bake_texture::BakeTexture* texture = context.inputs->Texture(slot);
    const IrTextureKind kind = operand.type.texture;
    if (texture == nullptr || texture->mips.IsEmpty() || texture->kind != kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SampleMode mode;
    mode.type = static_cast<SamplerType>(value.immediate[0]);
    mode.mip = static_cast<IrTextureMipMode>(value.immediate[1]);
    mode.gather = static_cast<IrTextureGather>(value.immediate[3] & material::IrTextureGatherMask);
    mode.coordinates = context.OperandValue(value, CoordinateOperand).type.components;
    mode.derivatives = kind == IrTextureKind::Texture2D || kind == IrTextureKind::Texture2DArray
                           ? PlaneDerivatives
                           : MaxDerivatives;
    // 번역이 정점 단계의 미분 표본을 Level로 바꾸거나 거부하고, 굽지 않는 decal에만 decal 표본을
    // 만든다. Texture3D에는 gather가 없다.
    const bool vertexStage = context.stage != nullptr && context.stage->vertexStage;
    const bool decal = ((value.immediate[3] >> material::IrTextureDecalShift) & 1u) != 0;
    const bool gathers = mode.gather != IrTextureGather::None;
    if ((vertexStage && UsesQuad(mode)) || decal || (gathers && kind == IrTextureKind::Texture3D)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bake_texture::BakeTextureSampler sampler = SamplerOf(*texture, value.immediate[2]);
    const BakeMaterialSlot& source = context.Operand(value, CoordinateOperand);
    const uint32 lanes = context.Lanes(out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        float coordinates[bake_texture::MaxBakeTextureCoordinates] = {};
        ReadFloats(source.Lane(lane), mode.coordinates, coordinates);
        LinearColor color;
        if (gathers) {
            const uint32 channel =
                static_cast<uint32>(mode.gather) - static_cast<uint32>(IrTextureGather::Red);
            color = bake_texture::GatherBakeTexture(*texture, sampler, coordinates, channel);
        } else {
            const double lod = LodOf(context, value, *texture, mode, coordinates, lane);
            color = bake_texture::SampleBakeTexture(*texture, sampler, coordinates, lod);
        }

        const LinearColor processed = Process(mode.type, color);
        uint32* result = out.Lane(lane);
        result[0] = EvalBits(processed.r);
        result[1] = EvalBits(processed.g);
        result[2] = EvalBits(processed.b);
        result[3] = EvalBits(processed.a);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
