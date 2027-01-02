#include <EditorFramework/Menus/MenuRegistry.h>

#include "MenuInsertResolver.h"
#include "MenuRecords.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 채우는 동안 등록부 변경을 막고 끝에 미룬 놓기를 처리한다.
class MenuFillScope {
public:
    MenuFillScope(uint32& filling, Delegate<void()>&& end) noexcept : end_(Move(end)) {
        ++filling;
    }

    MenuFillScope(const MenuFillScope&) = delete;
    MenuFillScope& operator=(const MenuFillScope&) = delete;

    ~MenuFillScope() noexcept {
        end_.ExecuteIfBound();
    }

private:
    Delegate<void()> end_;
};

// 기록을 약하게 가리키는 동작이다(소유자를 놓아 기록이 사라지면 열린 메뉴의 전달이 풀린다).
ui::MenuAction ForwardAction(const SharedPtr<detail::MenuEntryRecord>& entry) noexcept {
    ui::MenuAction action;
    action.execute = Delegate<void()>::CreateWeak(entry, &detail::MenuEntryRecord::Execute);
    if (entry->action.canExecute.IsBound()) {
        action.canExecute =
            Delegate<bool()>::CreateWeak(entry, &detail::MenuEntryRecord::CanExecute);
    }

    if (entry->action.isChecked.IsBound()) {
        action.isChecked = Delegate<bool()>::CreateWeak(entry, &detail::MenuEntryRecord::IsChecked);
    }

    action.check = entry->action.check;
    action.icon = entry->action.icon;
    if (entry->action.describe.IsBound()) {
        action.describe = Delegate<Text()>::CreateWeak(entry, &detail::MenuEntryRecord::Describe);
    }

    action.toolTip = entry->action.toolTip.Clone();
    action.overlayIcon = entry->action.overlayIcon;
    action.overlayColor = entry->action.overlayColor;
    action.keepsMenuOpen = entry->action.keepsMenuOpen;
    return action;
}

// 명령 항목의 명령이 든 문맥 목록이다(없으면 Warning 뒤 null — 25.5절 4).
const ui::CommandList* FindEntryCommands(StringView menu, const detail::MenuEntryRecord& entry,
                                         const MenuFillContext& context) noexcept {
    if (const ui::CommandList* commands = context.FindCommands(entry.command)) {
        return commands;
    }

    Log::Warning(LogEditorFramework,
                 "Menu '{Menu}' entry '{Name}' names command {Id} that the fill context does not "
                 "have; the entry is skipped",
                 menu, entry.name.View(), entry.command);
    return nullptr;
}

} // namespace

