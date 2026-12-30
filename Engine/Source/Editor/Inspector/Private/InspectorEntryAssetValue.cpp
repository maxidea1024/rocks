#include "InspectorEntryAssetValue.h"

#include "InspectorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

namespace {

// Warning 로그의 칸 이름이다.
constexpr StringView EntryLogName = "an asset entry box";

} // namespace

InspectorEntryAssetValue::InspectorEntryAssetValue(
    Allocator& allocator, const InspectorAssetContext& context, TypeId allowedType, bool allowClear,
    Delegate<bool()>&& enabled, Delegate<bool(AssetId)>&& accepts,
    Delegate<InspectorEntryStatus()>&& status) noexcept
    : allocator_(allocator), context_(context), allowedType_(allowedType), allowClear_(allowClear),
      enabled_(Move(enabled)), accepts_(Move(accepts)), status_(Move(status)) {
}

bool InspectorEntryAssetValue::IsReadOnly() const noexcept {
    return enabled_.IsBound() && !enabled_.Execute();
}

bool InspectorEntryAssetValue::IsClearable() const noexcept {
    return allowClear_;
}

Result<bool> InspectorEntryAssetValue::Accepts(AssetId asset) const noexcept {
    auto expected = Expected();
    if (!expected) {
        return Result<bool>::Failure(expected.Error());
    }

    return AcceptsAssetFor(TargetFor(expected), asset);
}

Result<void> InspectorEntryAssetValue::DisplayName(AssetId asset, String& out) const noexcept {
    if (!AssetLookupOpen(context_)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return AppendAssetDisplayName(context_, asset, out);
}

Result<void> InspectorEntryAssetValue::ReferenceText(String& out) const noexcept {
    auto asset = CurrentAsset();
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return AppendAssetReferenceText(context_, Types(), asset.Value(), out);
}

Result<AssetId> InspectorEntryAssetValue::Parse(StringView text) const noexcept {
    auto expected = Expected();
    if (!expected) {
        return Result<AssetId>::Failure(expected.Error());
    }

    return ParseAssetFor(TargetFor(expected), text);
}

Result<AssetId> InspectorEntryAssetValue::Selected() const noexcept {
    auto expected = Expected();
    if (!expected) {
        return Result<AssetId>::Failure(expected.Error());
    }

    return SelectedAssetFor(TargetFor(expected));
}

Result<void> InspectorEntryAssetValue::BrowseTo() const noexcept {
    if (context_.browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto asset = CurrentAsset();
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return ShowAssetInBrowser(context_, asset.Value());
}

bool InspectorEntryAssetValue::CanEditAsset() const noexcept {
    auto asset = CurrentAsset();
    return asset && CanOpenAssetEditor(context_, asset.Value());
}

Result<void> InspectorEntryAssetValue::EditAsset() const noexcept {
    auto asset = CurrentAsset();
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return OpenAssetEditor(context_, asset.Value());
}

InspectorAssetContext InspectorEntryAssetValue::Context() const noexcept {
    return context_;
}

void InspectorEntryAssetValue::Warn(StringView action, ErrorCode error) const noexcept {
    Log::Warning(LogInspector, "The Inspector could not {Action} {Field} ({Error})", action,
                 EntryLogName, ErrorCodeName(error));
}

InspectorEntryStatus InspectorEntryAssetValue::Status() const noexcept {
    return status_.IsBound() ? status_.Execute() : InspectorEntryStatus::Value;
}

InspectorAssetValue::Current
InspectorEntryAssetValue::ReadStatus(InspectorEntryStatus status) noexcept {
    const bool isMissing = status == InspectorEntryStatus::Missing;
    return {.same = isMissing, .missing = isMissing};
}

TypeRegistry& InspectorEntryAssetValue::Types() const noexcept {
    return context_.assets->Packages().Registry().Types();
}

Result<AssetId> InspectorEntryAssetValue::CurrentAsset() const noexcept {
    if (!AssetLookupOpen(context_)) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const Current current = Read();
    if (current.asset.IsNull()) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    return Result<AssetId>::Success(current.asset);
}

Result<TypeLease> InspectorEntryAssetValue::Expected() const noexcept {
    if (!AssetLookupOpen(context_)) {
        return Result<TypeLease>::Failure(ErrorCode::NotReady);
    }

    if (allowedType_ == TypeId{}) {
        return Result<TypeLease>::Success(TypeLease{});
    }

    return Types().Acquire(allowedType_);
}

InspectorAssetTarget
InspectorEntryAssetValue::TargetFor(const Result<TypeLease>& expected) const noexcept {
    InspectorAssetTarget target{.context = context_,
                                .types = Types(),
                                .meta = nullptr,
                                .expected = expected,
                                .name = EntryLogName,
                                .allocator = allocator_};
    if (accepts_.IsBound()) {
        target.accepts = Delegate<bool(AssetId)>::CreateLambda(
            [this](AssetId asset) noexcept { return accepts_.Execute(asset); });
    }

    return target;
}

Result<InspectorEntryParts> MakeInspectorEntryParts(Allocator& allocator, const InspectorRowUi& ui,
                                                    TypeId allowedType,
                                                    SharedPtr<InspectorAssetValue> value) noexcept {
    using Out = Result<InspectorEntryParts>;
    if (allowedType != TypeId{} && AssetLookupOpen(ui.assets)) {
        auto allowed = ui.assets.assets->Packages().Registry().Types().Acquire(allowedType);
        if (!allowed) {
            return Out::Failure(allowed.Error());
        }
    }

    auto menu =
        SharedPtr<InspectorAssetMenu>::TryMake(allocator, allocator, Move(value), ui.platform);
    if (!menu) {
        return Out::Failure(menu.Error());
    }

    auto line = InspectorAssetLine::Make(allocator, menu.Value(), ui.shaper, ui.fontSize);
    if (!line) {
        return Out::Failure(line.Error());
    }

    return Out::Success({.menu = menu.Value(), .line = line.Value()});
}

} // namespace rocks::editor
