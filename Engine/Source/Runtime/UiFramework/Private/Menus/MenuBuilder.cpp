#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Menus/MakeCommandAction.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/UniformGrid.h>
#include <UiFramework/Menus/MenuSeparator.h>
#include <UiFramework/Menus/MenuWidgetSlot.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMenuBuilder{"UiFramework.MenuBuilder"};
// 아이콘 칸 폭은 아이콘 + 2다(UE WidthOverride(MenuIconSize + 2)).
constexpr float IconColumnExtra = 2.0f;

} // namespace

MenuBuilder::MenuBuilder(const SharedPtr<MenuContext>& context, MenuAnchor* owner) noexcept
    : context_(context) {
    if (!context_) {
        status_ = Result<void>::Failure(ErrorCode::InvalidArgument);
        return;
    }

    Allocator& allocator = context_->GetAllocator();
    auto panel = SharedPtr<MenuPanel>::TryMake(allocator, allocator, context_, owner);
    if (!panel) {
        status_ = Result<void>::Failure(panel.Error());
        return;
    }

    panel_ = Move(panel.Value());
}

void MenuBuilder::FlushPending() noexcept {
    // 구분선과 묶음 제목은 다음 항목이 올 때 넣는다(맨 앞·이어진·맨 끝 구분선이 생기지 않고, 항목
    // 없는 묶음은 제목도 보이지 않는다 — UE ToolMenus가 빈 묶음을 빼는 것과 같은 결과).
    if (!status_) {
        return;
    }

    if (pendingSeparator_) {
        pendingSeparator_ = false;
        AddSeparatorItem();
    }

    if (status_ && !pendingHeading_.IsEmpty()) {
        const Text heading = Move(pendingHeading_);
        pendingHeading_ = Text();
        AddHeading(heading);
        if (status_ && separatorAfterHeading_) {
            AddSeparatorItem();
        }
    }

    separatorAfterHeading_ = false;
}

