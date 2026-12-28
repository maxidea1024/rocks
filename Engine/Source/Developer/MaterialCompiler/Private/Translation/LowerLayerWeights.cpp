#include "CoordinateValues.h"
#include "LayerWeightValue.h"
#include "LoweringContext.h"
#include "MathValues.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

// 칠 layer weight의 번역이다(Docs/Design/Terrain 14.6.2절, UE
// FHLSLMaterialTranslator::StaticTerrainLayerWeight — HLSLMaterialTranslator.cpp:9032–9103). 정적
// 값이 준 weightmap 번호마다 dot(weightmap 샘플, layer mask)를 더한다. 두 파라미터는 그래프에
// 노드가 없어서 출처에 종류와 기본값을 함께 적는다.
namespace rocks::material::detail {

namespace {

// 지형 정점 입력이 weightmap UV를 넣는 텍스처 좌표 채널이다(UE StaticTerrainLayerWeight의
// TextureCoordinate(3)).
constexpr uint32 WeightmapTexCoordChannel = 3;
// 값을 넣기 전의 layer mask다(UE VectorParameter 기본값).
constexpr double DefaultLayerMask[MaxIrComponents] = {1.0, 0.0, 0.0, 0.0};
// 좌표를 옮기지 않는 weightmap 배치다(scale 1, bias 0).
constexpr double DefaultWeightmapUvScaleBias[MaxIrComponents] = {1.0, 1.0, 0.0, 0.0};
constexpr uint8 WeightmapUvScaleComponents[] = {0, 1};
constexpr uint8 WeightmapUvBiasComponents[] = {2, 3};
// 도달 판정 모드에서 없는 layer의 weight로 쓰는 UV 성분이다.
constexpr uint8 ReachableWeightComponents[] = {0};

// 만들어진 파라미터 하나의 출처를 적는다(같은 이름이면 한 번).
Result<Guid> RecordGeneratedParameter(LoweringContext& context, StringView name,
                                      MaterialParameterType type,
                                      const double (&defaults)[MaxIrComponents],
                                      Guid texture) noexcept {
    IrParameterOrigin origin(context.GetAllocator());
    origin.parameterId = GeneratedParameterId(name);
    origin.identity = origin.parameterId;
    origin.owner = GeneratedMaterialParameterOwner.value;
    origin.scope = ParameterScopeKind::Global;
    origin.generated = true;
    origin.type = type;
    origin.texture = texture;
    for (usize index = 0; index < MaxIrComponents; ++index) {
        origin.defaults[index] = defaults[index];
    }

    if (auto assigned = origin.name.TryAssign(name); !assigned) {
        return Result<Guid>::Failure(assigned.Error());
    }

    const Guid identity = origin.identity;
    if (auto added = context.Builder().AddParameterOrigin(Move(origin)); !added) {
        return Result<Guid>::Failure(added.Error());
    }

    return Result<Guid>::Success(identity);
}

// index번 weightmap의 텍스처 파라미터 값이다. 빈 weightmap의 사실이 없으면 진단하고 NoIrValue다.
Result<IrValueId> WeightmapTexture(LoweringContext& context, uint32 index) noexcept {
    const Guid empty = EmptyWeightmapTextureId.value;
    const MaterialTextureFacts* facts = context.FindTexture(empty);
    if (facts == nullptr) {
        auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                      "The engine texture /Engine/Materials/T_EmptyWeightmap "
                                      "could not be opened");
        return reported ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(reported.Error());
    }

    SystemAllocator scratch;
    String name(scratch);
    if (auto made = MakeWeightmapParameterName(index, name); !made) {
        return Result<IrValueId>::Failure(made.Error());
    }

    constexpr double NoDefaults[MaxIrComponents] = {};
    auto id = RecordGeneratedParameter(context, name.View(), MaterialParameterType::Texture,
                                       NoDefaults, empty);
    if (!id) {
        return Result<IrValueId>::Failure(id.Error());
    }

