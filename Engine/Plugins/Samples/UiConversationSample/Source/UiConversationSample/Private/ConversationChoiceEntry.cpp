#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <UiConversationSample/ConversationChoiceEntry.generated.h>
#include <UiConversationSample/ConversationChoiceEntry.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>

namespace rocks::conversation_sample {

namespace {

constexpr LogCategory LogConversationChoice{"ConversationSample"};

} // namespace

ConversationChoiceEntry::ConversationChoiceEntry(Allocator& allocator) noexcept
    : ui::UserWidget(allocator) {
}

Result<void> ConversationChoiceEntry::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    return ui::UserWidget::OnInitializeTree(objects);
}

void ConversationChoiceEntry::OnListItemObjectSet(ObjectHandle item) noexcept {
    item_ = item;
    // 새로 받은 엔트리는 고르지 않은 모양에서 시작한다(고른 항목이면 목록이 이어서 알린다).
    ApplySelection(false);
}

void ConversationChoiceEntry::OnItemSelectionChanged(bool selected) noexcept {
    ApplySelection(selected);
}

void ConversationChoiceEntry::OnEntryReleased() noexcept {
    item_ = {};
    ApplySelection(false);
}

ObjectHandle ConversationChoiceEntry::Item() const noexcept {
    return item_;
}

bool ConversationChoiceEntry::ShowsSelection() const noexcept {
    return selected_;
}

void ConversationChoiceEntry::ApplySelection(bool selected) noexcept {
    selected_ = selected;
    if (objects_ == nullptr) {
        return;
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    ObjectHandle border{};
    if (auto tree = objects_->Resolve<ui::WidgetTree>(access, Tree()); tree) {
        auto found =
            tree.Value().Get().Value()->FindWidget(*objects_, ConversationChoiceSelectionName);
        border = found ? found.Value() : ObjectHandle{};
    }

    auto value = objects_->ResolveForWrite<ui::BorderWidget>(access, border);
    if (!value) {
        // 엔트리마다 한 번만 알린다(선택이 바뀔 때마다 반복하지 않는다).
        if (!missingSelectionLogged_) {
            missingSelectionLogged_ = true;
            Log::Error(LogConversationChoice,
                       "The conversation choice entry has no selection border '{Name}' ({Error})",
                       ConversationChoiceSelectionName, value.Error());
        }

        return;
    }

    const LinearColor tint =
        selected ? ConversationChoiceSelectedTint : ConversationChoiceNormalTint;
    if (auto set = value.Value().Get().Value()->SetTint(tint); !set) {
        Log::Error(LogConversationChoice, "The selection border tint was not set ({Error})",
                   set.Error());
    }
}

} // namespace rocks::conversation_sample