Result<void> MenuBuilder::AddRow(const Text& label, MenuAction&& action, KeyChord shortcut,
                                 MenuAnchor::MenuFactory&& subMenu) noexcept {
    const MenuStyle& style = context_->Style();
    auto text = context_->MakeLabel(label, style.label.font);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    SharedPtr<TextLabel> keys;
    // 단축키도 대신할 글도 없으면 칸을 비운다. 단축키 글자는 수정키·키 이름 Text라 창 언어를
    // 따른다(Docs/Design/Localization 8.5절 LZ3k3b).
    const bool hasText = !action.keybinding.IsEmpty();
    if (hasText || (shortcut.IsValid() && shortcut != KeyChord{})) {
        auto chord =
            hasText ? Result<Text>::Success(Move(action.keybinding)) : KeyChordText(shortcut);
        auto made = chord ? context_->MakeLabel(chord.Value(), style.keybinding.font)
                          : Result<SharedPtr<TextLabel>>::Failure(chord.Error());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        keys = Move(made.Value());
        // 키 조합은 대문자로 보인다(UE SMenuEntryBlock — GetInputText().ToUpper()). 레이블의
        // 변환이라 묶인 글은 그대로다.
        if (!hasText) {
            if (auto upper = keys->SetTransformPolicy(TextTransformPolicy::ToUpper); !upper) {
                return upper;
            }
        }
    }

    SharedPtr<TextLabel> description;
    if (!action.description.IsEmpty()) {
        auto made = context_->MakeLabel(action.description, style.description.font);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        description = Move(made.Value());
    }

    Allocator& allocator = context_->GetAllocator();
    auto row = SharedPtr<MenuRow>::TryMake(allocator, allocator, context_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    auto built = row.Value()->Construct({.label = Move(text.Value()),
                                         .keybinding = Move(keys),
                                         .description = Move(description),
                                         .check = action.check,
                                         .isChecked = Move(action.isChecked),
                                         .isUndetermined = Move(action.isUndetermined),
                                         .canExecute = Move(action.canExecute),
                                         .execute = Move(action.execute),
                                         .subMenu = Move(subMenu),
                                         .icon = action.icon,
                                         .overlayIcon = action.overlayIcon,
                                         .overlayColor = action.overlayColor,
                                         .toolTip = Move(action.toolTip),
                                         .describe = Move(action.describe),
                                         .keepsMenuOpen = action.keepsMenuOpen,
                                         .isDimmed = action.isDimmed});
    if (!built) {
        return built;
    }

    hasItems_ = true;
    return panel_->AddRow(row.Value());
}

void MenuBuilder::AddEntry(const Text& label, MenuAction action, KeyChord shortcut) noexcept {
    FlushPending();
    if (status_) {
        status_ = AddRow(label, Move(action), shortcut, {});
    }
}

void MenuBuilder::AddCommand(Guid id, const CommandList& commands, MenuCheckKind check,
                             VectorImageKey icon, const Text& labelOverride,
                             bool keepsMenuOpen) noexcept {
    const CommandInfo* info = commands.Definitions().Find(id);
    if (!info) {
        if (status_) {
            status_ = Result<void>::Failure(ErrorCode::NotFound);
        }

        return;
    }

    // 명령 목록은 메뉴보다 오래 산다(문서 계약). 실행·사용 가능·체크는 그때그때 묻는다. 이름·
    // 설명은 명령의 Text를 그대로 묶는다(언어 전환을 따른다).
    CommandDelegates delegates = MakeCommandAction(commands, id);
    MenuAction action{.execute = Move(delegates.execute),
                      .canExecute = Move(delegates.canExecute),
                      .isChecked = Move(delegates.isChecked),
                      .check = check,
                      .icon = icon,
                      .toolTip = info->description.Clone(),
                      .describe = Move(delegates.describe),
                      .keepsMenuOpen = keepsMenuOpen};
    // 바꾼 글은 이름만 바꾼다(UE FMenuBuilder::AddMenuEntry LabelOverride — 툴팁·단축키는 명령).
    const Text label = labelOverride.IsEmpty() ? commands.LabelOf(id) : labelOverride.Clone();
    AddEntry(label, Move(action), FirstValidChord(commands.Bindings().Chords(*info)));
}

void MenuBuilder::AddWidget(const Text& label, const SharedPtr<Element>& widget,
                            VectorImageKey icon) noexcept {
    FlushPending();
    if (!status_) {
        return;
    }

    if (!widget) {
        status_ = Result<void>::Failure(ErrorCode::InvalidArgument);
        return;
    }

    const MenuStyle& style = context_->Style();
    Allocator& allocator = context_->GetAllocator();
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    // 칸 틀은 hover·누름을 패널에 알려 열린 하위 메뉴를 닫는다(UE SWidgetBlock — 19.5절).
    auto holder = SharedPtr<MenuWidgetSlot>::TryMake(allocator, allocator, panel_.Get());
    if (!row || !holder) {
        status_ = Result<void>::Failure(ErrorCode::OutOfMemory);
        return;
    }

    SharedPtr<Element> caption;
    if (!label.IsEmpty()) {
        auto text = context_->MakeLabel(label, style.label.font);
        auto padded = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!text || !padded) {
            status_ = Result<void>::Failure(!text ? text.Error() : padded.Error());
            return;
        }

        // 여백용 Frame은 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다).
        status_ = padded.Value()->SetStyleBrush(StyleBrush::None());
        if (status_) {
            status_ = padded.Value()->SetPadding(style.labelPadding);
        }

        if (status_) {
            status_ = padded.Value()->TryAddChild(text.Value());
        }

        if (!status_) {
            return;
        }

        caption = padded.Value();
    }

    StackPanel::SlotArgs slots[2] = {
        {.align = StackAlignment::Center, .content = caption},
        {.size = Fill(1.0f), .align = StackAlignment::Center, .content = widget}};
    const usize first = caption ? 0u : 1u;
    status_ = row.Value()->Construct(
        {.slots = Span<const StackPanel::SlotArgs>(slots + first, 2 - first)});
    if (status_) {
        Vec4 padding = style.rowPadding;
        if (caption) {
            padding.x += MenuWidgetIndent;
            padding.z += MenuWidgetTrailing;
        }

        if (icon != VectorImageKey{}) {
            // 아이콘은 그 폭에 2를 더한 칸의 가운데다.
            const float left = padding.x + style.iconPadding.x;
            holder.Value()->SetIcon(icon, left + IconColumnExtra * 0.5f, style.iconSize);
            padding.x = left + style.iconSize + IconColumnExtra + style.iconPadding.z;
        }

        status_ = holder.Value()->SetPadding(padding);
    }

    if (status_) {
        status_ = holder.Value()->TryAddChild(row.Value());
    }

    if (status_) {
        status_ = panel_->AddItem(holder.Value());
    }

    hasItems_ = hasItems_ || static_cast<bool>(status_);
}

