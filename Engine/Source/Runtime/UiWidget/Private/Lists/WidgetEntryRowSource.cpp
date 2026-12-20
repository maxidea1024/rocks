#include "WidgetEntryRowSource.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Lists/IUserListEntry.generated.h>
#include <UiWidget/Lists/IUserObjectListEntry.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetEntryRows{"UiWidget.List"};

// 엔트리의 계약 함수 name을 부른다(contract는 함수를 선언한 interface — IUserListEntry 또는
// IUserObjectListEntry. 리플렉션 호출이라 C++·Sparks 재정의가 같은 경로다). setup이 인자를 쓰고,
// read가 결과를 읽는다.
template <class Setup, class Read>
Result<void> CallListEntry(ObjectRegistry& objects, TypeId contract, ObjectHandle entry,
                           StringView name, Setup&& setup, Read&& read) noexcept {
    auto function = objects.Types().FindFunctionByName(contract, name);
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    FunctionCall call(objects.ObjectAllocator(), Move(function.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        return prepared;
    }

    if (auto set = setup(call); !set) {
        return set;
    }

    if (auto called = call.Invoke(objects, objects.OwnerAccess(), entry); !called) {
        return called;
    }

    if (call.FunctionError() != ErrorCode::None) {
        return Result<void>::Failure(call.FunctionError());
    }

    return read(call);
}

Result<void> NoListEntryArguments(FunctionCall&) noexcept {
    return Result<void>::Success();
}

Result<void> NoListEntryResult(const FunctionCall&) noexcept {
    return Result<void>::Success();
}

} // namespace

WidgetEntryRowSource::WidgetEntryRowSource(ObjectRegistry& objects, ObjectHandle owner,
                                           TypeId entryClass,
                                           SharedPtr<const WidgetTemplate> entryTemplate) noexcept
    : ObjectListRowSource(objects, owner, {}, {}), entryClass_(entryClass),
      entryTemplate_(Move(entryTemplate)), entryViewModel_(objects.ObjectAllocator()),
      rows_(objects.ObjectAllocator()) {
}

