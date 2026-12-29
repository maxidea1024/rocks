#include "Editors/InspectorAssetLine.h"
#include "InspectorAssetLookup.h"
#include "InspectorEntryAssetValue.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Object/TypeRegistry.h>

// 공개 에셋 칸(Docs/Design/RocksStrata 29장 ST6d 세부 7 ST6d5 — UE SObjectPropertyEntryBox).
namespace rocks::editor {

namespace {

// 칸 줄과 아래 줄 사이 여백이다(값 칸 단추 여백과 같다).
constexpr float EntryContentGap = InspectorValueButtonGap;

// 객체 handle 값 연결이다.
class EntryObjectValue final : public InspectorEntryAssetValue {
public:
    EntryObjectValue(Allocator& allocator, const InspectorAssetContext& context,
                     InspectorObjectEntryArgs&& args) noexcept
        : InspectorEntryAssetValue(allocator, context, args.allowedType, args.allowClear,
                                   Move(args.enabled), Move(args.accepts), Move(args.status)),
          current_(Move(args.current)), onChanged_(Move(args.onChanged)) {
    }

    Current Read() const noexcept override {
        if (const InspectorEntryStatus status = Status(); status != InspectorEntryStatus::Value) {
            return ReadStatus(status);
        }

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

        if (Status() == InspectorEntryStatus::Value && object == current_.Execute()) {
            return;
        }

        onChanged_.Execute(object);
    }

private:
    Delegate<ObjectHandle()> current_;
    Delegate<void(ObjectHandle)> onChanged_;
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

    const TypeId allowedType = args.allowedType;
    SharedPtr<ui::Element> content = Move(args.customContent);
    auto value = SharedPtr<EntryObjectValue>::TryMake(allocator, allocator, ui.assets, Move(args));
    if (!value) {
        return Out::Failure(value.Error());
    }

    auto parts = MakeInspectorEntryParts(allocator, ui, allowedType,
                                         SharedPtr<InspectorAssetValue>(Move(value.Value())));
    if (!parts) {
        return Out::Failure(parts.Error());
    }

    auto box = SharedPtr<InspectorObjectEntryBox>::TryMake(allocator, allocator);
    if (!box) {
        return Out::Failure(box.Error());
    }

    InspectorObjectEntryBox& self = *box.Value();
    self.menu_ = Move(parts.Value().menu);
    self.line_ = Move(parts.Value().line);
    auto built = self.TryAddChild(self.line_);
    // 썸네일이 있어도 칸 폭을 다 쓴다. 썸네일 오른쪽에 두면(UE) 기본 창 폭에서 이름 칸이 잘린다.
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
    return line_ ? line_->Refresh() : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::editor