Result<void> MenuRegistry::Generate(StringView menu, detail::MenuGenerated& out) noexcept {
    detail::MenuRecord* self = FindMenu(menu);
    if (self == nullptr || self->owner == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 부모 사슬이다(자기부터 위로 — 고리면 Warning 뒤 멈춘다).
    Array<const detail::MenuRecord*> chain(allocator_);
    for (const detail::MenuRecord* current = self; current != nullptr;) {
        if (chain.Contains(current)) {
            Log::Warning(LogEditorFramework, "Menu '{Menu}' has a parent cycle at '{Parent}'", menu,
                         current->name.View());
            break;
        }

        if (auto pushed = chain.TryPushBack(current); !pushed) {
            return pushed;
        }

        const StringView parent = current->parent.View();
        current = parent.IsEmpty() ? nullptr : FindMenu(parent);
        if (!parent.IsEmpty() && current == nullptr) {
            // UE CollectHierarchy와 같다: 없는 부모는 Warning 뒤 사슬을 거기서 끊는다.
            Log::Warning(LogEditorFramework,
                         "Menu '{Menu}' names parent '{Parent}' that is not registered; the parent "
                         "chain stops there",
                         menu, parent);
        }
    }

    out.name = self->name.View();
    out.kind = self->kind;
    for (usize level = chain.Size(); level-- > 0;) {
        Array<detail::MenuGeneratedSection> pendingSections(allocator_);
        for (const UniquePtr<detail::MenuSectionRecord>& record : chain[level]->sections) {
            Array<SharedPtr<detail::MenuEntryRecord>> pendingEntries(allocator_);
            if (auto copied = pendingEntries.TryAppend(record->entries); !copied) {
                return copied;
            }

            detail::MenuGeneratedSection* existing = nullptr;
            for (detail::MenuGeneratedSection& section : out.sections) {
                if (section.name == record->name.View()) {
                    existing = &section;
                    break;
                }
            }

            if (existing != nullptr) {
                // 같은 이름 묶음은 합친다(자리는 먼저 것, 비어 있던 머리글만 채운다).
                if (existing->heading->IsEmpty() && !record->heading.IsEmpty()) {
                    existing->heading = &record->heading;
                }

                if (record->fillOwner != 0) {
                    if (auto pushed = existing->fills.TryPushBack(record.Get()); !pushed) {
                        return pushed;
                    }
                }

                if (auto placed = detail::PlaceAll(existing->entries, pendingEntries, menu);
                    !placed) {
                    return placed;
                }

                continue;
            }

            detail::MenuGeneratedSection section(allocator_);
            section.name = record->name.View();
            section.heading = &record->heading;
            section.insert = &record->insert;
            if (record->fillOwner != 0) {
                if (auto pushed = section.fills.TryPushBack(record.Get()); !pushed) {
                    return pushed;
                }
            }

            if (auto placed = detail::PlaceAll(section.entries, pendingEntries, menu); !placed) {
                return placed;
            }

            if (auto pushed = pendingSections.TryPushBack(Move(section)); !pushed) {
                return pushed;
            }
        }

        if (auto placed = detail::PlaceAll(out.sections, pendingSections, menu); !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> MenuRegistry::Fill(StringView menu, ui::MenuBuilder& builder,
                                const MenuFillContext& context) noexcept {
    MenuFillScope scope(filling_, Delegate<void()>::CreateLambda([this]() noexcept { EndFill(); }));
    detail::MenuGenerated generated(allocator_);
    if (auto made = Generate(menu, generated); !made) {
        return made;
    }

    // 메뉴 막대·툴바 형식은 머리글을 보이지 않는다(STD75).
    const bool headings = generated.kind == MenuKind::Menu;
    const Text noHeading;
    for (const detail::MenuGeneratedSection& section : generated.sections) {
        if (section.entries.IsEmpty() && section.fills.IsEmpty()) {
            continue;
        }

        builder.BeginSection(headings ? *section.heading : noHeading);
        for (const detail::MenuSectionRecord* dynamic : section.fills) {
            if (!dynamic->fill.menu.IsBound()) {
                Log::Warning(LogEditorFramework,
                             "Menu '{Menu}' dynamic section '{Name}' has no menu fill; it is "
                             "skipped",
                             menu, section.name);
                continue;
            }

            if (auto filled = dynamic->fill.menu.Execute(builder, context); !filled) {
                Log::Warning(LogEditorFramework,
                             "Menu '{Menu}' dynamic section '{Name}' could not be filled ({Error})",
                             menu, section.name, ErrorCodeName(filled.Error()));
            }
        }

        for (const SharedPtr<detail::MenuEntryRecord>& entry : section.entries) {
            if (!entry->IsShown(context)) {
                continue;
            }

            switch (entry->kind) {
            case MenuEntryKind::Action:
                builder.AddEntry(entry->label, ForwardAction(entry), entry->shortcut);
                break;
            case MenuEntryKind::Command:
                // 항목 글이 있으면 명령 글 대신이다(STD76 — UE LabelOverride).
                if (const ui::CommandList* commands = FindEntryCommands(menu, *entry, context)) {
                    builder.AddCommand(entry->command, *commands, entry->action.check,
                                       entry->action.icon, entry->label,
                                       entry->action.keepsMenuOpen);
                }

                break;
            case MenuEntryKind::SubMenu: {
                String name(allocator_);
                if (auto copied = name.TryAssign(entry->subMenu.View()); !copied) {
                    return copied;
                }

                auto fill = ui::MenuFill::TryCreateLambda(
                    allocator_,
                    [registry = this, name = Move(name), context](ui::MenuBuilder& sub) noexcept
                        -> Result<void> { return registry->Fill(name.View(), sub, context); });
                if (!fill) {
                    return Result<void>::Failure(fill.Error());
                }

                // 동작을 준 항목만 누를 때 동작을 한다. 나머지는 하위 메뉴를 연다.
                ui::MenuAction action = ForwardAction(entry);
                if (!entry->action.execute.IsBound()) {
                    action.execute = {};
                }

                builder.AddSubMenu(entry->label, Move(fill.Value()), Move(action));
                break;
            }
            case MenuEntryKind::Separator:
                builder.AddSeparator();
                break;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MenuRegistry::FillToolBar(StringView menu, ui::ToolBarBuilder& builder,
                                       const MenuFillContext& context) noexcept {
    MenuFillScope scope(filling_, Delegate<void()>::CreateLambda([this]() noexcept { EndFill(); }));
    detail::MenuGenerated generated(allocator_);
    if (auto made = Generate(menu, generated); !made) {
        return made;
    }

    for (const detail::MenuGeneratedSection& section : generated.sections) {
        if (section.entries.IsEmpty() && section.fills.IsEmpty()) {
            continue;
        }

        builder.BeginSection(section.name);
        for (const detail::MenuSectionRecord* dynamic : section.fills) {
            if (!dynamic->fill.toolBar.IsBound()) {
                Log::Warning(LogEditorFramework,
                             "Menu '{Menu}' dynamic section '{Name}' has no tool bar fill; it is "
                             "skipped",
                             menu, section.name);
                continue;
            }

            if (auto filled = dynamic->fill.toolBar.Execute(builder, context); !filled) {
                Log::Warning(LogEditorFramework,
                             "Menu '{Menu}' dynamic section '{Name}' could not be filled ({Error})",
                             menu, section.name, ErrorCodeName(filled.Error()));
            }
        }

        for (const SharedPtr<detail::MenuEntryRecord>& entry : section.entries) {
            if (!entry->IsShown(context)) {
                continue;
            }

            if (entry->kind == MenuEntryKind::Separator) {
                builder.AddSeparator();
                continue;
            }

            // 칸 스타일·겹침 아이콘·글자 보이기는 이 항목이 만드는 블록 하나에 준다(44.4.1 1·5 — 뺀
            // 항목이면 빌더가 다음 블록에 넘기지 않도록 Add 바로 앞에서 준다).
            const auto applyBlockLook = [&builder, &entry]() noexcept {
                builder.SetNextBlockStyle(entry->styleName.View());
                builder.SetNextBlockOverlay(entry->action.overlayIcon, entry->action.overlayColor);
                if (entry->liveOverlay.IsBound()) {
                    builder.SetNextBlockLiveOverlay(Delegate<ui::ToolBarOverlay()>::CreateWeak(
                        entry, &detail::MenuEntryRecord::Overlay));
                }

                builder.SetNextBlockLabelVisibility(entry->showLabel);
                builder.SetNextBlockDownArrow(entry->downArrow);
            };

            if (entry->kind == MenuEntryKind::Command) {
                // 매핑된 목록이 먼저다(UE GetActionForCommand): 채우기 문맥에서 매핑된 것 → 툴바
                // 빌더 자기 목록에 매핑된 것 → 정의만 있는 것(문맥 먼저, 항목은 꺼진 채 보인다).
                // 둘 다 없는 id는 툴바 전체를 실패시키므로 그 항목만 뺀다(25.5절 4).
                const ui::CommandList* commands = context.FindCommands(entry->command);
                const ui::CommandList* own = builder.Commands();
                const bool contextMapped =
                    commands != nullptr && commands->IsMapped(entry->command);
                if (!contextMapped && own != nullptr &&
                    (commands == nullptr || own->IsMapped(entry->command))) {
                    commands = own;
                }

                if (commands == nullptr ||
                    commands->Definitions().Find(entry->command) == nullptr) {
                    Log::Warning(
                        LogEditorFramework,
                        "Tool bar '{Menu}' entry '{Name}' names command {Id} that the tool "
                        "bar command list does not have; the entry is skipped",
                        menu, entry->name.View(), entry->command);
                    continue;
                }

                applyBlockLook();
                builder.AddCommand(entry->command, *commands, entry->action.check,
                                   entry->action.icon, entry->label);
                continue;
            }

            // 툴바는 Text를 묶어 언어가 바뀌면 다시 푼다(25.5절 5).
            if (entry->kind == MenuEntryKind::Action) {
                applyBlockLook();
                builder.AddButton(entry->label, entry->action.icon, ForwardAction(entry),
                                  entry->action.toolTip);
                continue;
            }

            String name(allocator_);
            if (auto copied = name.TryAssign(entry->subMenu.View()); !copied) {
                return copied;
            }

            auto fill =
                ui::MenuFill::TryCreateLambda(allocator_,
                                              [registry = this, name = Move(name), context](
                                                  ui::MenuBuilder& sub) noexcept -> Result<void> {
                                                  return registry->Fill(name.View(), sub, context);
                                              });
            if (!fill) {
                return Result<void>::Failure(fill.Error());
            }

            // SubMenu 항목의 canExecute는 콤보 켜짐이다(44.4.1 1 — Play Options는 Tryout 중 꺼짐).
            Delegate<bool()> canExecute;
            if (entry->action.canExecute.IsBound()) {
                canExecute =
                    Delegate<bool()>::CreateWeak(entry, &detail::MenuEntryRecord::CanExecute);
            }

            applyBlockLook();
            if (entry->settingsCombo) {
                builder.AddSettingsComboButton(entry->label, Move(fill.Value()),
                                               entry->action.toolTip, Move(canExecute));
                continue;
            }

            builder.AddComboButton(entry->label, entry->action.icon, Move(fill.Value()),
                                   entry->action.toolTip, Move(canExecute));
        }
    }

    return Result<void>::Success();
}

Result<void> MenuRegistry::CollectBarMenus(StringView bar, Array<MenuBarItem>& out) noexcept {
    MenuFillScope scope(filling_, Delegate<void()>::CreateLambda([this]() noexcept { EndFill(); }));
    detail::MenuGenerated generated(allocator_);
    if (auto made = Generate(bar, generated); !made) {
        return made;
    }

    for (const detail::MenuGeneratedSection& section : generated.sections) {
        if (!section.fills.IsEmpty()) {
            Log::Warning(LogEditorFramework,
                         "Menu bar '{Menu}' dynamic section '{Name}' is not supported; it is "
                         "skipped",
                         bar, section.name);
        }

        for (const SharedPtr<detail::MenuEntryRecord>& entry : section.entries) {
            if (entry->kind != MenuEntryKind::SubMenu) {
                Log::Warning(LogEditorFramework,
                             "Menu bar '{Menu}' entry '{Name}' is not a sub-menu; it is skipped",
                             bar, entry->name.View());
                continue;
            }

            if (auto pushed = out.TryPushBack(
                    MenuBarItem{.label = entry->label.Clone(), .menu = entry->subMenu.View()});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MenuRegistry::Outline(StringView menu, Array<MenuOutlineItem>& out) noexcept {
    MenuFillScope scope(filling_, Delegate<void()>::CreateLambda([this]() noexcept { EndFill(); }));
    detail::MenuGenerated generated(allocator_);
    if (auto made = Generate(menu, generated); !made) {
        return made;
    }

    for (const detail::MenuGeneratedSection& section : generated.sections) {
        if (auto pushed = out.TryPushBack(MenuOutlineItem{.kind = MenuOutlineKind::Section,
                                                          .name = section.name,
                                                          .heading = section.heading});
            !pushed) {
            return pushed;
        }

        for (usize index = 0; index < section.fills.Size(); ++index) {
            if (auto pushed = out.TryPushBack(
                    MenuOutlineItem{.kind = MenuOutlineKind::DynamicFill, .name = section.name});
                !pushed) {
                return pushed;
            }
        }

        for (const SharedPtr<detail::MenuEntryRecord>& entry : section.entries) {
            if (auto pushed = out.TryPushBack(MenuOutlineItem{.kind = MenuOutlineKind::Entry,
                                                              .name = entry->name.View(),
                                                              .entry = entry->kind,
                                                              .subMenu = entry->subMenu.View()});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
