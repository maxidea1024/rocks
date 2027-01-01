#include <EditorFramework/Menus/MenuRegistry.h>

#include "MenuRecords.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

// 메뉴 이름 규칙이다(STD73 — 비지 않고 공백·제어 글자가 없다).
bool IsMenuName(StringView name) noexcept {
    if (name.IsEmpty()) {
        return false;
    }

    const char* data = name.Data();
    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (static_cast<unsigned char>(data[index]) <= ' ') {
            return false;
        }
    }

    return true;
}

bool IsMenuInsertValid(const MenuInsert& insert) noexcept {
    const bool relative = insert.position == MenuInsertPosition::Before ||
                          insert.position == MenuInsertPosition::After;
    return !relative || !insert.target.IsEmpty();
}

Result<void> StoreMenuInsert(detail::StoredInsert& stored, const MenuInsert& insert) noexcept {
    stored.position = insert.position;
    const bool relative = insert.position == MenuInsertPosition::Before ||
                          insert.position == MenuInsertPosition::After;
    return stored.target.TryAssign(relative ? insert.target : StringView{});
}

detail::MenuSectionRecord* FindMenuSection(detail::MenuRecord& menu, StringView name) noexcept {
    for (const UniquePtr<detail::MenuSectionRecord>& section : menu.sections) {
        if (section->name.View() == name) {
            return section.Get();
        }
    }

    return nullptr;
}

// 묶음 기록을 목록 끝으로 옮긴다. 크기가 그대로라 할당이 없고, 기록 주소도 그대로다.
detail::MenuSectionRecord* MoveMenuSectionToEnd(detail::MenuRecord& menu,
                                                detail::MenuSectionRecord& section) noexcept {
    const usize count = menu.sections.Size();
    usize index = 0;
    while (index < count && menu.sections[index].Get() != &section) {
        ++index;
    }

    if (index >= count) {
        return &section;
    }

    UniquePtr<detail::MenuSectionRecord> moved = Move(menu.sections[index]);
    for (; index + 1 < count; ++index) {
        menu.sections[index] = Move(menu.sections[index + 1]);
    }

    menu.sections[count - 1] = Move(moved);
    return menu.sections[count - 1].Get();
}

// 묶음을 찾거나 owner 몫으로 만든다. declared(AddSection·AddDynamicSection)면 이미 있는 묶음에도
// UE UToolMenu::AddSection처럼 머리글(비지 않았으면)과 자리(Default가 아니면)를 덮어쓰고,
// AddEntry가 암묵으로 만든 묶음이면 소유를 넘겨받는다(기능 모듈이 셸보다 먼저 항목을 더해도 셸의
// 머리글·자리가 서고, 그 모듈을 다시 올려도 머리글이 남는다 — 25.5절 1).
Result<detail::MenuSectionRecord*> FindOrAddMenuSection(Allocator& allocator,
                                                        detail::MenuRecord& menu, uint64 owner,
                                                        const MenuSectionDesc& desc,
                                                        bool declared) noexcept {
    if (detail::MenuSectionRecord* found = FindMenuSection(menu, desc.name)) {
        if (!declared) {
            return Result<detail::MenuSectionRecord*>::Success(found);
        }

        if (desc.insert.position != MenuInsertPosition::Default) {
            if (auto stored = StoreMenuInsert(found->insert, desc.insert); !stored) {
                return Result<detail::MenuSectionRecord*>::Failure(stored.Error());
            }
        }

        if (!desc.heading.IsEmpty()) {
            found->heading = desc.heading.Clone();
        }

        if (!found->declared) {
            // 암묵 묶음은 자리가 없다 — 처음 선언 때 선언 순서 자리(끝)로 옮긴다(25.5절 STD75).
            found = MoveMenuSectionToEnd(menu, *found);
        }

        if (!found->declared || found->owner == 0) {
            found->owner = owner;
            found->declared = true;
        }

        return Result<detail::MenuSectionRecord*>::Success(found);
    }

    auto made = UniquePtr<detail::MenuSectionRecord>::TryMake(allocator, allocator);
    if (!made) {
        return Result<detail::MenuSectionRecord*>::Failure(made.Error());
    }

    detail::MenuSectionRecord& section = *made.Value();
    section.owner = owner;
    section.declared = declared;
    section.heading = desc.heading.Clone();
    if (auto named = section.name.TryAssign(desc.name); !named) {
        return Result<detail::MenuSectionRecord*>::Failure(named.Error());
    }

    if (auto stored = StoreMenuInsert(section.insert, desc.insert); !stored) {
        return Result<detail::MenuSectionRecord*>::Failure(stored.Error());
    }

    if (auto pushed = menu.sections.TryPushBack(Move(made.Value())); !pushed) {
        return Result<detail::MenuSectionRecord*>::Failure(pushed.Error());
    }

    return Result<detail::MenuSectionRecord*>::Success(
        menu.sections[menu.sections.Size() - 1].Get());
}

