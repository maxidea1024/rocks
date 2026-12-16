#include "WorldOverrideMenu.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "DirectorOverride.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 콤보 글·툴팁·아이콘이다(UE "Blueprints"·"List of world Blueprints available to the user for
// editing or creation." — LevelEditorToolBar.cpp 1485–1494행, Rocks 스크립트 이름 Sparks).
constexpr TextLiteral SparksComboText = Loc("LevelEditor.ToolBar.Sparks", "Sparks");
constexpr TextLiteral SparksComboToolTip =
    Loc("LevelEditor.ToolBar.SparksToolTip",
        "List of world Sparks classes available to the user for editing or creation.");
// Engine/Content/Editor/Icons/Toolbar/Sparks.svg다.
constexpr ui::VectorImageKey SparksComboIcon = ui::VectorImageKey::FromPath("Toolbar/Sparks");
// World Override 절 머리다(UE "World Override" — 2000행).
constexpr TextLiteral WorldOverrideHeading =
    Loc("LevelEditor.Sparks.WorldOverride", "World Override");
// Director 행 글·툴팁이다(UE "GameMode: {0}"·"GameMode: Not overridden!" — 900–918행. 툴팁은 UE
// "Select, edit, or create a new {Class} blueprint for the world"에서 지금 없는 edit·create를
// 뺐다).
constexpr TextLiteral DirectorLabelText =
    Loc("LevelEditor.Sparks.DirectorLabel", "Director: {Class}");
constexpr TextLiteral DirectorNotOverriddenText =
    Loc("LevelEditor.Sparks.DirectorNotOverridden", "Director: Not overridden!");
constexpr TextLiteral DirectorToolTip =
    Loc("LevelEditor.Sparks.DirectorToolTip", "Select the GameDirector class for the world");
// 고르기 하위 메뉴 행·머리다(UE "Select {RootClass} Class"·"Select {RootClass} class" — 400–425행·
// 855행).
constexpr TextLiteral SelectDirectorClassText =
    Loc("LevelEditor.Sparks.SelectDirectorClass", "Select GameDirector Class");
constexpr TextLiteral SelectDirectorClassToolTip =
    Loc("LevelEditor.Sparks.SelectDirectorClassToolTip",
        "Select a GameDirector class and assign it to the world");
constexpr TextLiteral SelectDirectorClassHeading =
    Loc("LevelEditor.Sparks.SelectDirectorClassHeading", "Select GameDirector class");
// 비우기 항목이다(UE 클래스 선택기 bShowNoneOption).
constexpr TextLiteral DirectorNoneText = Loc("LevelEditor.Sparks.None", "None");
// 이름을 못 읽은 override의 TypeId 글 자리다(Guid 36자 표기 + 여유).
constexpr usize DirectorIdTextBytes = 48;

// 열린 레벨의 지금 override다(레벨이 없으면 NotFound — 체크 표시는 그때 거짓).
Result<TypeId> ReadOpenDirectorOverride(EditorLevelSession* levels) noexcept {
    World* world = levels != nullptr && levels->IsOpen() ? levels->GetWorld() : nullptr;
    if (world == nullptr) {
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    return ReadDirectorOverride(*world);
}

// 지금 override가 type인지다(읽을 수 없으면 거짓).
bool IsDirectorOverride(EditorLevelSession* levels, TypeId type) noexcept {
    auto current = ReadOpenDirectorOverride(levels);
    return current && current.Value() == type;
}

// override가 있는지다(읽을 수 없으면 거짓).
bool HasDirectorOverride(EditorLevelSession* levels) noexcept {
    auto current = ReadOpenDirectorOverride(levels);
    return current && current.Value() != TypeId{};
}

} // namespace

WorldOverrideMenu::WorldOverrideMenu(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> WorldOverrideMenu::Register(MenuRegistry& registry,
                                         const MenuOwnerToken& owner) noexcept {
    auto registered = registry.RegisterMenu(owner, LevelEditorSparksMenuName);
    if (registered) {
        // UE는 Content 묶음 Add 다음에 Blueprints 콤보를 단다(1485–1494행).
        registered =
            registry.AddEntry(owner, ShellMainToolBarName, ShellToolBarContentSection,
                              {.kind = MenuEntryKind::SubMenu,
                               .name = ShellToolBarSparksEntry,
                               .label = SparksComboText,
                               .action = {.icon = SparksComboIcon, .toolTip = SparksComboToolTip},
                               .subMenu = LevelEditorSparksMenuName,
                               .insert = {.position = MenuInsertPosition::After,
                                          .target = ShellToolBarAddContentEntry}});
    }

    if (registered) {
        WorldOverrideMenu* self = this;
        registered = registry.AddDynamicSection(
            owner, LevelEditorSparksMenuName,
            {.name = LevelEditorWorldOverrideSection, .heading = Text(WorldOverrideHeading)},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                     return self->Fill(menu, fill);
                 })});
    }

    return registered;
}

