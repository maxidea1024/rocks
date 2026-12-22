#include "Editors/InspectorAssetLine.h"
#include "Editors/InspectorAssetMenu.h"
#include "InspectorAssetLookup.h"
#include "InspectorLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 공개 에셋 칸(Docs/Design/RocksStrata 29장 ST6d 세부 7 ST6d5 — UE SObjectPropertyEntryBox).
namespace rocks::editor {

namespace {

// 칸 줄과 아래 줄 사이 여백이다(값 칸 단추 여백과 같다).
constexpr float EntryContentGap = InspectorValueButtonGap;

// Warning 로그의 칸 이름이다.
constexpr StringView EntryLogName = "an asset entry box";

// 공개 에셋 칸 값 연결이다(getter·콜백 — 필드 행 연결과 같은 메뉴 동작).
class EntryAssetValue final : public InspectorAssetValue {
public:
    EntryAssetValue(Allocator& allocator, const InspectorAssetContext& context,
                    InspectorObjectEntryArgs&& args) noexcept
        : allocator_(allocator), context_(context), allowedType_(args.allowedType),
          current_(Move(args.current)), onChanged_(Move(args.onChanged)),
          enabled_(Move(args.enabled)), allowClear_(args.allowClear) {
    }

    Current Read() const noexcept override {
        Current current{.same = true};
        const ObjectHandle object = current_.Execute();
        if (object.IsNull()) {
            current.pickable = true;
            return current;
        }

        // 세션이 없거나 패키지를 모르면 에셋도 없다 — "Missing Asset"(필드 행 객체 참조 칸과
        // 같다).
        current.missing = true;
        if (!AssetLookupOpen(context_)) {
            return current;
        }

        bool representative = false;
        if (auto asset = PackageAssetOf(context_, object, representative); asset) {
            current.asset = asset.Value();
            current.pickable = representative;
            current.missing = false;
        }

        return current;
    }

    bool IsReadOnly() const noexcept override {
        return enabled_.IsBound() && !enabled_.Execute();
    }

    bool IsClearable() const noexcept override {
        return allowClear_;
    }

    void Write(AssetId asset) noexcept override {
        // 켜짐은 getter라 Refresh 전에도 바뀔 수 있다 — 꺼졌으면 쓰지 않는다.
        if (IsReadOnly()) {
            Warn("change", ErrorCode::PermissionDenied);
            return;
        }

        ObjectHandle object{};
        if (!asset.IsNull()) {
            auto expected = Expected();
            auto opened = expected ? OpenAssetRepresentative(TargetFor(expected), asset)
                                   : Result<ObjectHandle>::Failure(expected.Error());
            if (!opened) {
                // 값을 만들지 못하면(에셋 열기 실패 등) 부르지 않는다.
                Warn("open the asset for", opened.Error());
                return;
            }

            object = opened.Value();
        } else if (!allowClear_) {
            Warn("clear", ErrorCode::PermissionDenied);
            return;
        }

        if (object == current_.Execute()) {
            return;
        }

        onChanged_.Execute(object);
    }

    Result<bool> Accepts(AssetId asset) const noexcept override {
        auto expected = Expected();
        if (!expected) {
            return Result<bool>::Failure(expected.Error());
        }

        return AcceptsAssetFor(TargetFor(expected), asset);
    }

