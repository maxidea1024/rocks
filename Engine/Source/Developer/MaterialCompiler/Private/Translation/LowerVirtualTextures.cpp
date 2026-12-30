#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialIrVirtualTexture.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <MaterialSchema/Nodes/VirtualTexture/VirtualTextureNodeEnums.h>

#include "LoweringContext.h"
#include "LoweringTable.h"
#include "ParameterValues.h"
#include "PositionTransforms.h"
#include "TextureInputs.h"
#include "Translator.h"

// 런타임 가상 텍스처를 읽는 노드의 lowering이다(Docs/Design/VirtualTexture 7.6절). 읽기를 UV →
// 페이지 읽기 → layer 샘플 → 풀기의 네 연산으로 펼친다. 검사 순서와 문구는 UE와 같다
// (MaterialExpressions.cpp:3324–3720, HLSLMaterialTranslator.cpp:8686–8837).
namespace rocks::material::detail {

namespace {

constexpr uint8 VirtualTextureUvComponents = 2;
constexpr uint8 VirtualTextureWorldComponents = 3;

// 두 노드의 출력이다(번호가 IrVirtualTextureProperty다).
constexpr StringView VirtualTexturePins[] = {"BaseColor",   "Specular", "Roughness",    "Normal",
                                             "WorldHeight", "Mask",     "Displacement", "Mask4"};
static_assert(sizeof(VirtualTexturePins) / sizeof(VirtualTexturePins[0]) ==
                  IrVirtualTexturePropertyCount,
              "every virtual texture property needs its output pin");

// 내용 종류의 표시 이름이다(노드의 콤보와 같은 글자 — VirtualTextureContent의 DisplayName).
constexpr StringView VirtualTextureContentNames[] = {
    "Base Color",
    "Mask4",
    "Base Color, Normal, Roughness",
    "Base Color, Normal, Roughness, Specular",
    "YCoCg Base Color, Normal, Roughness, Specular",
    "YCoCg Base Color, Normal, Roughness, Specular, Mask",
    "World Height",
    "Displacement"};
constexpr usize VirtualTextureContentCount =
    sizeof(VirtualTextureContentNames) / sizeof(VirtualTextureContentNames[0]);
static_assert(VirtualTextureContentCount ==
                  static_cast<usize>(VirtualTextureContent::Displacement) + 1,
              "every virtual texture content needs its display name");

// 읽기 노드의 속성이다(UE UMaterialExpressionRuntimeVirtualTextureSample 멤버).
struct VirtualTextureReadSettings {
    Guid texture;
    VirtualTextureContent content = VirtualTextureContent::BaseColor;
    bool isAdaptive = false;
    PositionOrigin origin = PositionOrigin::Absolute;
    RuntimeVirtualTextureAddressMode addressMode = RuntimeVirtualTextureAddressMode::Clamp;
    RuntimeVirtualTextureMipValueMode mipMode = RuntimeVirtualTextureMipValueMode::None;
    bool enableFeedback = true;
};

// VirtualTextureLoad의 피연산자다.
struct VirtualTextureMip {
    IrValueId gradients = NoIrValue;
    IrValueId value = NoIrValue;
    bool isLevel = false;
};

// 노드 위치에 진단하고 값 없음이다.
Result<IrValueId> VirtualTextureError(LoweringContext& context, MaterialDiagnosticCode code,
                                      StringView pin, StringView message) noexcept {
    if (auto reported = context.Error(code, pin, message); !reported) {
        return Result<IrValueId>::Failure(reported.Error());
    }

    return Result<IrValueId>::Success(NoIrValue);
}

bool IsVirtualTextureMipMode(int64 mode) noexcept {
    switch (static_cast<RuntimeVirtualTextureMipValueMode>(mode)) {
    case RuntimeVirtualTextureMipValueMode::None:
    case RuntimeVirtualTextureMipValueMode::MipLevel:
    case RuntimeVirtualTextureMipValueMode::MipBias:
    case RuntimeVirtualTextureMipValueMode::DerivativeUV:
    case RuntimeVirtualTextureMipValueMode::DerivativeWorld:
        return mode >= 0 &&
               mode <= static_cast<int64>(RuntimeVirtualTextureMipValueMode::DerivativeWorld);
    }

    return false;
}

Result<bool> ReadVirtualTextureSettings(LoweringContext& context,
                                        VirtualTextureReadSettings& out) noexcept {
    int64 content = 0;
    int64 origin = 0;
    int64 addressMode = 0;
    int64 mipMode = 0;
    Result<bool> reads[] = {context.ReadAssetReference("virtualTexture", out.texture),
                            context.ReadInteger("materialType", 0, content),
                            context.ReadBool("adaptive", false, out.isAdaptive),
                            context.ReadInteger("worldPositionOriginType", 0, origin),
                            context.ReadInteger("textureAddressMode", 0, addressMode),
                            context.ReadInteger("mipValueMode", 0, mipMode),
                            context.ReadBool("enableFeedback", true, out.enableFeedback)};
    for (Result<bool>& read : reads) {
        if (!read || !read.Value()) {
            return Move(read);
        }
    }

    // 저장 값이 enum 범위 밖이면 손상이다(텍스처 샘플과 같은 진단).
    if (content < 0 || content >= static_cast<int64>(VirtualTextureContentCount) || origin < 0 ||
        origin > static_cast<int64>(PositionOrigin::CameraRelative) || addressMode < 0 ||
        addressMode > static_cast<int64>(RuntimeVirtualTextureAddressMode::Wrap) ||
        !IsVirtualTextureMipMode(mipMode)) {
        auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                      "Node property value is out of range");
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    out.content = static_cast<VirtualTextureContent>(content);
    out.origin = static_cast<PositionOrigin>(origin);
    out.addressMode = static_cast<RuntimeVirtualTextureAddressMode>(addressMode);
    out.mipMode = static_cast<RuntimeVirtualTextureMipValueMode>(mipMode);
    return Result<bool>::Success(true);
}

// 노드의 내용 종류와 adaptive가 에셋과 같은가다. 다르면 두 값을 적어 진단한다(UE
// ValidateVirtualTextureParameters — 노드는 자기 속성의 배치로 풀기 때문이다).
Result<bool> VirtualTextureMatches(LoweringContext& context,
                                   const VirtualTextureReadSettings& settings,
                                   const MaterialVirtualTextureFacts& facts) noexcept {
    if (settings.content == facts.content && settings.isAdaptive == facts.isAdaptive) {
        return Result<bool>::Success(true);
    }

    SystemAllocator scratch;
    StringBuilder<> message(scratch);
    if (settings.content != facts.content) {
        const usize expected = static_cast<usize>(facts.content);
        if (expected >= VirtualTextureContentCount) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        message << "Material type is '"
                << VirtualTextureContentNames[static_cast<usize>(settings.content)]
                << "', should be '" << VirtualTextureContentNames[expected] << "' to match "
                << AssetId{facts.asset};
    } else {
        message << "Adaptive page table is '" << (settings.isAdaptive ? "1" : "0")
                << "', should be '" << (facts.isAdaptive ? "1" : "0") << "' to match "
                << AssetId{facts.asset};
    }

    if (auto status = message.Status(); !status) {
        return Result<bool>::Failure(status.Error());
    }

    auto reported =
        context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(), message.View());
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

// 파라미터의 정체와 출처다. slot의 source·id를 채운다. 진단했으면 거짓이다.
Result<bool> ReadVirtualTextureParameter(LoweringContext& context, IrTexture& slot) noexcept {
    Guid parameter;
    auto idRead = context.ReadGuid("parameterId", parameter);
    if (!idRead || !idRead.Value()) {
        return idRead;
    }

    MaterialParameterMetadata metadata;
    auto read = context.ParameterMetadata(metadata);
    if (!read || !read.Value()) {
        return read;
    }

    const double noDefaults[MaxIrComponents] = {};
    auto conflict =
        ParameterConflicts(context, parameter, metadata, false, IrParameterKind::Scalar, noDefaults,
                           IrTextureKind::RuntimeVirtualTexture, slot.defaultAsset);
    if (!conflict || conflict.Value()) {
        return conflict ? Result<bool>::Success(false) : Result<bool>::Failure(conflict.Error());
    }

    if (auto recorded = context.RecordParameterOrigin(parameter, metadata); !recorded) {
        return Result<bool>::Failure(recorded.Error());
    }

    slot.source = IrTextureSource::Parameter;
    slot.id = parameter;
    return Result<bool>::Success(true);
}

// 볼륨이 있는 장면을 그리지 않는 도메인인가다(가상 텍스처가 묶일 일이 없다).
bool LacksVirtualTextures(MaterialDomain domain) noexcept {
    return domain == MaterialDomain::UserInterface || domain == MaterialDomain::PostProcess;
}

// 읽을 가상 텍스처 값이다. isEmpty가 참이면 읽을 것이 없어 모든 출력이 상수다. 거짓이고
// NoIrValue면 진단했다.
Result<IrValueId> VirtualTextureToRead(LoweringContext& context,
                                       const VirtualTextureReadSettings& settings,
                                       bool isParameterNode, bool& isEmpty) noexcept {
    isEmpty = false;
    bool isParameter = false;
    Guid asset = settings.texture;
    if (isParameterNode) {
        auto named = HasParameterName(context);
        if (!named) {
            return Result<IrValueId>::Failure(named.Error());
        }

        isParameter = named.Value();
    }

    if (isParameter) {
        auto overridden = context.FunctionOverride(MaterialParameterType::RuntimeVirtualTexture);
        if (!overridden) {
            return Result<IrValueId>::Failure(overridden.Error());
        }

        if (overridden.Value() != nullptr) {
            asset = overridden.Value()->texture;
        }
    }

    if (asset == Guid{}) {
        isEmpty = !isParameter;
        return isEmpty ? Result<IrValueId>::Success(NoIrValue)
                       : VirtualTextureError(context, MaterialDiagnosticCode::MissingInput,
                                             StringView(), "Missing input Virtual Texture");
    }

    const MaterialVirtualTextureFacts* facts = context.FindVirtualTexture(asset);
    if (facts == nullptr) {
        return VirtualTextureError(context, MaterialDiagnosticCode::InvalidProperty, StringView(),
                                   "Requires valid RuntimeVirtualTexture");
    }

    auto matches = VirtualTextureMatches(context, settings, *facts);
    if (!matches || !matches.Value()) {
        return matches ? Result<IrValueId>::Success(NoIrValue)
                       : Result<IrValueId>::Failure(matches.Error());
    }

    IrTexture slot;
    slot.source = IrTextureSource::Asset;
    slot.id = asset;
    slot.kind = IrTextureKind::RuntimeVirtualTexture;
    slot.defaultAsset = asset;
    slot.virtualTextureContent = facts->content;
    slot.isAdaptive = facts->isAdaptive;
    if (isParameter) {
        auto read = ReadVirtualTextureParameter(context, slot);
        if (!read || !read.Value()) {
            return read ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(read.Error());
        }
    }

    if (LacksVirtualTextures(context.Traits().domain)) {
        isEmpty = true;
        auto reported = context.Warning(
            MaterialDiagnosticCode::VirtualTextureUnavailable, StringView(),
            "Runtime virtual textures are not available in this material domain; the node returns "
            "its default values");
        return reported ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(reported.Error());
    }

    if (!context.Target(MaterialTargetField::RuntimeVirtualTextures).runtimeVirtualTextures) {
        isEmpty = true;
        auto reported = context.Info(
            MaterialDiagnosticCode::VirtualTextureUnavailable, StringView(),
            "Runtime virtual textures are not available for this translation target; the node "
            "returns its default values");
        return reported ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(reported.Error());
    }

    return context.Builder().Texture(slot, 0);
}

// 세계 위치(Double3)다. 잇지 않았으면 절대 세계 위치다.
Result<IrValueId> VirtualTextureWorldPosition(LoweringContext& context, PositionOrigin origin,
                                              bool isConnected) noexcept {
    if (!isConnected) {
        return context.ContextValue("WorldPosition");
    }

    auto position = context.Input("WorldPosition");
    if (!position || position.Value() == NoIrValue) {
        return position;
    }

    if (origin == PositionOrigin::CameraRelative) {
        return TranslatedWorldPositionToWorld(context, position.Value(), "WorldPosition");
    }

    return context.Coerce(position.Value(), MaterialPinType::Double3, "WorldPosition");
}

// 읽는 자리의 UV다. Float2이고, adaptive면 Float4(높은 쪽 둘, 낮은 쪽 둘)다. 진단했으면
// NoIrValue다.
Result<IrValueId> VirtualTextureReadUv(LoweringContext& context, IrValueId texture,
                                       const VirtualTextureReadSettings& settings) noexcept {
    auto hasCoordinates = context.IsConnected("Coordinates");
    auto hasPosition = context.IsConnected("WorldPosition");
    if (!hasCoordinates || !hasPosition) {
        return Result<IrValueId>::Failure(!hasCoordinates ? hasCoordinates.Error()
                                                          : hasPosition.Error());
    }

    if (hasCoordinates.Value() && hasPosition.Value()) {
        return VirtualTextureError(context, MaterialDiagnosticCode::InvalidProperty, StringView(),
                                   "Only one of 'Coordinates' and 'WorldPosition' can be used");
    }

    if (hasCoordinates.Value()) {
        auto coordinates = context.Input("Coordinates");
        if (!coordinates || coordinates.Value() == NoIrValue) {
            return coordinates;
        }

        const uint32 axis = settings.addressMode == RuntimeVirtualTextureAddressMode::Wrap
                                ? IrAddressModeWrap
                                : IrAddressModeClamp;
        const uint32 modes = axis | axis << IrAddressModeBits;
        auto fitted = FitFloat(context, coordinates.Value(), VirtualTextureUvComponents, modes,
                               "Coordinates", "Texture coordinates must be numeric", true);
        if (!settings.isAdaptive || !fitted || fitted.Value() == NoIrValue) {
            return fitted;
        }

        auto low = context.Zero(IrFloat(VirtualTextureUvComponents));
        return low ? context.Append(fitted.Value(), low.Value()) : Move(low);
    }

    auto world = VirtualTextureWorldPosition(context, settings.origin, hasPosition.Value());
    if (!world || world.Value() == NoIrValue) {
        return world;
    }

    return context.Builder().VirtualTextureUv(texture, world.Value(), false);
}

// 노드가 준 미분 둘을 UV의 미분(Float4 — x축 둘, y축 둘)으로 만든다. 진단했으면 NoIrValue다.
Result<IrValueId> VirtualTextureGivenGradients(LoweringContext& context, IrValueId texture,
                                               bool isWorld) noexcept {
    static constexpr StringView Keys[] = {"DDX", "DDY"};
    static constexpr StringView Invalid[] = {"Invalid DDX(UVs) parameter",
                                             "Invalid DDY(UVs) parameter"};
    IrValueId gradients[2] = {NoIrValue, NoIrValue};
    for (usize index = 0; index < 2; ++index) {
        auto gradient = context.NamedDynamicInput(Keys[index], Optional<float>());
        if (!gradient) {
            return gradient;
        }

        if (gradient.Value() == NoIrValue) {
            return context.Poisoned()
                       ? Move(gradient)
                       : VirtualTextureError(context, MaterialDiagnosticCode::MissingInput,
                                             Keys[index],
                                             "Derivative MipValueMode requires connected DDX and "
                                             "DDY pins.");
        }

        gradients[index] = gradient.Value();
    }

    for (usize index = 0; index < 2; ++index) {
        // 세계 미분의 Float2는 뜻이 없다. 0을 채워 숨기지 않고 진단한다.
        auto fitted = isWorld ? context.CoerceToWidth(gradients[index],
                                                      VirtualTextureWorldComponents, Keys[index])
                              : FitFloat(context, gradients[index], VirtualTextureUvComponents, 0,
                                         Keys[index], Invalid[index], false);
        if (fitted && fitted.Value() != NoIrValue && isWorld) {
            fitted = context.Builder().VirtualTextureUv(texture, fitted.Value(), true);
        }

        if (!fitted || fitted.Value() == NoIrValue) {
            return fitted;
        }

        gradients[index] = fitted.Value();
    }

    return context.Append(gradients[0], gradients[1]);
}

// uv의 화면 미분 하나(Float2)다. 두 float로 나눈 UV면 두 쪽의 미분을 더한다. 진단했으면
// NoIrValue다.
Result<IrValueId> VirtualTextureScreenGradient(LoweringContext& context, IrOp axis, IrValueId uv,
                                               bool isAdaptive) noexcept {
    static constexpr uint8 High[] = {0, 1};
    static constexpr uint8 Low[] = {2, 3};
    auto gradient = context.Unary(axis, uv, NumberRule::FloatOnly);
    if (!isAdaptive || !gradient || gradient.Value() == NoIrValue) {
        return gradient;
    }

    auto high = context.Swizzle(gradient.Value(), High);
    auto low = context.Swizzle(gradient.Value(), Low);
    if (!high || !low) {
        return !high ? Move(high) : Move(low);
    }

    return high.Value() == NoIrValue || low.Value() == NoIrValue
               ? Result<IrValueId>::Success(NoIrValue)
               : context.Binary(IrOp::Add, high.Value(), low.Value(), NumberRule::FloatOnly);
}

// uv의 화면 미분(Float4)이다.
Result<IrValueId> VirtualTextureScreenGradients(LoweringContext& context, IrValueId uv,
                                                bool isAdaptive) noexcept {
    auto ddx = VirtualTextureScreenGradient(context, IrOp::Ddx, uv, isAdaptive);
    auto ddy = VirtualTextureScreenGradient(context, IrOp::Ddy, uv, isAdaptive);
    if (!ddx || !ddy) {
        return !ddx ? Move(ddx) : Move(ddy);
    }

    return ddx.Value() == NoIrValue || ddy.Value() == NoIrValue
               ? Result<IrValueId>::Success(NoIrValue)
               : context.Append(ddx.Value(), ddy.Value());
}

// MipLevel·MipBias 방식의 Float 값이다. 잇지 않았으면 0이다.
Result<IrValueId> VirtualTextureMipInput(LoweringContext& context) noexcept {
    auto value = context.NamedDynamicInput("MipValue", Optional<float>());
    if (!value) {
        return value;
    }

    if (value.Value() == NoIrValue) {
        return context.Poisoned() ? Move(value) : context.FloatScalar(0.0f);
    }

    return FitFloat(context, value.Value(), 1, 0, "MipValue", "Invalid mip map parameter", false);
}

// view의 자동 mip bias를 mip에 넣는다(보통 텍스처의 SampleAt과 같은 자리와 조건 — UE
// bAutomaticMipViewBias).
Result<bool> ApplyVirtualTextureViewBias(LoweringContext& context,
                                         VirtualTextureMip& mip) noexcept {
    const MaterialDomain domain = context.Traits().domain;
    const bool hasBias =
        context.Context() == EvaluationContext::Pixel &&
        (domain == MaterialDomain::Surface || domain == MaterialDomain::DeferredDecal);
    // 모바일 항목은 마지막에 읽는다(이미 꺼졌으면 번역 키에 기록하지 않는다).
    if (!hasBias || context.Target(MaterialTargetField::IsMobile).isMobile) {
        return Result<bool>::Success(true);
    }

    auto bias = context.ContextValue(mip.isLevel ? StringView("MaterialTextureMipBias")
                                                 : StringView("MaterialTextureDerivativeMultiply"));
    if (!bias) {
        return Result<bool>::Failure(bias.Error());
    }

    IrValueId& target = mip.isLevel ? mip.value : mip.gradients;
    auto biased = context.Binary(mip.isLevel ? IrOp::Add : IrOp::Multiply, target, bias.Value(),
                                 NumberRule::FloatOnly);
    if (!biased) {
        return Result<bool>::Failure(biased.Error());
    }

    target = biased.Value();
    return Result<bool>::Success(target != NoIrValue);
}

// mip 방식대로 정한 미분과 mip 값이다(7.6절의 표). 진단했으면 거짓이다.
Result<bool> VirtualTextureMipOf(LoweringContext& context, IrValueId texture, IrValueId uv,
                                 const VirtualTextureReadSettings& settings,
                                 VirtualTextureMip& out) noexcept {
    using Mode = RuntimeVirtualTextureMipValueMode;
    const Mode mode = settings.mipMode;
    const bool isGiven = mode == Mode::DerivativeUV || mode == Mode::DerivativeWorld;
    const bool readsMip = mode == Mode::MipLevel || mode == Mode::MipBias;
    // 픽셀 밖의 단계에는 화면 미분이 없다. 미분을 준 방식은 그대로 둔다.
    out.isLevel =
        mode == Mode::MipLevel || (!isGiven && context.Context() != EvaluationContext::Pixel);
    auto gradients =
        isGiven ? VirtualTextureGivenGradients(context, texture, mode == Mode::DerivativeWorld)
        : out.isLevel ? context.Zero(IrFloat(MaxIrComponents))
                      : VirtualTextureScreenGradients(context, uv, settings.isAdaptive);
    if (!gradients || gradients.Value() == NoIrValue) {
        return gradients ? Result<bool>::Success(false) : Result<bool>::Failure(gradients.Error());
    }

    auto value = readsMip ? VirtualTextureMipInput(context) : context.FloatScalar(0.0f);
    if (!value || value.Value() == NoIrValue) {
        return value ? Result<bool>::Success(false) : Result<bool>::Failure(value.Error());
    }

    out.gradients = gradients.Value();
    out.value = value.Value();
    return ApplyVirtualTextureViewBias(context, out);
}

// property의 값이다. 종류에 없는 속성은 상수다.
Result<IrValueId> VirtualTextureProperty(LoweringContext& context, IrValueId texture,
                                         IrValueId load, VirtualTextureContent content,
                                         IrVirtualTextureProperty property) noexcept {
    const IrVirtualTextureLayers used = VirtualTextureLayersOf(content, property);
    if (load == NoIrValue || used.count == 0) {
        return context.FloatConstant(VirtualTextureEmptyValue(property),
                                     VirtualTexturePins[static_cast<usize>(property)]);
    }

    auto unused = context.Zero(IrFloat(MaxIrComponents));
    if (!unused) {
        return unused;
    }

    IrValueId layers[2] = {unused.Value(), unused.Value()};
    for (usize index = 0; index < used.count; ++index) {
        auto sampled = context.Builder().VirtualTextureSample(texture, load, used.layers[index]);
        if (!sampled) {
            return sampled;
        }

        layers[index] = sampled.Value();
    }

    return context.Builder().VirtualTextureUnpack(texture, load, layers[0], layers[1], property,
                                                  content);
}

// 출력 전부다. load가 NoIrValue면 모두 상수다.
Result<void> EmitVirtualTextureOutputs(LoweringContext& context, IrValueId texture, IrValueId load,
                                       VirtualTextureContent content) noexcept {
    for (uint32 index = 0; index < IrVirtualTexturePropertyCount; ++index) {
        auto value = VirtualTextureProperty(context, texture, load, content,
                                            static_cast<IrVirtualTextureProperty>(index));
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto written = context.Output(VirtualTexturePins[index], value.Value()); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> LowerVirtualTextureRead(LoweringContext& context, bool isParameterNode) noexcept {
    VirtualTextureReadSettings settings;
    auto read = ReadVirtualTextureSettings(context, settings);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    bool isEmpty = false;
    auto texture = VirtualTextureToRead(context, settings, isParameterNode, isEmpty);
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    if (isEmpty) {
        return EmitVirtualTextureOutputs(context, NoIrValue, NoIrValue, settings.content);
    }

    if (texture.Value() == NoIrValue) {
        return Result<void>::Success();
    }

    auto uv = VirtualTextureReadUv(context, texture.Value(), settings);
    if (!uv || uv.Value() == NoIrValue) {
        return uv ? Result<void>::Success() : Result<void>::Failure(uv.Error());
    }

    VirtualTextureMip mip;
    auto resolved = VirtualTextureMipOf(context, texture.Value(), uv.Value(), settings, mip);
    if (!resolved || !resolved.Value()) {
        return resolved ? Result<void>::Success() : Result<void>::Failure(resolved.Error());
    }

    const uint64 addressMode = settings.addressMode == RuntimeVirtualTextureAddressMode::Wrap
                                   ? IrVirtualTextureWrap
                                   : IrVirtualTextureClamp;
    // 피드백은 MipLevel 방식에서만 끌 수 있다(UE bForceEnableFeedback).
    const bool hasFeedback =
        settings.enableFeedback || settings.mipMode != RuntimeVirtualTextureMipValueMode::MipLevel;
    auto load =
        context.Builder().VirtualTextureLoad(texture.Value(), uv.Value(), mip.gradients, mip.value,
                                             addressMode, mip.isLevel, hasFeedback);
    if (!load) {
        return Result<void>::Failure(load.Error());
    }

    return EmitVirtualTextureOutputs(context, texture.Value(), load.Value(), settings.content);
}

Result<void> LowerRuntimeVirtualTextureSample(LoweringContext& context) noexcept {
    return LowerVirtualTextureRead(context, false);
}

Result<void> LowerRuntimeVirtualTextureSampleParameter(LoweringContext& context) noexcept {
    return LowerVirtualTextureRead(context, true);
}

constexpr LoweringEntry VirtualTextureEntries[] = {
    {"Material.RuntimeVirtualTextureSample", &LowerRuntimeVirtualTextureSample},
    {"Material.RuntimeVirtualTextureSampleParameter", &LowerRuntimeVirtualTextureSampleParameter},
};

} // namespace

Span<const LoweringEntry> VirtualTextureLowerings() noexcept {
    return VirtualTextureEntries;
}

} // namespace rocks::material::detail