bool WorldOverrideMenu::CanChoose(const LevelEditorMenuContext& context) noexcept {
    return context.levels != nullptr && context.levels->IsOpen() && !context.levels->IsReadOnly();
}

Result<void> WorldOverrideMenu::Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
    // 고를 곳이 없으면 꺼진 행이다(41.6절 1). 문맥 없음은 배선 잘못이라 Warning 한 번이다.
    const LevelEditorMenuContext* context = fill.Find<LevelEditorMenuContext>();
    if (context == nullptr || context->levels == nullptr) {
        if (!contextWarned_) {
            contextWarned_ = true;
            Log::Warning(LogLevelEditor,
                         "The Sparks menu has no level editor context; the Director row is off");
        }

        return AddUnavailableDirector(menu);
    }

    if (!context->levels->IsOpen() || context->levels->GetWorld() == nullptr) {
        return AddUnavailableDirector(menu);
    }

    auto current = ReadDirectorOverride(*context->levels->GetWorld());
    // 유효 WorldSettings가 없는 World(코드로 만든 비주 Level — NotFound)는 정상이고, 다른 읽기
    // 오류는 Warning 한 번이다.
    if (!current) {
        if (current.Error() != ErrorCode::NotFound && !readWarned_) {
            readWarned_ = true;
            Log::Warning(
                LogLevelEditor,
                "The Director override could not be read ({Error}); the Director row is off",
                ErrorCodeName(current.Error()));
        }

        return AddUnavailableDirector(menu);
    }

    WorldOverrideMenu* self = this;
    const LevelEditorMenuContext captured = *context;
    auto sub = ui::MenuFill::TryCreateLambda(allocator_,
                                             [self, captured](ui::MenuBuilder& inner) noexcept {
                                                 return self->FillDirector(inner, captured);
                                             });
    if (!sub) {
        return Result<void>::Failure(sub.Error());
    }

    // 체크는 override가 있을 때다(UE IsGameModeActive — 어느 값이 실제로 쓰이는지).
    EditorLevelSession* levels = context->levels;
    auto checked = Delegate<bool()>::TryCreateLambda(
        allocator_, [levels]() noexcept { return HasDirectorOverride(levels); });
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    menu.AddSubMenu(DirectorLabel(*context, current.Value()), Move(sub.Value()),
                    {.isChecked = Move(checked.Value()),
                     .check = ui::MenuCheckKind::Radio,
                     .toolTip = Text(DirectorToolTip)});
    return Result<void>::Success();
}

Result<void> WorldOverrideMenu::AddUnavailableDirector(ui::MenuBuilder& menu) noexcept {
    // 꺼진 하위 메뉴 행은 열리지 않아 채우기가 불리지 않는다.
    auto sub = ui::MenuFill::TryCreateLambda(
        allocator_, [](ui::MenuBuilder&) noexcept { return Result<void>::Success(); });
    if (!sub) {
        return Result<void>::Failure(sub.Error());
    }

    auto off = Delegate<bool()>::TryCreateLambda(allocator_, []() noexcept { return false; });
    if (!off) {
        return Result<void>::Failure(off.Error());
    }

    menu.AddSubMenu(Text(DirectorNotOverriddenText), Move(sub.Value()),
                    {.canExecute = Move(off.Value()),
                     .check = ui::MenuCheckKind::Radio,
                     .toolTip = Text(DirectorToolTip)});
    return Result<void>::Success();
}

Result<void> WorldOverrideMenu::FillDirector(ui::MenuBuilder& menu,
                                             const LevelEditorMenuContext& context) noexcept {
    WorldOverrideMenu* self = this;
    auto sub =
        ui::MenuFill::TryCreateLambda(allocator_, [self, context](ui::MenuBuilder& inner) noexcept {
            return self->FillDirectorClasses(inner, context);
        });
    if (!sub) {
        return Result<void>::Failure(sub.Error());
    }

    menu.AddSubMenu(Text(SelectDirectorClassText), Move(sub.Value()),
                    {.toolTip = Text(SelectDirectorClassToolTip)});
    return Result<void>::Success();
}

