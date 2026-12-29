#include "FontCookSupport.h"

#include <Object/ObjectRegistry.h>

namespace rocks::font_cook {

Result<void> Fail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail) noexcept {
    if (context.failure != nullptr) {
        const bool described = error != ErrorCode::OutOfMemory;
        *context.failure = AssetDiagnostic{};
        context.failure->code = described ? code : AssetDiagnosticCode::None;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = described ? detail : 0;
    }

    return Result<void>::Failure(error);
}

Result<ObjectHandle> FindAsset(const CookContext& context, TypeId type) noexcept {
    using Out = Result<ObjectHandle>;
    auto asset = context.registry->FindChild(context.access, context.package, "");
    if (!asset) {
        return Out::Failure(Fail(context, AssetDiagnosticCode::None, asset.Error()).Error());
    }

    auto actual = context.registry->AcquireType(context.access, asset.Value());
    if (!actual) {
        return Out::Failure(Fail(context, AssetDiagnosticCode::None, actual.Error()).Error());
    }

    if (actual.Value().Id() != type) {
        return Out::Failure(
            Fail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch).Error());
    }

    return Out::Success(asset.Value());
}

StringView AssetPath(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
}

} // namespace rocks::font_cook