Result<void> WidgetEntryRowSource::AssignEntryViewModel(StringView name) noexcept {
    if (!rows_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return entryViewModel_.TryAssign(name);
}

Result<SharedPtr<Element>> WidgetEntryRowSource::CreateRow(Allocator&) noexcept {
    using Made = Result<SharedPtr<Element>>;
    const auto access = objects_.OwnerAccess();
    auto list = objects_.ResolveForWrite<ListViewWidget>(access, owner_);
    if (!list) {
        Log::Error(LogWidgetEntryRows, "A list entry could not reach its list ({Error})",
                   ErrorCodeName(list.Error()));
        return Made::Failure(list.Error());
    }

    // 아래 TryPushBack이 실패하지 않게 행 기록 자리를 먼저 잡는다.
    auto reserved = rows_.TryEnsureCapacity(rows_.Size() + 1);
    if (!reserved) {
        Log::Error(LogWidgetEntryRows, "A list entry row could not be recorded ({Error})",
                   ErrorCodeName(reserved.Error()));
        return Made::Failure(reserved.Error());
    }

    // 엔트리 outer는 목록 Widget이다(53.7.1절 4항). 객체는 목록의 entryWidgets_가 쥔다. outer
    // 아래 이름은 겹칠 수 없어 Entry{n} 중 빈 이름을 고른다(PanelWidget의 Slot{n}과 같다).
    StringBuilder<> name(objects_.ObjectAllocator());
    for (;;) {
        name.Clear();
        if (auto formatted = name.TryAppendFormat("Entry{}", nextEntry_++); !formatted) {
            return Made::Failure(formatted.Error());
        }

        auto taken = objects_.IsNameTaken(access, owner_, name.View());
        if (!taken) {
            return Made::Failure(taken.Error());
        }

        if (!taken.Value()) {
            break;
        }
    }

    Result<RootRef<UserWidget>> made = Result<RootRef<UserWidget>>::Failure(ErrorCode::NotReady);
    if (entryTemplate_) {
        made = entryTemplate_->Instantiate(objects_, owner_, name.View(),
                                           entryTemplate_->CompiledEventCatalog());
    } else {
        made = objects_.NewObject<UserWidget>(access, entryClass_, owner_, name.View());
    }

    if (!made) {
        Log::Error(LogWidgetEntryRows, "A list entry widget could not be created ({Error})",
                   ErrorCodeName(made.Error()));
        return Made::Failure(made.Error());
    }

    const ObjectHandle entry = made.Value().Handle();
    auto adopted =
        objects_.AddReference(access, owner_, list.Value().Get().Value()->entryWidgets_, entry);
    if (!adopted) {
        Log::Error(LogWidgetEntryRows, "A list could not hold its new entry widget ({Error})",
                   ErrorCodeName(adopted.Error()));
        (void)objects_.RequestDestroy(access, entry);
        return Made::Failure(adopted.Error());
    }

    auto element = [&]() noexcept -> Made {
        auto widget = objects_.ResolveForWrite<UserWidget>(access, entry);
        if (!widget) {
            return Made::Failure(widget.Error());
        }

        // 엔트리는 가장 가까운 UserWidget의 소유 플레이어를 받는다(UE FUserWidgetPool
        // OwningWidget).
        auto* screen = widget.Value().Get().Value();
        if (screen->OwningPlayer().IsNull()) {
            auto player = UserWidget::NearestOwningPlayer(objects_, owner_);
            if (!player.IsNull()) {
                if (auto set = screen->SetOwningPlayer(objects_, player); !set) {
                    return Made::Failure(set.Error());
                }
            }
        }

        return screen->TakeElement(objects_);
    }();
    if (!element) {
        Log::Error(LogWidgetEntryRows, "A list entry widget could not build its row ({Error})",
                   ErrorCodeName(element.Error()));
        (void)objects_.RemoveReference(access, owner_, list.Value().Get().Value()->entryWidgets_,
                                       entry);
        (void)objects_.RequestDestroy(access, entry);
        return element;
    }

    auto type = objects_.AcquireType(access, entry);
    Row row;
    row.element = element.Value().Get();
    row.entry = entry;
    row.notifies =
        type && type.Value().FindInterface(GeneratedType<IUserListEntry>::Id()) != nullptr;
    row.takesItem =
        type && type.Value().FindInterface(GeneratedType<IUserObjectListEntry>::Id()) != nullptr;
    (void)rows_.TryPushBack(row); // 자리는 위에서 잡았다.
    return element;
}

Result<void> WidgetEntryRowSource::BindRow(Element& element, TableItem item) noexcept {
    Row* row = FindRow(element);
    if (row == nullptr) {
        Log::Error(LogWidgetEntryRows, "A list row has no entry widget");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const ObjectHandle object = ItemOf(item);
    if (row->attached && row->item == object) {
        return Result<void>::Success();
    }

    if (row->attached) {
        Detach(*row);
    }

    Attach(*row, object, item.expanded);
    return Result<void>::Success();
}

Result<void> WidgetEntryRowSource::UpdateRow(Element& element, TableItem previous,
                                             TableItem item) noexcept {
    // 같은 키의 행이 남았다 — 항목이 같으므로 항목 통지·생성 사건은 다시 내지 않고 펼침만
    // 알린다(53.7.1절 5항).
    if (previous.key != item.key) {
        return BindRow(element, item);
    }

    Row* row = FindRow(element);
    if (row == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    NotifyExpansion(*row, item.expanded);
    return Result<void>::Success();
}

void WidgetEntryRowSource::SetRowSelected(Element& element, TableItem, bool selected) noexcept {
    if (Row* row = FindRow(element); row != nullptr && row->attached) {
        NotifySelection(*row, selected);
    }
}

void WidgetEntryRowSource::ReleaseRow(Element& element, TableItem) noexcept {
    if (Row* row = FindRow(element); row != nullptr && row->attached) {
        Detach(*row);
    }
}

void WidgetEntryRowSource::DiscardRow(Element& element) noexcept {
    for (usize i = 0; i < rows_.Size(); ++i) {
        if (rows_[i].element == &element) {
            DiscardAt(i);
            return;
        }
    }
}

void WidgetEntryRowSource::DiscardAllRows() noexcept {
    // 행 Element는 이미 없을 수 있어 포인터를 따라가지 않고 번호로 버린다.
    while (!rows_.IsEmpty()) {
        DiscardAt(rows_.Size() - 1);
    }
}

void WidgetEntryRowSource::DiscardAt(usize index) noexcept {
    // 해제 사건 처리기가 행 목록을 바꿀 수 있어 엔트리를 먼저 읽고, 뺄 때는 엔트리로 다시 찾는다.
    const ObjectHandle entry = rows_[index].entry;
    if (rows_[index].attached) {
        Detach(rows_[index]);
    }

    for (usize i = 0; i < rows_.Size(); ++i) {
        if (rows_[i].entry == entry) {
            (void)rows_.TryRemoveAt(i);
            break;
        }
    }

    // 엔트리를 놓는다: Element를 풀고 목록의 참조에서 빼고 파괴를 요청한다.
    const auto access = objects_.OwnerAccess();
    if (auto widget = objects_.ResolveForWrite<UserWidget>(access, entry)) {
        widget.Value().Get().Value()->ReleaseElements();
    }

    if (auto list = objects_.ResolveForWrite<ListViewWidget>(access, owner_)) {
        auto removed = objects_.RemoveReference(access, owner_,
                                                list.Value().Get().Value()->entryWidgets_, entry);
        if (!removed) {
            WarnOnce("RemoveReference", removed.Error());
        }
    }

    if (auto destroyed = objects_.RequestDestroy(access, entry); !destroyed) {
        WarnOnce("RequestDestroy", destroyed.Error());
    }
}

bool WidgetEntryRowSource::Matches(TypeId entryClass, const WidgetTemplate* entryTemplate,
                                   StringView entryViewModel) const noexcept {
    return entryClass_ == entryClass && entryTemplate_.Get() == entryTemplate &&
           entryViewModel_.View() == entryViewModel;
}

bool WidgetEntryRowSource::IsRowSelectable(Element& element, TableItem) noexcept {
    Row* row = FindRow(element);
    if (row == nullptr) {
        Log::Warning(LogWidgetEntryRows, "A list row has no entry widget; it stays selectable");
        return true;
    }

    if (!row->notifies) {
        return true;
    }

    bool selectable = true;
    auto called = CallListEntry(objects_, GeneratedType<IUserListEntry>::Id(), row->entry,
                                "IsListItemSelectable", NoListEntryArguments,
                                [&selectable](const FunctionCall& call) noexcept {
                                    const bool* value = call.ResultValue<bool>();
                                    if (value == nullptr) {
                                        return Result<void>::Failure(ErrorCode::TypeMismatch);
                                    }

                                    selectable = *value;
                                    return Result<void>::Success();
                                });
    if (!called) {
        WarnOnce("IsListItemSelectable", called.Error());
        return true;
    }

    return selectable;
}

ObjectHandle WidgetEntryRowSource::EntryOfRow(const Element& element) const noexcept {
    const Row* row = FindRow(element);
    return row != nullptr && row->attached ? row->entry : ObjectHandle{};
}

ObjectHandle WidgetEntryRowSource::ItemOfRow(const Element& element) const noexcept {
    const Row* row = FindRow(element);
    return row != nullptr && row->attached ? row->item : ObjectHandle{};
}

ObjectHandle WidgetEntryRowSource::EntryOfItem(ObjectHandle item) const noexcept {
    for (const Row& row : rows_) {
        if (row.attached && row.item == item) {
            return row.entry;
        }
    }

    return {};
}

ObjectHandle WidgetEntryRowSource::ItemOfEntry(ObjectHandle entry) const noexcept {
    for (const Row& row : rows_) {
        if (row.attached && row.entry == entry) {
            return row.item;
        }
    }

    return {};
}

usize WidgetEntryRowSource::EntryCount() const noexcept {
    return rows_.Size();
}

WidgetEntryRowSource::Row* WidgetEntryRowSource::FindRow(const Element& element) noexcept {
    for (Row& row : rows_) {
        if (row.element == &element) {
            return &row;
        }
    }

    return nullptr;
}

const WidgetEntryRowSource::Row*
WidgetEntryRowSource::FindRow(const Element& element) const noexcept {
    for (const Row& row : rows_) {
        if (row.element == &element) {
            return &row;
        }
    }

    return nullptr;
}

void WidgetEntryRowSource::Attach(Row& row, ObjectHandle item, bool expanded) noexcept {
    row.item = item;
    row.attached = true;
    row.selected = false;
    row.expanded = false;
    const ObjectHandle entry = row.entry;
    if (row.takesItem) {
        auto set = CallListEntry(
            objects_, GeneratedType<IUserObjectListEntry>::Id(), entry, "OnListItemObjectSet",
            [item](FunctionCall& call) noexcept { return call.SetArgumentValue(0, item); },
            NoListEntryResult);
        if (!set) {
            WarnOnce("OnListItemObjectSet", set.Error());
        }
    }

    // 엔트리 ViewModel은 항목 통지 뒤, 생성 사건 앞이다(53.7.3절 4항 — UE OnEntryInitialized).
    // 항목 통지 처리기가 이 엔트리를 반납·재기록했으면 옛 항목을 넣지 않는다.
    if (ItemOfEntry(entry) == item) {
        SetEntryViewModel(entry, item);
    }

    BroadcastEntryEvent(true, entry);
    // 사건 처리기가 목록을 바꿨을 수 있어 행을 다시 찾는다.
    if (expanded) {
        for (Row& current : rows_) {
            if (current.entry == entry && current.attached) {
                NotifyExpansion(current, true);
                break;
            }
        }
    }
}

void WidgetEntryRowSource::Detach(Row& row) noexcept {
    const ObjectHandle entry = row.entry;
    row.attached = false;
    row.item = {};
    row.selected = false;
    row.expanded = false;
    if (row.notifies) {
        auto released = CallListEntry(objects_, GeneratedType<IUserListEntry>::Id(), entry,
                                      "OnEntryReleased", NoListEntryArguments, NoListEntryResult);
        if (!released) {
            WarnOnce("OnEntryReleased", released.Error());
        }
    }

    BroadcastEntryEvent(false, entry);
    // 반납 통지가 모두 끝난 뒤 슬롯을 비운다(빠진 항목을 붙잡지 않는다 — 53.7.3절 4항).
    SetEntryViewModel(entry, {});
}

void WidgetEntryRowSource::SetEntryViewModel(ObjectHandle entry, ObjectHandle model) noexcept {
    if (entryViewModel_.IsEmpty()) {
        return;
    }

    auto widget = objects_.ResolveForWrite<UserWidget>(objects_.OwnerAccess(), entry);
    if (!widget) {
        LogViewModelFailure(widget.Error());
        return;
    }

    UserWidget& screen = *widget.Value().Get().Value();
    auto set = screen.SetViewModel(objects_, entryViewModel_.View(), model);
    if (set) {
        return;
    }

    // 넣기·비우기 실패 모두 목록마다 한 번 Error다(비우기 실패는 빠진 항목을 붙잡는다).
    LogViewModelFailure(set.Error());
    if (model.IsNull()) {
        return;
    }

    // 맞지 않는 항목 대신 앞 항목이 남지 않게 슬롯을 비운다.
    if (auto cleared = screen.SetViewModel(objects_, entryViewModel_.View(), {}); !cleared) {
        LogViewModelFailure(cleared.Error());
    }
}

void WidgetEntryRowSource::LogViewModelFailure(ErrorCode error) noexcept {
    if (viewModelErrorLogged_) {
        return;
    }

    viewModelErrorLogged_ = true;
    Log::Error(LogWidgetEntryRows,
               "A list entry ViewModel {Name} could not be set or cleared ({Error}); later "
               "failures of this list are not logged",
               entryViewModel_.View(), ErrorCodeName(error));
}

void WidgetEntryRowSource::NotifySelection(Row& row, bool selected) noexcept {
    if (row.selected == selected) {
        return;
    }

    row.selected = selected;
    if (!row.notifies) {
        return;
    }

    auto called = CallListEntry(
        objects_, GeneratedType<IUserListEntry>::Id(), row.entry, "OnItemSelectionChanged",
        [selected](FunctionCall& call) noexcept { return call.SetArgumentValue(0, selected); },
        NoListEntryResult);
    if (!called) {
        WarnOnce("OnItemSelectionChanged", called.Error());
    }
}

void WidgetEntryRowSource::NotifyExpansion(Row& row, bool expanded) noexcept {
    if (row.expanded == expanded) {
        return;
    }

    row.expanded = expanded;
    if (!row.notifies) {
        return;
    }

    auto called = CallListEntry(
        objects_, GeneratedType<IUserListEntry>::Id(), row.entry, "OnItemExpansionChanged",
        [expanded](FunctionCall& call) noexcept { return call.SetArgumentValue(0, expanded); },
        NoListEntryResult);
    if (!called) {
        WarnOnce("OnItemExpansionChanged", called.Error());
    }
}

void WidgetEntryRowSource::BroadcastEntryEvent(bool generated, ObjectHandle entry) noexcept {
    const auto access = objects_.OwnerAccess();
    auto list = objects_.ResolveForWrite<ListViewWidget>(access, owner_);
    if (!list) {
        WarnOnce(generated ? StringView("entryWidgetGenerated") : StringView("entryWidgetReleased"),
                 list.Error());
        return;
    }

    auto* widget = list.Value().Get().Value();
    auto& event = generated ? widget->entryGenerated_ : widget->entryReleased_;
    event.Broadcast({objects_, access, owner_}, WeakObjectRef<UserWidget>(entry));
}

void WidgetEntryRowSource::WarnOnce(StringView function, ErrorCode error) noexcept {
    if (warned_) {
        return;
    }

    warned_ = true;
    Log::Warning(LogWidgetEntryRows,
                 "A list entry notification {Function} failed ({Error}); later failures of this "
                 "list are not logged",
                 function, ErrorCodeName(error));
}

} // namespace rocks::ui