Result<void>
WorldOverrideMenu::FillDirectorClasses(ui::MenuBuilder& menu,
                                       const LevelEditorMenuContext& context) noexcept {
    Array<DirectorClassChoice> choices(allocator_);
    if (context.types == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The Director class list has no type registry; only None is shown");
    } else if (auto listed = CollectDirectorClasses(*context.types, choices); !listed) {
        Log::Warning(LogLevelEditor,
                     "The Director classes could not be listed ({Error}); only None is shown",
                     ErrorCodeName(listed.Error()));
        choices.Clear();
    }

    menu.BeginSection(Text(SelectDirectorClassHeading));
    // None(빈 TypeId)이 맨 앞이고 뒤로 후보다. 지금 값이 라디오 체크다.
    const usize count = choices.Size() + 1;
    for (usize index = 0; index < count; ++index) {
        const TypeId type = index == 0 ? TypeId{} : choices[index - 1].type;
        WorldOverrideMenu* self = this;
        const LevelEditorMenuContext captured = context;
        auto execute = Delegate<void()>::TryCreateLambda(
            allocator_, [self, captured, type]() noexcept { self->Choose(captured, type); });
        if (!execute) {
            return Result<void>::Failure(execute.Error());
        }

        auto canExecute = Delegate<bool()>::TryCreateLambda(
            allocator_, [captured]() noexcept { return CanChoose(captured); });
        if (!canExecute) {
            return Result<void>::Failure(canExecute.Error());
        }

        EditorLevelSession* levels = context.levels;
        auto checked = Delegate<bool()>::TryCreateLambda(
            allocator_, [levels, type]() noexcept { return IsDirectorOverride(levels, type); });
        if (!checked) {
            return Result<void>::Failure(checked.Error());
        }

        menu.AddEntry(index == 0 ? Text(DirectorNoneText) : choices[index - 1].displayName.Clone(),
                      {.execute = Move(execute.Value()),
                       .canExecute = Move(canExecute.Value()),
                       .isChecked = Move(checked.Value()),
                       .check = ui::MenuCheckKind::Radio});
    }

    return Result<void>::Success();
}

Text WorldOverrideMenu::DirectorLabel(const LevelEditorMenuContext& context,
                                      TypeId current) noexcept {
    if (current == TypeId{}) {
        return Text(DirectorNotOverriddenText);
    }

    Result<Text> named = Result<Text>::Failure(ErrorCode::NotReady);
    if (context.types != nullptr) {
        auto lease = context.types->Acquire(current);
        named =
            lease ? TypeDisplayName(lease.Value().Schema()) : Result<Text>::Failure(lease.Error());
    }

    if (named) {
        return Text::Format(DirectorLabelText, {{"Class", Move(named.Value())}});
    }

    // 형을 못 읽으면(등록부에 없는 형) TypeId 글로 보인다 — 조용히 숨기지 않는다.
    char storage[DirectorIdTextBytes];
    FixedStringBuilder guid{Span<char>(storage)};
    (void)guid.TryAppendFormat("{}", current);
    if (!labelWarned_) {
        labelWarned_ = true;
        Log::Warning(LogLevelEditor,
                     "The Director override {Type} has no readable class name ({Error}); its id "
                     "is shown",
                     guid.View(), ErrorCodeName(named.Error()));
    }

    return Text::Format(DirectorLabelText, {{"Class", Text::FromValue(guid.View())}});
}

void WorldOverrideMenu::Choose(const LevelEditorMenuContext& context, TypeId type) noexcept {
    CommandResult set;
    if (context.levels == nullptr) {
        set.status = CommandStatus::Rejected;
        set.issue = CommandIssue::UnknownDocument;
    } else {
        set = SetDirectorOverride(MakeOutlinerLevelTarget(allocator_, *context.levels), type);
    }

    if (!set.IsSuccess()) {
        Log::Warning(
            LogLevelEditor, "The Director override could not be set ({Status}, {Issue}, {Error})",
            CommandStatusName(set.status), CommandIssueName(set.issue), ErrorCodeName(set.error));
    }
}

} // namespace rocks::editor
