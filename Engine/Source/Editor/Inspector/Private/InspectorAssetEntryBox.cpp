#include "Editors/InspectorAssetLine.h"
#include "InspectorEntryAssetValue.h"

#include <Inspector/InspectorAssetEntryBox.h>

namespace rocks::editor {

namespace {

// 에셋 id 값 연결이다.
class EntryIdValue final : public InspectorEntryAssetValue {
public:
    EntryIdValue(Allocator& allocator, const InspectorAssetContext& context,
                 InspectorAssetEntryArgs&& args) noexcept
        : InspectorEntryAssetValue(allocator, context, args.allowedType, args.allowClear,
                                   Move(args.enabled), Move(args.accepts), Move(args.status)),
          current_(Move(args.current)), onChanged_(Move(args.onChanged)),
          fallback_(Move(args.fallback)) {
    }

    Current Read() const noexcept override {
        const InspectorEntryStatus status = Status();
        return status == InspectorEntryStatus::Value
                   ? Current{.same = true, .pickable = true, .asset = current_.Execute()}
                   : ReadStatus(status);
    }

    AssetId Fallback() const noexcept override {
        return fallback_.IsBound() ? fallback_.Execute() : AssetId{};
    }

    void Write(AssetId asset) noexcept override {
        // 켜짐은 getter라 Refresh 전에도 바뀔 수 있다.
        if (IsReadOnly() || (asset.IsNull() && !IsClearable())) {
            Warn(asset.IsNull() ? "clear" : "change", ErrorCode::PermissionDenied);
            return;
        }

        if (!asset.IsNull()) {
            auto accepted = Accepts(asset);
            if (!accepted || !accepted.Value()) {
                Warn("change", accepted ? ErrorCode::TypeMismatch : accepted.Error());
                return;
            }
        }

        if (Status() != InspectorEntryStatus::Value || !(asset == current_.Execute())) {
            onChanged_.Execute(asset);
        }
    }

private:
    Delegate<AssetId()> current_;
    Delegate<void(AssetId)> onChanged_;
    Delegate<AssetId()> fallback_;
};

} // namespace

InspectorAssetEntryBox::InspectorAssetEntryBox(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical) {
}

InspectorAssetEntryBox::~InspectorAssetEntryBox() noexcept = default;

Result<SharedPtr<InspectorAssetEntryBox>>
InspectorAssetEntryBox::Make(Allocator& allocator, const InspectorRowUi& ui,
                             InspectorAssetEntryArgs&& args) noexcept {
    using Out = Result<SharedPtr<InspectorAssetEntryBox>>;
    if (!args.current.IsBound() || !args.onChanged.IsBound() || !ui.shaper) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const TypeId allowedType = args.allowedType;
    auto value = SharedPtr<EntryIdValue>::TryMake(allocator, allocator, ui.assets, Move(args));
    if (!value) {
        return Out::Failure(value.Error());
    }

    auto parts = MakeInspectorEntryParts(allocator, ui, allowedType,
                                         SharedPtr<InspectorAssetValue>(Move(value.Value())));
    if (!parts) {
        return Out::Failure(parts.Error());
    }

    auto box = SharedPtr<InspectorAssetEntryBox>::TryMake(allocator, allocator);
    if (!box) {
        return Out::Failure(box.Error());
    }

    box.Value()->menu_ = Move(parts.Value().menu);
    box.Value()->line_ = Move(parts.Value().line);
    if (auto added = box.Value()->TryAddChild(box.Value()->line_); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(box.Value());
}

Result<void> InspectorAssetEntryBox::Refresh() noexcept {
    return line_ ? line_->Refresh() : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::editor
