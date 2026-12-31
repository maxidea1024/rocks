#include <TextureTools/RuntimeVirtualTextureCook.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/ObjectRegistry.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 런타임 가상 텍스처 에셋의 쿠킹이다(Docs/Design/VirtualTexture 5.1절).
namespace rocks {

namespace {

Result<void> FailVirtualTextureCook(const CookContext& context, AssetDiagnosticCode code,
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

} // namespace

Result<void> RuntimeVirtualTextureCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto asset = registry.FindChild(context.access, context.package, "");
    if (!asset) {
        return FailVirtualTextureCook(context, AssetDiagnosticCode::None, asset.Error());
    }

    {
        auto borrowed = registry.Resolve<RuntimeVirtualTexture>(context.access, asset.Value());
        if (!borrowed) {
            return FailVirtualTextureCook(context,
                                          borrowed.Error() == ErrorCode::TypeMismatch
                                              ? AssetDiagnosticCode::TypeMismatch
                                              : AssetDiagnosticCode::None,
                                          borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return FailVirtualTextureCook(context, AssetDiagnosticCode::None, value.Error());
        }

        const RuntimeVirtualTextureIssue issue =
            CheckRuntimeVirtualTexture(value.Value()->Values());
        if (issue != RuntimeVirtualTextureIssue::None) {
            return FailVirtualTextureCook(context, AssetDiagnosticCode::InvalidSetting,
                                          ErrorCode::InvalidArgument, static_cast<uint64>(issue));
        }
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterRuntimeVirtualTextureCookProcessor(void* state,
                                                        CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<RuntimeVirtualTexture>(),
                          *static_cast<const RuntimeVirtualTextureCookProcessor*>(state));
}

} // namespace rocks