Result<void> CheckMenuEntry(const MenuEntryDesc& desc) noexcept {
    if (!IsMenuInsertValid(desc.insert) ||
        (desc.settingsCombo && desc.kind != MenuEntryKind::SubMenu)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    switch (desc.kind) {
    case MenuEntryKind::Action:
        return desc.label.IsEmpty() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                    : Result<void>::Success();
    case MenuEntryKind::Command:
        return desc.command == Guid{} ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                      : Result<void>::Success();
    case MenuEntryKind::SubMenu:
        return desc.label.IsEmpty() || !IsMenuName(desc.subMenu)
                   ? Result<void>::Failure(ErrorCode::InvalidArgument)
                   : Result<void>::Success();
    case MenuEntryKind::Separator:
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// desc의 값으로 record를 채운다(글자·동작은 desc에서 옮긴다 — 호출자가 넘긴 값이다).
Result<void> StoreMenuEntry(detail::MenuEntryRecord& record, uint64 owner,
                            MenuEntryDesc& desc) noexcept {
    record.owner = owner;
    record.kind = desc.kind;
    record.label = Move(desc.label);
    record.action = Move(desc.action);
    record.shortcut = desc.shortcut;
    record.command = desc.command;
    record.showLabel = desc.showLabel;
    record.liveOverlay = Move(desc.liveOverlay);
    record.downArrow = desc.downArrow;
    record.settingsCombo = desc.settingsCombo;
    record.isShown = Move(desc.isShown);
    if (auto named = record.name.TryAssign(desc.name); !named) {
        return named;
    }

    if (auto sub = record.subMenu.TryAssign(desc.subMenu); !sub) {
        return sub;
    }

    if (auto style = record.styleName.TryAssign(desc.styleName); !style) {
        return style;
    }

    return StoreMenuInsert(record.insert, desc.insert);
}

} // namespace

MenuRegistry::MenuRegistry(Allocator& allocator) noexcept
    : allocator_(allocator), menus_(allocator), owners_(allocator), listeners_(allocator),
      pendingReleases_(allocator) {
}

MenuRegistry::~MenuRegistry() noexcept {
    // 토큰은 이 객체보다 먼저 놓여야 한다(기능 모듈이 셸 모듈보다 먼저 내려간다).
    if (!owners_.IsEmpty()) {
        Log::Error(LogEditorFramework,
                   "The menu registry is destroyed with {Count} menu owner(s) still registered",
                   owners_.Size());
    }
}

Result<MenuOwnerToken> MenuRegistry::CreateOwner(StringView name, ModuleLease lease) noexcept {
    if (filling_ > 0) {
        return Result<MenuOwnerToken>::Failure(ErrorCode::Busy);
    }

    auto made = UniquePtr<detail::MenuOwnerRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<MenuOwnerToken>::Failure(made.Error());
    }

    if (auto named = made.Value()->name.TryAssign(name); !named) {
        return Result<MenuOwnerToken>::Failure(named.Error());
    }

    // 채우는 중 놓일 때 미룰 칸을 미리 잡는다(미루기가 실패해 채우기가 쥔 기록을 지우지 않게).
    if (auto reserved = pendingReleases_.TryReserve(owners_.Size() + 1); !reserved) {
        return Result<MenuOwnerToken>::Failure(reserved.Error());
    }

    const uint64 handle = nextOwner_++;
    made.Value()->handle = handle;
    made.Value()->lease = Move(lease);
    if (auto pushed = owners_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<MenuOwnerToken>::Failure(pushed.Error());
    }

    return Result<MenuOwnerToken>::Success(MenuOwnerToken(*this, handle));
}

Result<void> MenuRegistry::CheckOwner(const MenuOwnerToken& owner) const noexcept {
    if (owner.registry_ != this) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<detail::MenuOwnerRecord>& record : owners_) {
        if (record->handle == owner.handle_) {
            // 채우는 중 놓여 미뤄진 소유자는 더 쓰지 못한다.
            return pendingReleases_.Contains(owner.handle_)
                       ? Result<void>::Failure(ErrorCode::InvalidArgument)
                       : Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> MenuRegistry::CheckWritable(const MenuOwnerToken& owner,
                                         StringView menu) const noexcept {
    if (filling_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto checked = CheckOwner(owner); !checked) {
        return checked;
    }

    return IsMenuName(menu) ? Result<void>::Success()
                            : Result<void>::Failure(ErrorCode::InvalidArgument);
}

detail::MenuRecord* MenuRegistry::FindMenu(StringView name) const noexcept {
    for (const UniquePtr<detail::MenuRecord>& menu : menus_) {
        if (menu->name.View() == name) {
            return menu.Get();
        }
    }

    return nullptr;
}

Result<detail::MenuRecord*> MenuRegistry::FindOrAddMenu(StringView name) noexcept {
    if (detail::MenuRecord* found = FindMenu(name)) {
        return Result<detail::MenuRecord*>::Success(found);
    }

    auto made = UniquePtr<detail::MenuRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<detail::MenuRecord*>::Failure(made.Error());
    }

    if (auto named = made.Value()->name.TryAssign(name); !named) {
        return Result<detail::MenuRecord*>::Failure(named.Error());
    }

    if (auto pushed = menus_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<detail::MenuRecord*>::Failure(pushed.Error());
    }

    return Result<detail::MenuRecord*>::Success(menus_[menus_.Size() - 1].Get());
}

Result<void> MenuRegistry::RegisterMenu(const MenuOwnerToken& owner, StringView name,
                                        const MenuDesc& desc) noexcept {
    if (auto writable = CheckWritable(owner, name); !writable) {
        return writable;
    }

    if (!desc.parent.IsEmpty() && !IsMenuName(desc.parent)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::MenuRecord* existing = FindMenu(name);
    if (existing != nullptr && existing->owner != 0 && existing->owner != owner.handle_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto menu = FindOrAddMenu(name);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    if (auto parent = menu.Value()->parent.TryAssign(desc.parent); !parent) {
        return parent;
    }

    menu.Value()->owner = owner.handle_;
    menu.Value()->kind = desc.kind;
    Changed();
    return Result<void>::Success();
}

Result<void> MenuRegistry::AddSection(const MenuOwnerToken& owner, StringView menu,
                                      const MenuSectionDesc& desc) noexcept {
    if (auto writable = CheckWritable(owner, menu); !writable) {
        return writable;
    }

    if (!IsMenuInsertValid(desc.insert)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto record = FindOrAddMenu(menu);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    auto section = FindOrAddMenuSection(allocator_, *record.Value(), owner.handle_, desc, true);
    if (!section) {
        return Result<void>::Failure(section.Error());
    }

    Changed();
    return Result<void>::Success();
}

Result<void> MenuRegistry::AddDynamicSection(const MenuOwnerToken& owner, StringView menu,
                                             const MenuSectionDesc& desc,
                                             MenuSectionFill fill) noexcept {
    if (auto writable = CheckWritable(owner, menu); !writable) {
        return writable;
    }

    if (!IsMenuInsertValid(desc.insert) || (!fill.menu.IsBound() && !fill.toolBar.IsBound())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (detail::MenuRecord* found = FindMenu(menu)) {
        const detail::MenuSectionRecord* section = FindMenuSection(*found, desc.name);
        if (section != nullptr && section->fillOwner != 0 && section->fillOwner != owner.handle_) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto record = FindOrAddMenu(menu);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    auto section = FindOrAddMenuSection(allocator_, *record.Value(), owner.handle_, desc, true);
    if (!section) {
        return Result<void>::Failure(section.Error());
    }

    section.Value()->fill = Move(fill);
    section.Value()->fillOwner = owner.handle_;
    Changed();
    return Result<void>::Success();
}

Result<void> MenuRegistry::AddEntry(const MenuOwnerToken& owner, StringView menu,
                                    StringView section, MenuEntryDesc desc) noexcept {
    if (auto writable = CheckWritable(owner, menu); !writable) {
        return writable;
    }

    if (auto valid = CheckMenuEntry(desc); !valid) {
        return valid;
    }

    // 같은 이름 항목을 찾는다(다른 소유자 것이면 거부 — 바꾸기 전에 본다).
    SharedPtr<detail::MenuEntryRecord> replaced;
    if (detail::MenuRecord* found = FindMenu(menu); found != nullptr && !desc.name.IsEmpty()) {
        if (detail::MenuSectionRecord* existing = FindMenuSection(*found, section)) {
            for (const SharedPtr<detail::MenuEntryRecord>& entry : existing->entries) {
                if (entry->name.View() == desc.name) {
                    if (entry->owner != owner.handle_) {
                        return Result<void>::Failure(ErrorCode::AlreadyExists);
                    }

                    replaced = entry;
                    break;
                }
            }
        }
    }

    auto made = SharedPtr<detail::MenuEntryRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto stored = StoreMenuEntry(*made.Value(), owner.handle_, desc); !stored) {
        return stored;
    }

    auto record = FindOrAddMenu(menu);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    auto target = FindOrAddMenuSection(allocator_, *record.Value(), owner.handle_,
                                       MenuSectionDesc{.name = section}, false);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    Array<SharedPtr<detail::MenuEntryRecord>>& entries = target.Value()->entries;
    if (replaced) {
        // 같은 자리에서 바꾼다(열린 메뉴의 앞 기록 전달은 풀린다).
        for (SharedPtr<detail::MenuEntryRecord>& entry : entries) {
            if (entry == replaced) {
                entry = Move(made.Value());
                break;
            }
        }
    } else if (auto pushed = entries.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    Changed();
    return Result<void>::Success();
}

bool MenuRegistry::IsRegistered(StringView menu) const noexcept {
    const detail::MenuRecord* found = FindMenu(menu);
    return found != nullptr && found->owner != 0;
}

Result<MenuKind> MenuRegistry::KindOf(StringView menu) const noexcept {
    const detail::MenuRecord* found = FindMenu(menu);
    if (found == nullptr || found->owner == 0) {
        return Result<MenuKind>::Failure(ErrorCode::NotFound);
    }

    return Result<MenuKind>::Success(found->kind);
}

Result<void> MenuRegistry::AddListener(MenuRegistryListener& listener) noexcept {
    if (listeners_.Contains(&listener)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return listeners_.TryPushBack(&listener);
}

void MenuRegistry::RemoveListener(MenuRegistryListener& listener) noexcept {
    const usize index = listeners_.Find(&listener);
    if (index == IndexNone) {
        return;
    }

    if (notifyDepth_ > 0) {
        listeners_[index] = nullptr;
        return;
    }

    (void)listeners_.TryRemoveAt(index);
}

void MenuRegistry::Changed() noexcept {
    ++revision_;
    // 알림 안에서 관찰자가 빠지면 칸만 비우고(다음 관찰자가 당겨져 건너뛰지 않게) 바깥 알림 끝에
    // 지운다. 알림 안에서 붙인 관찰자는 이번 알림의 끝 번호 뒤라 다음 알림부터 받는다.
    const usize count = listeners_.Size();
    const uint64 revision = revision_;
    ++notifyDepth_;
    for (usize index = 0; index < count; ++index) {
        if (MenuRegistryListener* listener = listeners_[index]) {
            listener->OnMenusChanged(*this, revision);
        }
    }

    --notifyDepth_;
    if (notifyDepth_ == 0) {
        for (usize index = listeners_.Size(); index > 0; --index) {
            if (listeners_[index - 1] == nullptr) {
                (void)listeners_.TryRemoveAt(index - 1);
            }
        }
    }
}

void MenuRegistry::Release(uint64 handle) noexcept {
    if (filling_ > 0) {
        if (auto deferred = pendingReleases_.TryPushBack(handle); deferred) {
            return;
        }

        // CreateOwner가 칸을 잡아 두므로 여기 오면 계약 위반이다. 지금 빼면 채우기가 쥔 묶음
        // 기록이 사라지므로 크게 알린다.
        Log::Error(LogEditorFramework,
                   "A menu owner released while a menu is being filled could not be deferred; it "
                   "is removed now");
    }

    ReleaseNow(handle);
}

void MenuRegistry::ReleaseNow(uint64 handle) noexcept {
    for (usize menuIndex = menus_.Size(); menuIndex-- > 0;) {
        detail::MenuRecord& menu = *menus_[menuIndex];
        for (usize sectionIndex = menu.sections.Size(); sectionIndex-- > 0;) {
            detail::MenuSectionRecord& section = *menu.sections[sectionIndex];
            for (usize entryIndex = section.entries.Size(); entryIndex-- > 0;) {
                if (section.entries[entryIndex]->owner == handle) {
                    (void)section.entries.TryRemoveAt(entryIndex);
                }
            }

            if (section.fillOwner == handle) {
                section.fill = MenuSectionFill{};
                section.fillOwner = 0;
            }

            // 묶음 소유자가 놓이면 주인 없는 묶음이 된다. 주인 없는 묶음은 남의 항목·채우기가
            // 다 빠지면 지운다(소유자가 먼저 놓이고 남이 나중에 놓여도 빈 묶음이 남지 않는다).
            if (section.owner == handle) {
                section.owner = 0;
            }

            if (section.owner == 0 && section.entries.IsEmpty() && section.fillOwner == 0) {
                (void)menu.sections.TryRemoveAt(sectionIndex);
            }
        }

        if (menu.owner == handle) {
            // 남의 확장이 남으면 자리 메뉴로 돌아간다(25.5절 2).
            menu.owner = 0;
            menu.kind = MenuKind::Menu;
            menu.parent.Clear();
        }

        if (menu.owner == 0 && menu.sections.IsEmpty()) {
            (void)menus_.TryRemoveAt(menuIndex);
        }
    }

    for (usize index = 0; index < owners_.Size(); ++index) {
        if (owners_[index]->handle == handle) {
            (void)owners_.TryRemoveAt(index);
            break;
        }
    }

    Changed();
}

void MenuRegistry::EndFill() noexcept {
    --filling_;
    if (filling_ > 0 || pendingReleases_.IsEmpty()) {
        return;
    }

    // 놓기가 알림을 부르고 알림이 다시 놓을 수 있다 — 하나씩 꺼낸다.
    while (!pendingReleases_.IsEmpty()) {
        const uint64 handle = pendingReleases_[0];
        (void)pendingReleases_.TryRemoveAt(0);
        ReleaseNow(handle);
    }
}

MenuOwnerToken::MenuOwnerToken(MenuOwnerToken&& other) noexcept
    : registry_(other.registry_), handle_(other.handle_) {
    other.registry_ = nullptr;
    other.handle_ = 0;
}

MenuOwnerToken& MenuOwnerToken::operator=(MenuOwnerToken&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        handle_ = other.handle_;
        other.registry_ = nullptr;
        other.handle_ = 0;
    }

    return *this;
}

MenuOwnerToken::~MenuOwnerToken() noexcept {
    Reset();
}

void MenuOwnerToken::Reset() noexcept {
    if (registry_ != nullptr) {
        MenuRegistry* registry = registry_;
        registry_ = nullptr;
        registry->Release(handle_);
        handle_ = 0;
    }
}

} // namespace rocks::editor
