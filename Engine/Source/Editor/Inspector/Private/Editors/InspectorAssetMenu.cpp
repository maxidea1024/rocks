#include "InspectorAssetMenu.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Meta/EditorMetadata.h>
#include <UiFramework/Layout/SizeBox.h>

// 에셋 칸 값·메뉴 상태다(Docs/Design/RocksStrata 33.13절 5 — UE SPropertyMenuAssetPicker OnEdit·
// OnCopy·OnPaste·CanPaste·OnClear·OnAssetSelected, 29장 ST6d5 값 연결).
namespace rocks::editor {

namespace {

constexpr TextLiteral AssetMenuNoneText = Loc("Inspector.Asset.None", "None");
constexpr TextLiteral AssetMenuMissingText = Loc("Inspector.Asset.Missing", "Missing Asset");

bool IsAssetObjectKind(ValueKind kind) noexcept {
    return kind == ValueKind::ObjectReference || kind == ValueKind::WeakObjectReference;
}

// 필드 행 값 연결이다(FieldHandle — 33.13절 5 동작 그대로).
class FieldAssetValue final : public InspectorAssetValue {
public:
    FieldAssetValue(Allocator& allocator, const FieldHandle& handle, bool readOnly) noexcept
        : allocator_(allocator), handle_(handle), kind_(handle.Type().kind), readOnly_(readOnly) {
        const FieldSchema* field = handle.Field();
        clearable_ = field == nullptr || field->editor == nullptr ||
                     !HasFlag(field->editor->flags, FieldEditFlags::NoClear);
    }

    Current Read() const noexcept override {
        FieldValue value(allocator_);
        auto read = handle_.Read(value);
        if (!read || read.Value() == InspectorValueState::Multiple) {
            return {};
        }

        Current current{.same = true};
        if (IsAssetObjectKind(kind_)) {
            // 대표 객체가 아니면(하위 객체) 고름 없음, 패키지를 모르면 에셋도 없다.
            bool representative = false;
            auto asset = handle_.AssetOfObject(value.reference, representative);
            if (asset) {
                current.asset = asset.Value();
                current.pickable = value.reference.IsNull() || representative;
            } else {
                current.missing = !value.reference.IsNull();
            }

            return current;
        }

        // Soft 값의 객체 경로가 비어 있지 않으면(에셋 안 하위 객체) 고름 없음이다(29.7절 한계).
        current.asset = AssetId{.value = value.guid};
        current.pickable = value.kind != ValueKind::SoftObjectReference || value.string.IsEmpty();
        return current;
    }

    bool IsReadOnly() const noexcept override {
        return readOnly_;
    }

    bool IsClearable() const noexcept override {
        return clearable_;
    }

    void Write(AssetId asset) noexcept override {
        FieldValue value(allocator_);
        value.kind = kind_;
        if (IsAssetObjectKind(kind_)) {
            if (!asset.IsNull()) {
                auto object = handle_.OpenAssetObject(asset);
                if (!object) {
                    // 값을 만들지 못하면(에셋 열기 실패 등) 쓰지 않는다.
                    WarnHandleError(handle_, "open the asset for", object.Error());
                    return;
                }

                value.reference = object.Value();
            }
        } else {
            // Soft는 빈 객체 경로(대표 객체)로 쓴다 — 새 FieldValue의 string은 비어 있다.
            value.guid = asset.value;
        }

        SubmitValue(handle_, value);
    }

    Result<bool> Accepts(AssetId asset) const noexcept override {
        return handle_.AcceptsAsset(asset);
    }

    Result<void> DisplayName(AssetId asset, String& out) const noexcept override {
        return handle_.AssetDisplayName(asset, out);
    }

    Result<void> ReferenceText(String& out) const noexcept override {
        return handle_.AssetReference(out);
    }

    Result<AssetId> Parse(StringView text) const noexcept override {
        return handle_.ParseAsset(text);
    }

    Result<AssetId> Selected() const noexcept override {
        return handle_.SelectedAsset();
    }

    Result<void> BrowseTo() const noexcept override {
        return handle_.BrowseToAsset();
    }

    bool CanEditAsset() const noexcept override {
        return handle_.CanEditAsset();
    }

    Result<void> EditAsset() const noexcept override {
        return handle_.EditAsset();
    }

    InspectorAssetContext Context() const noexcept override {
        return handle_.AssetContext();
    }