void MenuBuilder::AddColumns(Span<const MenuFill> columns) noexcept {
    FlushPending();
    if (!status_) {
        return;
    }

    Allocator& allocator = context_->GetAllocator();
    auto grid = SharedPtr<UniformGrid>::TryMake(allocator, allocator);
    auto holder = SharedPtr<MenuWidgetSlot>::TryMake(allocator, allocator, panel_.Get());
    if (!grid || !holder) {
        status_ = Result<void>::Failure(ErrorCode::OutOfMemory);
        return;
    }

    MenuPanel* previous = nullptr;
    for (usize index = 0; index < columns.Size(); ++index) {
        MenuBuilder column(context_, panel_->Owner());
        if (columns[index].IsBound()) {
            status_ = columns[index].Execute(column);
        }

        auto made = column.MakePanel();
        if (status_ && !made) {
            status_ = Result<void>::Failure(made.Error());
        }

        if (!status_) {
            return;
        }

        made.Value()->JoinColumn(*panel_, previous);
        previous = made.Value().Get();
        status_ = grid.Value()->TryAddSlot(made.Value(), 0, static_cast<uint32>(index));
        if (!status_) {
            return;
        }
    }

    status_ = holder.Value()->TryAddChild(grid.Value());
    if (status_) {
        // UE SWidgetBlock — 라벨이 없는 위젯의 둘레 1이다.
        status_ = holder.Value()->SetPadding({1.0f, 1.0f, 1.0f, 1.0f});
    }

    if (status_) {
        status_ = panel_->AddItem(holder.Value());
    }

    hasItems_ = hasItems_ || static_cast<bool>(status_);
}

void MenuBuilder::AddSeparator() noexcept {
    // 묶음 제목 바로 뒤의 선은 제목 아래에 긋는다(UE File 메뉴의 Exit).
    if (pendingHeading_.IsEmpty()) {
        pendingSeparator_ = hasItems_;
    } else {
        separatorAfterHeading_ = true;
    }
}

void MenuBuilder::AddSeparatorItem() noexcept {
    Allocator& allocator = context_->GetAllocator();
    auto separator = SharedPtr<MenuSeparator>::TryMake(allocator, allocator, context_->Style());
    status_ =
        separator ? panel_->AddItem(separator.Value()) : Result<void>::Failure(separator.Error());
}

void MenuBuilder::BeginSection(const Text& heading) noexcept {
    // 묶음은 제목으로만 나눈다. 선이 필요한 자리는 AddSeparator로 따로 둔다(UE
    // FMenuBuilder::ApplySectionBeginning).
    pendingHeading_ = heading.Clone();
    separatorAfterHeading_ = false;
}