    IrTexture texture;
    texture.source = IrTextureSource::Parameter;
    texture.id = id.Value();
    texture.kind = facts->kind;
    texture.defaultAsset = empty;
    return context.Builder().Texture(texture, static_cast<uint8>(SamplerType::Masks));
}

// 만들어진 벡터 파라미터 값이다.
Result<IrValueId> GeneratedVector(LoweringContext& context, StringView name,
                                  const double (&defaults)[MaxIrComponents]) noexcept {
    auto id =
        RecordGeneratedParameter(context, name, MaterialParameterType::Vector, defaults, Guid{});
    if (!id) {
        return Result<IrValueId>::Failure(id.Error());
    }

    IrParameter parameter;
    parameter.id = id.Value();
    parameter.kind = IrParameterKind::Vector;
    parameter.type = IrFloat(MaxIrComponents);
    for (usize index = 0; index < MaxIrComponents; ++index) {
        parameter.defaults[index] = defaults[index];
    }

    return context.Builder().Parameter(parameter);
}

// layer mask 벡터 파라미터 값이다.
Result<IrValueId> LayerMask(LoweringContext& context, StringView layerName) noexcept {
    SystemAllocator scratch;
    String name(scratch);
    if (auto made = MakeLayerMaskParameterName(layerName, name); !made) {
        return Result<IrValueId>::Failure(made.Error());
    }

    return GeneratedVector(context, name.View(), DefaultLayerMask);
}

// 도달 판정 모드에서 이 조합에 없는 layer의 weight다. 상수면 안 된다: 0이나 1이면 섞는 식이 접혀
// 한쪽 입력이 사라진다. 이 IR은 셰이더가 되지 않으므로 값의 뜻은 없다.
Result<IrValueId> ReachableLayerWeight(LoweringContext& context) noexcept {
    auto uv = TexCoord(context, WeightmapTexCoordChannel);
    return uv ? context.Swizzle(uv.Value(), ReachableWeightComponents) : Move(uv);
}

// 정적 값 항목 하나의 weight다.
Result<IrValueId> LayerWeightTerm(LoweringContext& context, StringView layerName,
                                  uint32 weightmapIndex) noexcept {
    if (weightmapIndex == FullLayerWeight) {
        return context.AllStaticBranches() ? ReachableLayerWeight(context)
                                           : context.FloatScalar(1.0f);
    }

    auto texture = WeightmapTexture(context, weightmapIndex);
    if (!texture || texture.Value() == NoIrValue) {
        return texture;
    }

    auto uv = WeightmapTextureCoordinateValue(context);
    if (!uv || uv.Value() == NoIrValue) {
        return uv;
    }

    auto sample = SampleWeightmap(context, texture.Value(), uv.Value());
    if (!sample || sample.Value() == NoIrValue) {
        return sample;
    }

    auto mask = LayerMask(context, layerName);
    return mask ? DotValue(context, sample.Value(), mask.Value()) : Move(mask);
}

} // namespace

Result<IrValueId> WeightmapTextureCoordinateValue(LoweringContext& context) noexcept {
    auto uv = TexCoord(context, WeightmapTexCoordChannel);
    if (!uv || uv.Value() == NoIrValue ||
        !context.GeneratedSwitch(GeneratedParameterId(WeightmapUvScaleBiasParameterName))) {
        return uv;
    }

    auto layout =
        GeneratedVector(context, WeightmapUvScaleBiasParameterName, DefaultWeightmapUvScaleBias);
    if (!layout) {
        return layout;
    }

    auto scale = context.Swizzle(layout.Value(), WeightmapUvScaleComponents);
    if (!scale) {
        return scale;
    }

    auto bias = context.Swizzle(layout.Value(), WeightmapUvBiasComponents);
    if (!bias) {
        return bias;
    }

    auto scaled = context.Binary(IrOp::Multiply, uv.Value(), scale.Value(), NumberRule::FloatOnly);
    return scaled ? context.Binary(IrOp::Add, scaled.Value(), bias.Value(), NumberRule::FloatOnly)
                  : Move(scaled);
}

Result<bool> StaticLayerWeightValue(LoweringContext& context, StringView layerName,
                                    Optional<float> previewWeight, IrValueId& out) noexcept {
    out = NoIrValue;
    if (layerName.IsEmpty()) {
        auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                      "The terrain layer name is empty");
        return reported ? Result<bool>::Success(true) : Result<bool>::Failure(reported.Error());
    }

    usize terms = 0;
    for (const MaterialStaticLayerWeight& weight : context.LayerWeights()) {
        if (!NameTextEquals(weight.layerName.View(), layerName)) {
            continue;
        }

        auto term = LayerWeightTerm(context, layerName, weight.weightmapIndex);
        if (!term) {
            return Result<bool>::Failure(term.Error());
        }

        if (term.Value() == NoIrValue) {
            out = NoIrValue;
            return Result<bool>::Success(true);
        }

        if (terms == 0) {
            out = term.Value();
        } else {
            auto sum = context.Binary(IrOp::Add, out, term.Value(), NumberRule::FloatOnly);
            if (!sum) {
                return Result<bool>::Failure(sum.Error());
            }

            out = sum.Value();
        }

        ++terms;
    }

    if (terms > 1) {
        // 칠한 weight의 합이 1을 넘지 않게 자른다(UE Clamp(…, 0, 1)).
        auto zero = context.FloatScalar(0.0f);
        auto one = context.FloatScalar(1.0f);
        if (!zero || !one) {
            return Result<bool>::Failure(!zero ? zero.Error() : one.Error());
        }

        auto clamped = ClampValue(context, out, zero.Value(), one.Value(), ClampPins());
        if (!clamped) {
            return Result<bool>::Failure(clamped.Error());
        }

        out = clamped.Value();
    }

    if (terms > 0) {
        return Result<bool>::Success(true);
    }

    // UE의 순서다: 목록에 없을 때만 미리보기 값을 본다.
    const bool preview = context.Preview() && previewWeight.HasValue();
    if (!preview && !context.AllStaticBranches()) {
        return Result<bool>::Success(false);
    }

    auto weight = context.AllStaticBranches() ? ReachableLayerWeight(context)
                                              : context.FloatScalar(*previewWeight);
    if (!weight) {
        return Result<bool>::Failure(weight.Error());
    }

    out = weight.Value();
    return Result<bool>::Success(true);
}

} // namespace rocks::material::detail