    void Warn(StringView action, ErrorCode error) const noexcept override {
        WarnHandleError(handle_, action, error);
    }

private:
    Allocator& allocator_;
    FieldHandle handle_;
    ValueKind kind_ = ValueKind::Opaque;
    bool readOnly_ = false;
    bool clearable_ = true;
};

} // namespace

InspectorAssetMenu::InspectorAssetMenu(Allocator& allocator, SharedPtr<InspectorAssetValue> value,
                                       const ui::Platform& platform) noexcept
    : allocator_(allocator), value_(Move(value)), platform_(platform) {
}

Result<SharedPtr<InspectorAssetMenu>> InspectorAssetMenu::ForField(Allocator& allocator,
                                                                   const FieldHandle& handle,
                                                                   const ui::Platform& platform,
                                                                   bool readOnly) noexcept {
    auto value = SharedPtr<FieldAssetValue>::TryMake(allocator, allocator, handle, readOnly);
    if (!value) {
        return Result<SharedPtr<InspectorAssetMenu>>::Failure(value.Error());
    }

    return SharedPtr<InspectorAssetMenu>::TryMake(
        allocator, allocator, SharedPtr<InspectorAssetValue>(Move(value.Value())), platform);
}

Text InspectorAssetMenu::Label() const noexcept {
    const Current current = Read();
    if (!current.same) {
        return Text(InspectorMultipleValuesText);
    }

    if (current.missing) {
        return Text(AssetMenuMissingText);
    }

    if (current.asset.IsNull()) {
        return Text(AssetMenuNoneText);
    }

    String name(allocator_);
    if (auto named = value_->DisplayName(current.asset, name); !named) {
        return Text(AssetMenuMissingText);
    }

    return Text::FromValue(name.View());
}

bool InspectorAssetMenu::HasValue() const noexcept {
    const Current current = Read();
    return current.same && !current.asset.IsNull();
}

bool InspectorAssetMenu::CanEdit() const noexcept {
    return value_->CanEditAsset();
}

void InspectorAssetMenu::Edit() const noexcept {
    if (auto opened = value_->EditAsset(); !opened) {
        value_->Warn("edit the asset of", opened.Error());
    }
}

bool InspectorAssetMenu::CanCopy() const noexcept {
    return platform_.writeClipboardText != nullptr && HasValue();
}

void InspectorAssetMenu::Copy() const noexcept {
    if (platform_.writeClipboardText == nullptr) {
        value_->Warn("copy the asset of", ErrorCode::NotReady);
        return;
    }

    String text(allocator_);
    if (auto made = value_->ReferenceText(text); !made) {
        value_->Warn("copy the asset of", made.Error());
        return;
    }

    if (auto written = platform_.writeClipboardText(text.View()); !written) {
        value_->Warn("copy the asset of", written.Error());
    }
}

bool InspectorAssetMenu::CanPaste() const noexcept {
    if (value_->IsReadOnly() || platform_.readClipboardText == nullptr) {
        return false;
    }

    String text(allocator_);
    return platform_.readClipboardText(text).IsOk() && value_->Parse(text.View()).IsOk();
}

void InspectorAssetMenu::Paste() noexcept {
    if (platform_.readClipboardText == nullptr) {
        value_->Warn("paste an asset into", ErrorCode::NotReady);
        return;
    }

    String text(allocator_);
    if (auto read = platform_.readClipboardText(text); !read) {
        value_->Warn("paste an asset into", read.Error());
        return;
    }

    // 못 찾거나 맞지 않으면 쓰지 않는다(조용히 넘기지 않는다).
    auto asset = value_->Parse(text.View());
    if (!asset) {
        value_->Warn("paste an asset into", asset.Error());
        return;
    }

    Pick(asset.Value());
}

bool InspectorAssetMenu::CanClear() const noexcept {
    return value_->IsClearable() && !value_->IsReadOnly();
}

void InspectorAssetMenu::Clear() noexcept {
    Pick(AssetId{});
}

void InspectorAssetMenu::Pick(AssetId asset) noexcept {
    value_->Write(asset);
}

void InspectorAssetMenu::UseSelected() noexcept {
    auto picked = value_->Selected();
    if (!picked) {
        // 맞는 선택이 없으면 쓰지 않는다(조용히 넘기지 않는다).
        value_->Warn("use the selected asset for", picked.Error());
        return;
    }

    Pick(picked.Value());
}

void InspectorAssetMenu::Browse() const noexcept {
    if (auto browsed = value_->BrowseTo(); !browsed) {
        value_->Warn("browse to the asset of", browsed.Error());
    }
}

bool InspectorAssetMenu::CanBrowse() const noexcept {
    return HasValue();
}

Result<SharedPtr<ui::Element>>
InspectorAssetMenu::MakeBrowser(const SharedPtr<InspectorAssetMenu>& menu,
                                Delegate<void()>&& onPicked) noexcept {
    if (!menu) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = menu->allocator_;
    ShellAssetBrowsing* browsing = menu->value_->Context().browsing;
    if (browsing == nullptr || !browsing->CanMakeAssetPicker()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto picked = SharedPtr<Delegate<void()>>::TryMake(allocator, Move(onPicked));
    if (!picked) {
        return Result<SharedPtr<ui::Element>>::Failure(picked.Error());
    }

    const WeakPtr<InspectorAssetMenu> weak(menu);
    const SharedPtr<Delegate<void()>> done = picked.Value();
    const auto choose = [weak, done](Span<const AssetId> ids) noexcept {
        const SharedPtr<InspectorAssetMenu> self = weak.Lock();
        if (!self || ids.IsEmpty()) {
            return;
        }

        self->Pick(ids[0]);
        if (done->IsBound()) {
            done->Execute();
        }
    };
    const SharedPtr<InspectorAssetValue> value = menu->value_;
    const Current current = menu->Read();
    auto picker = browsing->MakeAssetPicker(
        {.filter = AssetPickerFilter::CreateLambda([value](AssetId asset) noexcept {
             auto accepted = value->Accepts(asset);
             return accepted && accepted.Value();
         }),
         .selection = AssetPickerSelectionMode::Single,
         .view = AssetPickerViewMode::List,
         .initialSelection = current.same && current.pickable ? current.asset : AssetId{},
         .focusSearch = true,
         .onSelected = AssetPickerCallback::CreateLambda(choose),
         .onConfirmed = AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return picker;
    }

    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Result<SharedPtr<ui::Element>>::Failure(box.Error());
    }

    Result<void> built = box.Value()->TryAddChild(picker.Value());
    if (built) {
        built = box.Value()->SetWidthOverride(InspectorAssetBrowserSize.x);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(InspectorAssetBrowserSize.y);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(box.Value());
}

} // namespace rocks::editor
