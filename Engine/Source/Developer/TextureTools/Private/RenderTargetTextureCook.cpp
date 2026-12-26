#include <TextureTools/RenderTargetTextureCook.h>

#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <TextureTools/TextureCook.h>

// render target 에셋의 쿠킹과 편집 규칙이다(Docs/Design/RenderTargetTexture.ko.md 4.3절).
namespace rocks {

namespace {

// 쿠킹이 쓰는 동안 바꾸는 칸이다.
struct RenderTargetCookFields {
    TextureSamplerSettings sampler;
    uint8 srgb = 0;
};

Result<void> FailRenderTargetCook(const CookContext& context, AssetDiagnosticCode code,
                                  ErrorCode error, uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

// 객체의 칸과 fields를 맞바꾼다(두 번 부르면 처음으로 돌아온다).
Result<void> ExchangeCookFields(const CookContext& context, ObjectHandle asset,
                                RenderTargetCookFields& fields) noexcept {
    auto borrowed = context.registry->ResolveForWrite<RenderTargetTexture>(context.access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    RenderTargetTexture& texture = *value.Value();
    const RenderTargetCookFields previous{texture.platformData.sampler, texture.srgb};
    texture.platformData.sampler = fields.sampler;
    texture.srgb = fields.srgb;
    fields = previous;
    return Result<void>::Success();
}

Result<void> NormalizeRenderTargetHook(const AssetTypeHookContext& context,
                                       Span<const StringView> assignedFields) noexcept {
    (void)assignedFields;
    auto lease = context.registry.AcquireType(context.access, context.object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    TextureDimension dimension = TextureDimension::Texture2D;
    if (!RenderTargetDimensionOf(lease.Value(), dimension)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto borrowed =
        context.registry.ResolveForWrite<RenderTargetTexture>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    NormalizeRenderTargetSettings(*value.Value(), dimension);
    return Result<void>::Success();
}

} // namespace

TextureSamplerSettings RenderTargetCookSampler(const RenderTargetTexture& texture,
                                               TextureDimension dimension,
                                               const TextureLodGroup& group) noexcept {
    TextureSamplerSettings sampler;
    sampler.filter = TextureCookSamplerFilter(texture.filter, group);
    // 음수 maxAniso는 프로필 검증이 거른다(0 = 전역 값).
    sampler.maxAniso = group.maxAniso > 0 ? static_cast<uint32>(group.maxAniso) : 0u;
    sampler.addressU = TextureAddress::Clamp;
    sampler.addressV = TextureAddress::Clamp;
    sampler.addressW = TextureAddress::Clamp;
    if (dimension == TextureDimension::Texture2D) {
        const auto& typed = static_cast<const RenderTargetTexture2D&>(texture);
        sampler.addressU = typed.addressX;
        sampler.addressV = typed.addressY;
    } else if (dimension == TextureDimension::Texture2DArray) {
        const auto& typed = static_cast<const RenderTargetTexture2DArray&>(texture);
        sampler.addressU = typed.addressX;
        sampler.addressV = typed.addressY;
    }

    return sampler;
}

Result<void> RenderTargetTextureCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto asset = registry.FindChild(context.access, context.package, "");
    if (!asset) {
        return FailRenderTargetCook(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(context.access, asset.Value());
    if (!type) {
        return FailRenderTargetCook(context, AssetDiagnosticCode::None, type.Error());
    }

    TextureDimension dimension = TextureDimension::Texture2D;
    if (!RenderTargetDimensionOf(type.Value(), dimension)) {
        return FailRenderTargetCook(context, AssetDiagnosticCode::TypeMismatch,
                                    ErrorCode::TypeMismatch);
    }

    RenderTargetCookFields fields;
    {
        auto borrowed = registry.Resolve<RenderTargetTexture>(context.access, asset.Value());
        if (!borrowed) {
            return FailRenderTargetCook(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return FailRenderTargetCook(context, AssetDiagnosticCode::None, value.Error());
        }

        const RenderTargetTexture& texture = *value.Value();
        const RenderTargetTextureIssue issue =
            CheckRenderTargetDesc(ReadRenderTargetDesc(texture, dimension));
        if (issue != RenderTargetTextureIssue::None) {
            return FailRenderTargetCook(context, AssetDiagnosticCode::InvalidSetting,
                                        ErrorCode::InvalidArgument, static_cast<uint64>(issue));
        }

        fields.sampler = RenderTargetCookSampler(
            texture, dimension, FindTextureLodGroup(*context.profile, texture.lodGroup));
        fields.srgb = texture.targetFormat == RenderTargetTextureFormat::RGBA8Srgb ? 1 : 0;
    }

    if (auto filled = ExchangeCookFields(context, asset.Value(), fields); !filled) {
        return FailRenderTargetCook(context, AssetDiagnosticCode::None, filled.Error());
    }

    Result<void> cooked = WriteCookedPackage(context, 0);
    Result<void> restored = ExchangeCookFields(context, asset.Value(), fields);
    if (!cooked) {
        return cooked;
    }

    return restored ? Result<void>::Success()
                    : FailRenderTargetCook(context, AssetDiagnosticCode::None, restored.Error());
}

Result<void> RegisterRenderTargetTextureCookProcessor(void* state,
                                                      CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<RenderTargetTexture>(),
                          *static_cast<const RenderTargetTextureCookProcessor*>(state));
}

Result<void>
RegisterRenderTargetTextureTypeHooks(AssetTypeHookTable& table,
                                     Array<AssetTypeHookRegistration>& tokens) noexcept {
    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    AssetTypeHooks hooks;
    hooks.normalizeSettings = &NormalizeRenderTargetHook;
    auto registered = table.Register(TypeIdOf<RenderTargetTexture>(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    (void)tokens.TryPushBack(Move(registered.Value()));
    return Result<void>::Success();
}

} // namespace rocks
