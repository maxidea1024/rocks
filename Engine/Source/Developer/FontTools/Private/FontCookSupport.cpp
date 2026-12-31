#include "FontCookSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <TargetProfiles/TargetProfile.h>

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

Result<Span<const uint8>> ReadBulk(const CookContext& context, const BulkDataRef& ref,
                                   Array<uint8>& scratch) noexcept {
    using Out = Result<Span<const uint8>>;
    if (context.bulkSource == nullptr) {
        return Out::Failure(
            Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument).Error());
    }

    auto read = context.bulkSource->ReadTransientBulk(ref, scratch);
    if (!read) {
        return Out::Failure(
            Fail(context, AssetDiagnosticCode::InvalidSource, read.Error()).Error());
    }

    return Out::Success(read.Value());
}

Result<BulkDataRef> PlaceBulk(const CookContext& context, const BulkDataRef& source,
                              Span<const uint8> bytes, PackageBulkPlacement placement,
                              CookChainedBulkSource& bulk) noexcept {
    using Out = Result<BulkDataRef>;
    if (context.profile->graphicsBackends.IsEmpty()) {
        return Out::Success(BulkDataRef{});
    }

    auto placed = bulk.Add(bytes, placement);
    if (!placed) {
        return Out::Failure(Fail(context, AssetDiagnosticCode::None, placed.Error()).Error());
    }

    // Add는 받은 byte의 해시를 새로 계산하므로, 손상된 원본이 새 해시로 통과하지 않게 견준다.
    if (placed.Value().rawBytes != source.rawBytes || placed.Value().hash != source.hash) {
        return Out::Failure(
            Fail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData).Error());
    }

    return placed;
}

} // namespace rocks::font_cook
