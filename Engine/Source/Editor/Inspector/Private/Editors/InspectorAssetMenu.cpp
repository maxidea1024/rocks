#include "InspectorAssetMenu.h"

#include "../InspectorAssetLookup.h"
#include "../InspectorLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Meta/EditorMetadata.h>
#include <Object/TypeRegistry.h>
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
class FieldAssetValue : public InspectorAssetValue {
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

protected:
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

private:
    Allocator& allocator_;
    FieldHandle handle_;
    ValueKind kind_ = ValueKind::Opaque;
    bool readOnly_ = false;
    bool clearable_ = true;
};

// struct 행 값 연결이다. 읽기·글·찾아가기는 에셋 멤버의 필드 행 그대로이고, 고르기 조건은 허용
// 형식이며 쓰기는 형식 이름 멤버까지 한 번에 한다.
class StructAssetValue final : public FieldAssetValue {
public:
    StructAssetValue(Allocator& allocator, const FieldHandle& handle, const FieldHandle& asset,
                     bool readOnly, const InspectorAssetReferenceArgs& reference) noexcept
        : FieldAssetValue(allocator, asset, readOnly), handle_(handle),
          assetMember_(reference.assetMember), classMember_(reference.classMember),
          allowedType_(reference.allowedType), filters_(reference.filters) {
    }

    void Write(AssetId asset) noexcept override {
        FieldValue id(GetAllocator());
        id.kind = ValueKind::AssetId;
        id.guid = asset.value;

        FieldValue className(GetAllocator());
        className.kind = ValueKind::Name;
        if (!asset.IsNull()) {
            auto named = ClassNameOf(asset);
            if (!named) {
                // 형식 이름을 모르면 쓰지 않는다(둘이 어긋난 참조를 남기지 않는다).
                Warn("find the type of the asset for", named.Error());
                return;
            }

            className.name = named.Value();
        }

        const InspectorMemberValue members[] = {{.member = assetMember_, .value = &id},
                                                {.member = classMember_, .value = &className}};
        const usize count = classMember_.IsEmpty() ? 1 : 2;
        // 명령의 거절은 원본이 알린다. 여기 오류는 명령을 부르지 못한 것이다.
        if (auto written = handle_.SetMembers(Span<const InspectorMemberValue>(members, count));
            !written) {
            Warn("edit", written.Error());
        }
    }

    Result<bool> Accepts(AssetId asset) const noexcept override {
        auto expected = Expected();
        if (!expected) {
            return Result<bool>::Failure(expected.Error());
        }

        const InspectorAssetContext context = Context();
        return AcceptsAssetFor(TargetFor(context, expected), asset);
    }

    Result<AssetId> Parse(StringView text) const noexcept override {
        auto expected = Expected();
        if (!expected) {
            return Result<AssetId>::Failure(expected.Error());
        }

        const InspectorAssetContext context = Context();
        return ParseAssetFor(TargetFor(context, expected), text);
    }

    Result<AssetId> Selected() const noexcept override {
        auto expected = Expected();
        if (!expected) {
            return Result<AssetId>::Failure(expected.Error());
        }

        const InspectorAssetContext context = Context();
        return SelectedAssetFor(TargetFor(context, expected));
    }

private:
    TypeRegistry& Types() const noexcept {
        return Context().assets->Packages().Registry().Types();
    }

    // 허용 형식 lease다(0이면 빈 lease — 모든 형식). 오류: 세션 없음 NotReady, 형식 조회 오류.
    Result<TypeLease> Expected() const noexcept {
        if (!AssetLookupOpen(Context())) {
            return Result<TypeLease>::Failure(ErrorCode::NotReady);
        }

        if (allowedType_ == TypeId{}) {
            return Result<TypeLease>::Success(TypeLease{});
        }

        return Types().Acquire(allowedType_);
    }

    // context와 expected가 살아 있는 동안 쓴다.
    InspectorAssetTarget TargetFor(const InspectorAssetContext& context,
                                   const Result<TypeLease>& expected) const noexcept {
        return InspectorAssetTarget{
            .context = context,
            .types = Types(),
            .meta = filters_,
            .expected = expected,
            .name = assetMember_,
            .allocator = GetAllocator(),
            .accepts = Delegate<bool(AssetId)>::CreateLambda(
                [row = handle_](AssetId asset) noexcept { return row.RowAcceptsAsset(asset); })};
    }

    // asset 대표 형식의 도구 이름이다(값이 든 Registry의 Name).
    Result<Name> ClassNameOf(AssetId asset) const noexcept {
        const InspectorAssetContext context = Context();
        if (!AssetLookupOpen(context)) {
            return Result<Name>::Failure(ErrorCode::NotReady);
        }

        auto entry = context.assets->Service().Index().FindById(asset);
        if (!entry) {
            return Result<Name>::Failure(entry.Error());
        }

        auto type = Types().Acquire(entry.Value()->type);
        if (!type) {
            return Result<Name>::Failure(type.Error());
        }

        const TypeSchema& schema = type.Value().Schema();
        const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
        return handle_.MakeName(StringView(name.Data(), name.Size()));
    }

    FieldHandle handle_;
    StringView assetMember_;
    StringView classMember_;
    TypeId allowedType_{};
    const FieldEditorMeta* filters_ = nullptr;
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

Result<SharedPtr<InspectorAssetMenu>>
InspectorAssetMenu::ForStruct(Allocator& allocator, const FieldHandle& handle,
                              const ui::Platform& platform, bool readOnly,
                              const InspectorAssetReferenceArgs& reference) noexcept {
    using Out = Result<SharedPtr<InspectorAssetMenu>>;
    const FieldHandle asset = handle.Child(reference.assetMember);
    if (!asset.IsValid() ||
        (!reference.classMember.IsEmpty() && !handle.Child(reference.classMember).IsValid())) {
        return Out::Failure(ErrorCode::NotFound);
    }

    if (asset.Type().kind != ValueKind::AssetId) {
        return Out::Failure(ErrorCode::TypeMismatch);
    }

    auto value = SharedPtr<StructAssetValue>::TryMake(allocator, allocator, handle, asset, readOnly,
                                                      reference);
    if (!value) {
        return Out::Failure(value.Error());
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

    const AssetId shown = current.asset.IsNull() ? value_->Fallback() : current.asset;
    if (shown.IsNull()) {
        return Text(AssetMenuNoneText);
    }

    String name(allocator_);
    if (auto named = value_->DisplayName(shown, name); !named) {
        return Text(AssetMenuMissingText);
    }

    return Text::FromValue(name.View());
}

Text InspectorAssetMenu::ToolTip() const noexcept {
    const Current current = Read();
    const AssetId shown = current.asset.IsNull() ? value_->Fallback() : current.asset;
    const InspectorAssetContext context = value_->Context();
    if (!current.same || current.missing || shown.IsNull() || !AssetLookupOpen(context)) {
        return Label();
    }

    String path(allocator_);
    return AppendAssetPath(context, shown, path) ? Text::FromValue(path.View()) : Label();
}

bool InspectorAssetMenu::ShowsFallback() const noexcept {
    const Current current = Read();
    return current.same && !current.missing && current.asset.IsNull() &&
           !value_->Fallback().IsNull();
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

Result<void> InspectorAssetMenu::CheckDrop(AssetId asset) const noexcept {
    if (value_->IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    auto accepted = value_->Accepts(asset);
    if (!accepted) {
        return Result<void>::Failure(accepted.Error());
    }

    return accepted.Value() ? Result<void>::Success()
                            : Result<void>::Failure(ErrorCode::TypeMismatch);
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
