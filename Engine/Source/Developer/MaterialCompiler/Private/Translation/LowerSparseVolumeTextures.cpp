#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

#include "LoweringContext.h"
#include "LoweringTable.h"
#include "ParameterValues.h"
#include "PositionTransforms.h"

// sparse volume texture(SVT) 노드 lowering이다(Docs/Design/MaterialSystem 6.14절 5·6항). SVT는 IR
// Texture 값(종류 SparseVolumeTexture)이고, 표본은 mip 수준 → 두 정수 mip의 page table 조회·tile
// 표본 → 보간으로 펼친다. 검사 순서·문구는 UE와 같다(MaterialExpressions.cpp:21935–22370,
// HLSLMaterialTranslator.cpp:15906–16167).
namespace rocks::material::detail {

namespace {

// 표본 좌표·미분의 성분 수다.
constexpr uint8 SparseVolumeAxes = 3;
// SVT slot 하나의 샘플러 수다(tile A·B — 6.14절 7항).
constexpr uint32 SparseVolumeSamplers = 2;
// 표본 노드의 출력이다(번호가 속성 번호 — A 0, B 1).
constexpr StringView SparseVolumeAttributePins[] = {"Attributes A", "Attributes B"};

// SVT 표본 노드의 속성이다(UE UMaterialExpressionSparseVolumeTextureSample 멤버).
struct SparseVolumeSampleSettings {
    Guid texture;
    TextureMipValueMode mipMode = TextureMipValueMode::None;
    SamplerSourceMode samplerSource = SamplerSourceMode::FromTextureAsset;
    int32 constMipValue = 0;
};

// 노드 위치에 진단하고 값 없음이다.
Result<IrValueId> SparseVolumeError(LoweringContext& context, MaterialDiagnosticCode code,
                                    StringView pin, StringView message) noexcept {
    if (auto reported = context.Error(code, pin, message); !reported) {
        return Result<IrValueId>::Failure(reported.Error());
    }

    return Result<IrValueId>::Success(NoIrValue);
}

// 에셋이 없거나 SVT가 아니다(UE는 SVT가 아닌 객체를 속성에 담지 못하므로 null과 같은 문구다).
Result<IrValueId> SparseVolumeMissingAsset(LoweringContext& context) noexcept {
    return SparseVolumeError(context, MaterialDiagnosticCode::InvalidProperty, StringView(),
                             "Requires valid SparseVolumeTexture");
}

// 그래프가 직접 참조하는 SVT 값이다. samplerType은 SVT에서 쓰지 않는다(0).
Result<IrValueId> SparseVolumeAsset(LoweringContext& context, Guid asset) noexcept {
    if (context.FindSparseVolumeTexture(asset) == nullptr) {
        return SparseVolumeMissingAsset(context);
    }

    IrTexture texture;
    texture.source = IrTextureSource::Asset;
    texture.id = asset;
    texture.kind = IrTextureKind::SparseVolumeTexture;
    texture.defaultAsset = asset;
    return context.Builder().Texture(texture, 0);
}

// SVT 파라미터 값이다. 함수 인스턴스 override가 있으면 그 대상이 기본 에셋이다(UE
// SparseVolumeTextureParameter의 GetParameterOverrideValueForCurrentFunction).
Result<IrValueId> SparseVolumeParameter(LoweringContext& context, Guid asset) noexcept {
    Guid parameter;
    auto idRead = context.ReadGuid("parameterId", parameter);
    if (!idRead || !idRead.Value()) {
        return idRead ? Result<IrValueId>::Success(NoIrValue)
                      : Result<IrValueId>::Failure(idRead.Error());
    }

    auto overridden = context.FunctionOverride(MaterialParameterType::SparseVolumeTexture);
    if (!overridden) {
        return Result<IrValueId>::Failure(overridden.Error());
    }

    if (overridden.Value() != nullptr) {
        asset = overridden.Value()->texture;
    }

    if (context.FindSparseVolumeTexture(asset) == nullptr) {
        return SparseVolumeMissingAsset(context);
    }

    MaterialParameterMetadata metadata;
    auto read = context.ParameterMetadata(metadata);
    if (!read || !read.Value()) {
        return read ? Result<IrValueId>::Success(NoIrValue)
                    : Result<IrValueId>::Failure(read.Error());
    }

    const double noDefaults[MaxIrComponents] = {};
    auto conflict = ParameterConflicts(context, parameter, metadata, false, IrParameterKind::Scalar,
                                       noDefaults, IrTextureKind::SparseVolumeTexture, asset);
    if (!conflict || conflict.Value()) {
        return conflict ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(conflict.Error());
    }

    if (auto recorded = context.RecordParameterOrigin(parameter, metadata); !recorded) {
        return Result<IrValueId>::Failure(recorded.Error());
    }

    IrTexture texture;
    texture.source = IrTextureSource::Parameter;
    texture.id = parameter;
    texture.kind = IrTextureKind::SparseVolumeTexture;
    texture.defaultAsset = asset;
    return context.Builder().Texture(texture, 0);
}

// 노드의 parameterName이 비었는가다(UE HasAParameterName — 이름이 없는 표본은 보통 표본이다).
Result<bool> SparseVolumeHasParameterName(LoweringContext& context) noexcept {
    auto properties = context.Properties();
    if (!properties) {
        return Result<bool>::Failure(properties.Error());
    }

    if (properties.Value() == nullptr) {
        return Result<bool>::Success(false);
    }

    auto text = properties.Value()->ReadText("parameterName");
    if (!text) {
        return text.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(text.Error())
                                                      : Result<bool>::Success(false);
    }

    return Result<bool>::Success(!text.Value().IsEmpty());
}

Result<void> LowerSparseVolumeObject(LoweringContext& context, bool parameter) noexcept {
    Guid asset;
    auto read = context.ReadAssetReference("sparseVolumeTexture", asset);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    auto texture = asset == Guid{} ? SparseVolumeMissingAsset(context)
                   : parameter     ? SparseVolumeParameter(context, asset)
                                   : SparseVolumeAsset(context, asset);
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    return context.Output("Result", texture.Value());
}

Result<void> LowerSparseVolumeTextureObject(LoweringContext& context) noexcept {
    return LowerSparseVolumeObject(context, false);
}

Result<void> LowerSparseVolumeTextureObjectParameter(LoweringContext& context) noexcept {
    return LowerSparseVolumeObject(context, true);
}

Result<bool> ReadSparseVolumeSampleSettings(LoweringContext& context,
                                            SparseVolumeSampleSettings& out) noexcept {
    int64 mipMode = 0;
    int64 samplerSource = 0;
    int64 mipValue = 0;
    Result<bool> reads[] = {context.ReadAssetReference("sparseVolumeTexture", out.texture),
                            context.ReadInteger("mipValueMode", 0, mipMode),
                            context.ReadInteger("samplerSource", 0, samplerSource),
                            context.ReadInteger("constMipValue", 0, mipValue)};
    for (Result<bool>& read : reads) {
        if (!read || !read.Value()) {
            return Move(read);
        }
    }

    // 저장 값이 enum 범위 밖이면 손상이다(텍스처 표본과 같은 진단).
    if (mipMode < 0 || mipMode > static_cast<int64>(TextureMipValueMode::Derivative) ||
        samplerSource < 0 ||
        samplerSource > static_cast<int64>(SamplerSourceMode::ClampWorldGroupSettings)) {
        if (auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                          "Node property value is out of range");
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        return Result<bool>::Success(false);
    }

    out.mipMode = static_cast<TextureMipValueMode>(mipMode);
    out.samplerSource = static_cast<SamplerSourceMode>(samplerSource);
    out.constMipValue = static_cast<int32>(mipValue);
    return Result<bool>::Success(true);
}

// 표본할 SVT 값이다. TextureObject 입력이 있으면 그 값, 없으면 속성(이름 있는 파라미터면 파라미터)
// 이다. 늦은 진단 자리 값이면 그 값을 그대로 돌려준다(부른 쪽이 출력으로 옮긴다).
Result<IrValueId> SparseVolumeToSample(LoweringContext& context, Guid asset,
                                       bool parameterNode) noexcept {
    auto connected = context.IsConnected("TextureObject");
    if (!connected) {
        return Result<IrValueId>::Failure(connected.Error());
    }

    if (connected.Value()) {
        auto input = context.Input("TextureObject");
        if (!input || input.Value() == NoIrValue) {
            return input;
        }

        const IrValue& value = context.Builder().Value(input.Value());
        if (value.op == IrOp::Pending) {
            return input;
        }

        if (value.op != IrOp::Texture || value.type.texture != IrTextureKind::SparseVolumeTexture) {
            SystemAllocator scratch;
            StringBuilder<> message(scratch);
            message << "Tex input requires a sparse volume texture value, not "
                    << LoweringTypeName(value.type);
            if (auto status = message.Status(); !status) {
                return Result<IrValueId>::Failure(status.Error());
            }

            return SparseVolumeError(context, MaterialDiagnosticCode::TypeMismatch, "TextureObject",
                                     message.View());
        }

        return input;
    }

    if (asset == Guid{}) {
        return SparseVolumeError(context, MaterialDiagnosticCode::MissingInput, StringView(),
                                 "Missing input texture");
    }

    if (parameterNode) {
        auto named = SparseVolumeHasParameterName(context);
        if (!named) {
            return Result<IrValueId>::Failure(named.Error());
        }

        if (named.Value()) {
            return SparseVolumeParameter(context, asset);
        }
    }

    return SparseVolumeAsset(context, asset);
}

// 물체 로컬 경계를 읽을 수 있는 영역인가다(문맥 값 표 — 밖이면 V6).
bool SparseVolumeHasLocalBounds(const LoweringContext& context) noexcept {
    for (const MaterialContextValue& value : MaterialContextValues()) {
        if (value.name == StringView("ObjectLocalBoundsMin")) {
            return (value.domains & ToMask(context.Traits().domain)) != 0;
        }
    }

    return false;
}

// (로컬 위치 − 로컬 경계 Min) ÷ 로컬 경계 크기다(UE ME:22237–22251). 진단했으면 NoIrValue다.
Result<IrValueId> SparseVolumeLocalCoordinates(LoweringContext& context) noexcept {
    auto world = context.ContextValue("WorldPosition");
    if (!world) {
        return world;
    }

    auto local = WorldPositionToLocal(context, world.Value(), "Coordinates");
    if (!local) {
        return local;
    }

    auto narrowed = context.Convert(local.Value(), IrScalar::Float);
    auto minimum = context.ContextValue("ObjectLocalBoundsMin");
    auto size = context.ContextValue("ObjectLocalBoundsFull");
    if (!narrowed || !minimum || !size) {
        return !narrowed ? Move(narrowed) : !minimum ? Move(minimum) : Move(size);
    }

    auto relative =
        context.Binary(IrOp::Subtract, narrowed.Value(), minimum.Value(), NumberRule::FloatOnly);
    if (!relative) {
        return relative;
    }

    return context.Binary(IrOp::Divide, relative.Value(), size.Value(), NumberRule::FloatOnly);
}

// 표본 좌표다. 연결이 없으면 로컬 경계로 정규화한 로컬 위치다. 그 값을 만들지 못하면 UE처럼 이
// 노드의 기본 좌표임을 함께 알린다.
Result<IrValueId> SparseVolumeCoordinates(LoweringContext& context) noexcept {
    auto connected = context.IsConnected("Coordinates");
    if (!connected) {
        return Result<IrValueId>::Failure(connected.Error());
    }

    if (connected.Value()) {
        // 핀 형 Float3으로 맞춘다(스칼라 복제, 긴 값은 앞 셋, Double은 낮춘다, Float2는 V1).
        auto coordinates = context.Input("Coordinates");
        return coordinates
                   ? context.Coerce(coordinates.Value(), MaterialPinType::Float3, "Coordinates")
                   : Move(coordinates);
    }

    auto uvw = SparseVolumeLocalCoordinates(context);
    // 영역 밖 문맥 값은 값을 돌려주고 도달 검사(V6)가 나중에 이름을 알리므로 영역도 본다.
    if (!uvw || (uvw.Value() != NoIrValue && SparseVolumeHasLocalBounds(context))) {
        return uvw;
    }

    if (auto reported =
            context.Error(MaterialDiagnosticCode::UnsupportedCapability, "Coordinates",
                          "Failed to generate fallback UVW input for sparse volume texture");
        !reported) {
        return Result<IrValueId>::Failure(reported.Error());
    }

    return uvw;
}

// float 수(행렬 아님)인가다(UE IsFloatNumericType).
bool IsSparseVolumeFloat(IrType type) noexcept {
    return !type.IsMatrix() && (type.scalar == IrScalar::Float || type.scalar == IrScalar::Double);
}

// 명시 미분 둘이다(UE HT:16089–16107 — 없음 둘을 먼저, 형 둘을 나중에 본다). out은 Float3이다.
// 진단했으면 거짓이다.
Result<bool> SparseVolumeGradients(LoweringContext& context, IrValueId (&out)[2]) noexcept {
    static constexpr StringView Keys[] = {"CoordinatesDX", "CoordinatesDY"};
    static constexpr StringView Missing[] = {"Missing DDX(UVs) parameter",
                                             "Missing DDY(UVs) parameter"};
    static constexpr StringView Invalid[] = {"Invalid DDX(UVs) parameter",
                                             "Invalid DDY(UVs) parameter"};
    for (usize index = 0; index < 2; ++index) {
        auto gradient = context.NamedDynamicInput(Keys[index], Optional<float>());
        if (!gradient) {
            return Result<bool>::Failure(gradient.Error());
        }

        out[index] = gradient.Value();
        if (out[index] != NoIrValue) {
            continue;
        }

        if (context.Poisoned()) {
            return Result<bool>::Success(false);
        }

        auto reported =
            context.Error(MaterialDiagnosticCode::MissingInput, Keys[index], Missing[index]);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    for (usize index = 0; index < 2; ++index) {
        // 스칼라는 복제하고 Float4는 앞 셋이다(HLSL 인자 변환). Float2는 UE에서 HLSL 컴파일
        // 실패이므로 같은 문구의 오류다(0을 채워 숨기지 않는다).
        const IrType type = context.TypeOf(out[index]);
        const bool fits = type.components == 1 || type.components >= SparseVolumeAxes;
        if (!IsSparseVolumeFloat(type) || !fits) {
            auto reported =
                context.Error(MaterialDiagnosticCode::TypeMismatch, Keys[index], Invalid[index]);
            return reported ? Result<bool>::Success(false)
                            : Result<bool>::Failure(reported.Error());
        }

        auto converted = context.Convert(out[index], IrScalar::Float);
        if (!converted) {
            return Result<bool>::Failure(converted.Error());
        }

        auto fitted = type.components == 1 ? context.Splat(converted.Value(), SparseVolumeAxes)
                                           : context.Prefix(converted.Value(), SparseVolumeAxes);
        if (!fitted) {
            return Result<bool>::Failure(fitted.Error());
        }

        out[index] = fitted.Value();
        if (out[index] == NoIrValue) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// MipLevel·MipBias 방식의 Float1 값이다(MipValue 입력 또는 constMipValue 상수).
Result<IrValueId> SparseVolumeMipValue(LoweringContext& context, int32 constMipValue) noexcept {
    auto value = context.NamedDynamicInput("MipValue", Optional<float>());
    if (!value) {
        return value;
    }

    if (value.Value() == NoIrValue) {
        return context.Poisoned() ? Move(value)
                                  : context.FloatScalar(static_cast<float>(constMipValue));
    }

    if (!IsSparseVolumeFloat(context.TypeOf(value.Value()))) {
        return SparseVolumeError(context, MaterialDiagnosticCode::TypeMismatch, "MipValue",
                                 "Invalid mip map parameter");
    }

    auto converted = context.Convert(value.Value(), IrScalar::Float);
    if (!converted || converted.Value() == NoIrValue ||
        context.TypeOf(converted.Value()).IsScalar()) {
        return converted;
    }

    return context.Prefix(converted.Value(), 1);
}

// 미분에서 얻는 mip 수준이다. 넷째 인자는 (bias, SvPosition.x, SvPosition.y,
// float(StateFrameIndexMod8))다(6.14절 4항).
Result<IrValueId> SparseVolumeMipFromGradients(LoweringContext& context, IrValueId texture,
                                               IrValueId ddx, IrValueId ddy,
                                               IrValueId bias) noexcept {
    static constexpr uint8 Xy[] = {0, 1};
    auto position = context.ContextValue("SvPosition");
    auto frame = context.ContextValue("StateFrameIndexMod8");
    if (!position || !frame) {
        return !position ? Move(position) : Move(frame);
    }

    auto pixel = context.Swizzle(position.Value(), Xy);
    auto frameValue = context.Convert(frame.Value(), IrScalar::Float);
    if (!pixel || !frameValue) {
        return !pixel ? Move(pixel) : Move(frameValue);
    }

    auto head = context.Append(bias, pixel.Value());
    if (!head) {
        return head;
    }

    auto extra = context.Append(head.Value(), frameValue.Value());
    if (!extra || extra.Value() == NoIrValue) {
        return extra;
    }

    return context.Builder().SparseVolumeMipLevel(texture, ddx, ddy, extra.Value());
}

// 방식대로 정한 mip 수준(Float1)이다. 진단했으면 NoIrValue다.
Result<IrValueId> SparseVolumeMipLevelOf(LoweringContext& context, IrValueId texture, IrValueId uvw,
                                         const SparseVolumeSampleSettings& settings) noexcept {
    IrValueId bias = NoIrValue;
    IrValueId gradients[2] = {NoIrValue, NoIrValue};
    if (settings.mipMode == TextureMipValueMode::Derivative) {
        auto read = SparseVolumeGradients(context, gradients);
        if (!read || !read.Value()) {
            return read ? Result<IrValueId>::Success(NoIrValue)
                        : Result<IrValueId>::Failure(read.Error());
        }
    } else if (settings.mipMode != TextureMipValueMode::None) {
        auto value = SparseVolumeMipValue(context, settings.constMipValue);
        if (!value || value.Value() == NoIrValue ||
            settings.mipMode == TextureMipValueMode::MipLevel) {
            return value;
        }

        bias = value.Value();
    }

    if (bias == NoIrValue) {
        auto zero = context.FloatScalar(0.0f);
        if (!zero) {
            return zero;
        }

        bias = zero.Value();
    }

    if (settings.mipMode != TextureMipValueMode::Derivative) {
        auto ddx = context.Unary(IrOp::Ddx, uvw, NumberRule::FloatOnly);
        auto ddy = context.Unary(IrOp::Ddy, uvw, NumberRule::FloatOnly);
        if (!ddx || !ddy) {
            return !ddx ? Move(ddx) : Move(ddy);
        }

        gradients[0] = ddx.Value();
        gradients[1] = ddy.Value();
    }

    if (gradients[0] == NoIrValue || gradients[1] == NoIrValue) {
        return Result<IrValueId>::Success(NoIrValue);
    }

    return SparseVolumeMipFromGradients(context, texture, gradients[0], gradients[1], bias);
}

// 축마다 2 bit 주소 모드다(UE HT:15995–16024). 에셋 출처는 slot 기본 에셋의 사실을 쓴다(인스턴스가
// SVT를 바꿔도 그대로다 — UE와 같은 한계). Border면 진단하고 거짓이다.
Result<bool> SparseVolumeAddressModes(LoweringContext& context, IrValueId texture,
                                      SamplerSourceMode source, uint32& modes) noexcept {
    modes = 0;
    const MaterialSparseVolumeTextureFacts* facts = nullptr;
    if (source == SamplerSourceMode::FromTextureAsset) {
        const Span<const IrTexture> table = context.Builder().Textures();
        const uint64 slot = context.Builder().Value(texture).immediate[3];
        if (slot >= table.Size()) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        const Guid asset = table[static_cast<usize>(slot)].defaultAsset;
        facts = context.FindSparseVolumeTexture(asset);
        // SVT 값은 사실을 찾은 뒤에만 만든다(SparseVolumeAsset·SparseVolumeParameter). 없으면 부른
        // 쪽의 잘못이라 진단이 아니라 인자 오류다.
        if (facts == nullptr) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize axis = 0; axis < SparseVolumeAxes; ++axis) {
        uint32 mode = source == SamplerSourceMode::WrapWorldGroupSettings ? IrAddressModeWrap
                                                                          : IrAddressModeClamp;
        if (facts != nullptr) {
            switch (facts->address[axis]) {
            case TextureAddress::Wrap:
                mode = IrAddressModeWrap;
                break;
            case TextureAddress::Clamp:
                mode = IrAddressModeClamp;
                break;
            case TextureAddress::Mirror:
                mode = IrAddressModeMirror;
                break;
            default: {
                // 빌더가 Border를 거부하므로 손상된 에셋이다.
                SystemAllocator scratch;
                StringBuilder<> message(scratch);
                message << "sparse volume texture '" << AssetId{facts->asset}
                        << "' has an unsupported address mode";
                if (auto status = message.Status(); !status) {
                    return Result<bool>::Failure(status.Error());
                }

                auto reported = context.Error(MaterialDiagnosticCode::InvalidProperty, StringView(),
                                              message.View());
                return reported ? Result<bool>::Success(false)
                                : Result<bool>::Failure(reported.Error());
            }
            }
        }

        modes |= mode << (axis * IrAddressModeBits);
    }

    return Result<bool>::Success(true);
}

// 정수 mip 하나의 속성 표본이다(second면 두 번째 — 위 — mip 표본).
Result<IrValueId> SparseVolumeSampleMip(LoweringContext& context, IrValueId texture, IrValueId uvw,
                                        IrValueId mip, uint32 modes, uint32 attribute,
                                        bool second) noexcept {
    auto tile = context.Builder().SparseVolumePageTable(texture, uvw, mip, modes, second);
    if (!tile) {
        return tile;
    }

    return context.Builder().SparseVolumeTileData(texture, tile.Value(), attribute, second);
}

// UE SparseVolumeTextureSample(ME:22212–22296, HT:16087–16167).
Result<void> LowerSparseVolumeSample(LoweringContext& context, bool parameterNode) noexcept {
    SparseVolumeSampleSettings settings;
    auto read = ReadSparseVolumeSampleSettings(context, settings);
    if (!read || !read.Value()) {
        return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
    }

    auto source = SparseVolumeToSample(context, settings.texture, parameterNode);
    if (!source || source.Value() == NoIrValue) {
        return source ? Result<void>::Success() : Result<void>::Failure(source.Error());
    }

    const IrValueId texture = source.Value();
    // 값을 복사한다(아래에서 빌더 값 배열이 옮겨진다).
    const IrValue sampled = context.Builder().Value(texture);
    if (sampled.op == IrOp::Pending) {
        auto pending = context.Builder().Pending(IrFloat(MaxIrComponents),
                                                 static_cast<IrPendingKind>(sampled.immediate[0]),
                                                 static_cast<uint8>(sampled.immediate[1]),
                                                 Guid{sampled.immediate[2], sampled.immediate[3]});
        if (!pending) {
            return Result<void>::Failure(pending.Error());
        }

        for (StringView pin : SparseVolumeAttributePins) {
            if (auto written = context.Output(pin, pending.Value()); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    auto uvw = SparseVolumeCoordinates(context);
    if (!uvw || uvw.Value() == NoIrValue) {
        return uvw ? Result<void>::Success() : Result<void>::Failure(uvw.Error());
    }

    auto mip = SparseVolumeMipLevelOf(context, texture, uvw.Value(), settings);
    if (!mip || mip.Value() == NoIrValue) {
        return mip ? Result<void>::Success() : Result<void>::Failure(mip.Error());
    }

    // 주소 모드는 좌표·mip 검사 뒤다(UE HT:16139 — page table 표본에서 정한다).
    uint32 modes = 0;
    auto addressed = SparseVolumeAddressModes(context, texture, settings.samplerSource, modes);
    if (!addressed || !addressed.Value()) {
        return addressed ? Result<void>::Success() : Result<void>::Failure(addressed.Error());
    }

    const Span<const IrTexture> slots = context.Builder().Textures();
    const uint64 slot = sampled.immediate[3];
    if (slot >= slots.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IrTextureSource slotSource = slots[static_cast<usize>(slot)].source;
    const Guid slotId = slots[static_cast<usize>(slot)].id;
    auto admitted = context.UseSampler(slotSource, slotId, SparseVolumeSamplers);
    if (!admitted || !admitted.Value()) {
        return admitted ? Result<void>::Success() : Result<void>::Failure(admitted.Error());
    }

    auto lower = context.Unary(IrOp::Floor, mip.Value(), NumberRule::FloatOnly);
    auto upper = context.Unary(IrOp::Ceil, mip.Value(), NumberRule::FloatOnly);
    auto fraction = context.Unary(IrOp::Frac, mip.Value(), NumberRule::FloatOnly);
    if (!lower || !upper || !fraction) {
        return Result<void>::Failure(!lower   ? lower.Error()
                                     : !upper ? upper.Error()
                                              : fraction.Error());
    }

    if (lower.Value() == NoIrValue || upper.Value() == NoIrValue || fraction.Value() == NoIrValue) {
        return Result<void>::Success();
    }

    constexpr uint32 Attributes =
        sizeof(SparseVolumeAttributePins) / sizeof(SparseVolumeAttributePins[0]);
    for (uint32 attribute = 0; attribute < Attributes; ++attribute) {
        auto first = SparseVolumeSampleMip(context, texture, uvw.Value(), lower.Value(), modes,
                                           attribute, false);
        auto second = SparseVolumeSampleMip(context, texture, uvw.Value(), upper.Value(), modes,
                                            attribute, true);
        if (!first || !second) {
            return Result<void>::Failure(!first ? first.Error() : second.Error());
        }

        auto combined =
            context.Builder().SparseVolumeCombine(first.Value(), second.Value(), fraction.Value());
        if (!combined) {
            return Result<void>::Failure(combined.Error());
        }

        if (auto written = context.Output(SparseVolumeAttributePins[attribute], combined.Value());
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> LowerSparseVolumeTextureSample(LoweringContext& context) noexcept {
    return LowerSparseVolumeSample(context, false);
}

Result<void> LowerSparseVolumeTextureSampleParameter(LoweringContext& context) noexcept {
    return LowerSparseVolumeSample(context, true);
}

constexpr LoweringEntry SparseVolumeTextureEntries[] = {
    {"Material.SparseVolumeTextureObject", &LowerSparseVolumeTextureObject},
    {"Material.SparseVolumeTextureObjectParameter", &LowerSparseVolumeTextureObjectParameter},
    {"Material.SparseVolumeTextureSample", &LowerSparseVolumeTextureSample},
    {"Material.SparseVolumeTextureSampleParameter", &LowerSparseVolumeTextureSampleParameter},
};

} // namespace

Span<const LoweringEntry> SparseVolumeTextureLowerings() noexcept {
    return SparseVolumeTextureEntries;
}

} // namespace rocks::material::detail