    Result<void> DisplayName(AssetId asset, String& out) const noexcept override {
        if (!AssetLookupOpen(context_)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        return AppendAssetDisplayName(context_, asset, out);
    }

    Result<void> ReferenceText(String& out) const noexcept override {
        auto asset = CurrentAsset();
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        return AppendAssetReferenceText(context_, Types(), asset.Value(), out);
    }

    Result<AssetId> Parse(StringView text) const noexcept override {
        auto expected = Expected();
        if (!expected) {
            return Result<AssetId>::Failure(expected.Error());
        }

        return ParseAssetFor(TargetFor(expected), text);
    }

    Result<AssetId> Selected() const noexcept override {
        auto expected = Expected();
        if (!expected) {
            return Result<AssetId>::Failure(expected.Error());
        }

        return SelectedAssetFor(TargetFor(expected));
    }

    Result<void> BrowseTo() const noexcept override {
        if (context_.browsing == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto asset = CurrentAsset();
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        return ShowAssetInBrowser(context_, asset.Value());
    }

    bool CanEditAsset() const noexcept override {
        auto asset = CurrentAsset();
        return asset && CanOpenAssetEditor(context_, asset.Value());
    }

    Result<void> EditAsset() const noexcept override {
        auto asset = CurrentAsset();
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        return OpenAssetEditor(context_, asset.Value());
    }

    ShellAssetBrowsing* Browsing() const noexcept override {
        return context_.browsing;
    }

    void Warn(StringView action, ErrorCode error) const noexcept override {
        Log::Warning(LogInspector, "The Inspector could not {Action} {Field} ({Error})", action,
                     EntryLogName, ErrorCodeName(error));
    }

private:
    TypeRegistry& Types() const noexcept {
        return context_.assets->Packages().Registry().Types();
    }

    // 지금 값의 에셋이다(빈 값·모르는 패키지 NotFound, 세션 없음 NotReady).
    Result<AssetId> CurrentAsset() const noexcept {
        if (!AssetLookupOpen(context_)) {
            return Result<AssetId>::Failure(ErrorCode::NotReady);
        }

        const Current current = Read();
        if (current.asset.IsNull()) {
            return Result<AssetId>::Failure(ErrorCode::NotFound);
        }

        return Result<AssetId>::Success(current.asset);
    }

    // 허용 타입 lease다(0이면 빈 lease — 모든 타입). 오류: 세션 없음 NotReady, 타입 조회 오류.
    Result<TypeLease> Expected() const noexcept {
        if (!AssetLookupOpen(context_)) {
            return Result<TypeLease>::Failure(ErrorCode::NotReady);
        }

        if (allowedType_ == TypeId{}) {
            return Result<TypeLease>::Success(TypeLease{});
        }

        return Types().Acquire(allowedType_);
    }

    // expected로 고르는 조건이다(expected가 살아 있는 동안 쓴다).
    InspectorAssetTarget TargetFor(const Result<TypeLease>& expected) const noexcept {
        return InspectorAssetTarget{.context = context_,
                                    .types = Types(),
                                    .meta = nullptr,
                                    .expected = expected,
                                    .name = EntryLogName,
                                    .allocator = allocator_};
    }

    Allocator& allocator_;
    InspectorAssetContext context_;
    TypeId allowedType_{};
    Delegate<ObjectHandle()> current_;
    Delegate<void(ObjectHandle)> onChanged_;
    Delegate<bool()> enabled_;
    bool allowClear_ = true;
};

} // namespace

InspectorObjectEntryBox::InspectorObjectEntryBox(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical) {
}

InspectorObjectEntryBox::~InspectorObjectEntryBox() noexcept = default;

Result<SharedPtr<InspectorObjectEntryBox>>
InspectorObjectEntryBox::Make(Allocator& allocator, const InspectorRowUi& ui,
                              InspectorObjectEntryArgs&& args) noexcept {
    using Out = Result<SharedPtr<InspectorObjectEntryBox>>;
    if (!args.current.IsBound() || !args.onChanged.IsBound() || !ui.shaper) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 허용 타입은 지을 때 본다(등록되지 않은 id면 후보가 늘 비므로 조용히 넘기지 않는다).
    if (args.allowedType != TypeId{} && AssetLookupOpen(ui.assets)) {
        auto allowed = ui.assets.assets->Packages().Registry().Types().Acquire(args.allowedType);
        if (!allowed) {
            return Out::Failure(allowed.Error());
        }
    }

    SharedPtr<ui::Element> content = Move(args.customContent);
    auto value = SharedPtr<EntryAssetValue>::TryMake(allocator, allocator, ui.assets, Move(args));
    if (!value) {
        return Out::Failure(value.Error());
    }

    auto menu = SharedPtr<InspectorAssetMenu>::TryMake(
        allocator, allocator, SharedPtr<InspectorAssetValue>(Move(value.Value())), ui.platform);
    if (!menu) {
        return Out::Failure(menu.Error());
    }

    auto line = MakeInspectorAssetLine(allocator, menu.Value(), ui.shaper, ui.fontSize);
    auto box = SharedPtr<InspectorObjectEntryBox>::TryMake(allocator, allocator);
    if (!line || !box) {
        return Out::Failure(!line ? line.Error() : box.Error());
    }

    InspectorObjectEntryBox& self = *box.Value();
    self.menu_ = menu.Value();
    self.line_ = line.Value();
    auto built = self.TryAddChild(line.Value());
    if (built && content) {
        built = self.TryAddChild(content);
        if (built) {
            built = self.SetSlotBefore(*content, EntryContentGap);
        }
    }

    if (!built) {
        return Out::Failure(built.Error());
    }

    return Out::Success(box.Value());
}

Result<void> InspectorObjectEntryBox::Refresh() noexcept {
    auto* line = ui::ElementCast<ui::HorizontalStack>(line_.Get());
    if (line == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return SyncInspectorAssetLine(*line);
}

} // namespace rocks::editor