void MenuBuilder::AddHeading(const Text& heading) noexcept {
    const MenuStyle& style = context_->Style();
    Allocator& allocator = context_->GetAllocator();
    auto text = context_->MakeLabel(heading, style.heading.font);
    auto title = SharedPtr<MenuHeading>::TryMake(allocator, allocator, style);
    if (!text || !title) {
        status_ = Result<void>::Failure(!text ? text.Error() : title.Error());
        return;
    }

    // 묶음 제목은 대문자로 보인다(UE SHeadingBlock — 화면 언어의 규칙, Localization 5.10절).
    // 레이블의 변환 정책이라 언어가 바뀌어 다시 풀어도 대문자다. 묶이지 않은 레이블(레이블 factory
    // 계약 위반 — LZ2c까지의 셸 다리)에는 정책이 닿지 않으므로 원인을 남긴다.
    if (!text.Value()->IsTextBound()) {
        Log::Error(LogMenuBuilder, "A menu heading label is not bound to its text, so it is not "
                                   "shown in upper case (the menu label factory must bind it)");
    }

    status_ = text.Value()->SetTransformPolicy(TextTransformPolicy::ToUpper);
    if (status_) {
        status_ = title.Value()->SetLabel(text.Value());
    }

    if (status_) {
        status_ = panel_->AddItem(title.Value());
    }
}

void MenuBuilder::AddSubMenu(const Text& label, MenuFill fill, MenuAction action) noexcept {
    FlushPending();
    if (!status_) {
        return;
    }

    // 하위 메뉴는 열 때마다 채운다(UE FNewMenuDelegate). 하위 메뉴의 owner는 그 항목이다 — 항목이
    // 만들어진 뒤 factory를 바꿔 단다.
    status_ = AddRow(label, Move(action), {}, MenuAnchor::MenuFactory::CreateLambda([]() noexcept {
                         return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
                     }));
    if (!status_) {
        return;
    }

    auto& row = StaticElementCast<MenuRow>(*panel_->ChildAt(panel_->ChildCount() - 1));
    // 채우기 delegate를 품은 factory는 인라인 저장보다 커서 allocator에 둔다.
    auto factory = MenuAnchor::MenuFactory::TryCreateLambda(
        context_->GetAllocator(),
        [context = context_, owner = &row,
         fill = Move(fill)]() noexcept -> Result<SharedPtr<Element>> {
            MenuBuilder sub(context, owner);
            if (fill.IsBound()) {
                auto filled = fill.Execute(sub);
                if (!filled) {
                    return Result<SharedPtr<Element>>::Failure(filled.Error());
                }
            }

            auto panel = sub.MakePanel();
            if (!panel) {
                return Result<SharedPtr<Element>>::Failure(panel.Error());
            }

            return Result<SharedPtr<Element>>::Success(panel.Value());
        });
    if (!factory) {
        status_ = Result<void>::Failure(factory.Error());
        return;
    }

    row.SetMenuFactory(Move(factory.Value()));
}

void MenuBuilder::AddCommandSubMenu(Guid id, const CommandList& commands, MenuFill fill,
                                    MenuCheckKind check, VectorImageKey icon,
                                    const Text& labelOverride) noexcept {
    const CommandInfo* info = commands.Definitions().Find(id);
    if (!info) {
        if (status_) {
            status_ = Result<void>::Failure(ErrorCode::NotFound);
        }

        return;
    }

    // 단축키는 대문자로 보인다(UE FToolMenuEntry InputBindingLabel — GetInputText().ToUpper()).
    Text keys;
    const KeyChord chord = FirstValidChord(commands.Bindings().Chords(*info));
    if (chord.IsValid() && chord != KeyChord{}) {
        if (auto shown = KeyChordText(chord); shown) {
            keys = shown.Value().ToUpper();
        }
    }

    CommandDelegates delegates = MakeCommandAction(commands, id);
    AddSubMenu(labelOverride.IsEmpty() ? commands.LabelOf(id) : labelOverride.Clone(), Move(fill),
               MenuAction{.execute = Move(delegates.execute),
                          .canExecute = Move(delegates.canExecute),
                          .isChecked = Move(delegates.isChecked),
                          .check = check,
                          .icon = icon,
                          .toolTip = info->description.Clone(),
                          .describe = Move(delegates.describe),
                          .keybinding = Move(keys)});
}

Result<SharedPtr<MenuPanel>> MenuBuilder::MakePanel() noexcept {
    if (!status_) {
        return Result<SharedPtr<MenuPanel>>::Failure(status_.Error());
    }

    return Result<SharedPtr<MenuPanel>>::Success(panel_);
}

} // namespace rocks::ui
