#include "WorldOverrideMenu.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "DirectorOverride.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssets/MapsSettings.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <Object/ClassRef.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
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
// Project Settings·World Override 절 머리다(UE "Project Settings"·"World Override" — 1991–2000행).
constexpr TextLiteral ProjectSettingsHeading =
    Loc("LevelEditor.Sparks.ProjectSettings", "Project Settings");
constexpr TextLiteral WorldOverrideHeading =
    Loc("LevelEditor.Sparks.WorldOverride", "World Override");
// Director 행 글·툴팁이다(UE "GameMode: {0}"·"GameMode: Not overridden!" — 900–918행. 툴팁은 UE
// "Select, edit, or create a new {Class} blueprint for the {TargetLocation}"에서 지금 없는
// edit·create를 뺐다).
constexpr TextLiteral DirectorLabelText =
    Loc("LevelEditor.Sparks.DirectorLabel", "Director: {Class}");
constexpr TextLiteral DirectorNotOverriddenText =
    Loc("LevelEditor.Sparks.DirectorNotOverridden", "Director: Not overridden!");
constexpr TextLiteral DirectorToolTip =
    Loc("LevelEditor.Sparks.DirectorToolTip", "Select the GameDirector class for the world");
constexpr TextLiteral ProjectDirectorToolTip = Loc("LevelEditor.Sparks.ProjectDirectorToolTip",
                                                   "Select the GameDirector class for the project");
// 고르기 하위 메뉴 행·머리다(UE "Select {RootClass} Class"·"Select {RootClass} class" — 400–425행·
// 855행. 툴팁 끝은 UE {TargetLocation} — 617행).
constexpr TextLiteral SelectDirectorClassText =
    Loc("LevelEditor.Sparks.SelectDirectorClass", "Select GameDirector Class");
constexpr TextLiteral SelectDirectorClassToolTip =
    Loc("LevelEditor.Sparks.SelectDirectorClassToolTip",
        "Select a GameDirector class and assign it to the world");
constexpr TextLiteral SelectProjectDirectorClassToolTip =
    Loc("LevelEditor.Sparks.SelectProjectDirectorClassToolTip",
        "Select a GameDirector class and assign it to the project");
// 프로젝트 설정 파일을 쓸 수 없을 때 Select 행 툴팁이다(UE "Cannot select classes when the config
// file is not writable!" — 609–611행, Rocks는 소스 관리가 없어 프로젝트 설정 파일).
constexpr TextLiteral ProjectSettingsNotWritableToolTip =
    Loc("LevelEditor.Sparks.ProjectSettingsNotWritable",
        "Cannot select classes when the project settings file is not writable!");
constexpr TextLiteral SelectDirectorClassHeading =
    Loc("LevelEditor.Sparks.SelectDirectorClassHeading", "Select GameDirector class");
// 비우기 항목이다(UE 클래스 선택기 bShowNoneOption).
constexpr TextLiteral DirectorNoneText = Loc("LevelEditor.Sparks.None", "None");
// 프로젝트 기본 Director 필드 도구 이름이다(MapsSettings — UE GlobalDefaultGameMode).
constexpr StringView ProjectDirectorFieldName = "globalDefaultDirector";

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

// 지금 프로젝트 기본 Director가 type인지다(풀 수 없으면 거짓 — 그때 어느 항목도 체크가 없다).
bool IsProjectDirector(const LevelEditorMenuContext& context, TypeId type) noexcept {
    if (context.settings == nullptr || context.types == nullptr) {
        return false;
    }

    auto current = ReadProjectDirector(*context.settings, *context.types);
    return current && current.Value() == type;
}

} // namespace

WorldOverrideMenu::WorldOverrideMenu(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> WorldOverrideMenu::Register(MenuRegistry& registry, const MenuOwnerToken& owner,
                                         SettingsEditorModuleApi& settings) noexcept {
    settings_ = &settings;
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

    WorldOverrideMenu* self = this;
    // Project Settings가 World Override 앞이다(등록 순서 — UE 1991–2000행).
    if (registered) {
        registered = registry.AddDynamicSection(
            owner, LevelEditorSparksMenuName,
            {.name = LevelEditorProjectSettingsSection, .heading = Text(ProjectSettingsHeading)},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                     return self->FillProject(menu, fill);
                 })});
    }

    if (registered) {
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

bool WorldOverrideMenu::CanChooseProject(const LevelEditorMenuContext& context) const noexcept {
    return settings_ != nullptr && context.settings != nullptr && context.types != nullptr &&
           settings_->CanWriteProjectSettings(*context.settings);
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
    auto sub = ui::MenuFill::TryCreateLambda(
        allocator_, [self, captured](ui::MenuBuilder& inner) noexcept {
            return self->FillDirector(inner, captured, DirectorTarget::World);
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

Result<void> WorldOverrideMenu::FillProject(ui::MenuBuilder& menu,
                                            const MenuFillContext& fill) noexcept {
    // 설정 문맥·형식 등록부가 없으면 꺼진 기본 행이다(41.6절 3). 배선 잘못이라 Warning 한 번이다.
    const LevelEditorMenuContext* context = fill.Find<LevelEditorMenuContext>();
    if (context == nullptr || context->settings == nullptr || context->types == nullptr ||
        settings_ == nullptr) {
        if (!projectContextWarned_) {
            projectContextWarned_ = true;
            Log::Warning(LogLevelEditor, "The Sparks menu has no settings context or type "
                                         "registry; the project Director row is off");
        }

        const LevelEditorMenuContext none{};
        return AddDisabledDirectorRow(
            menu, Text::Format(DirectorLabelText, {{"Class", ClassName(none, TypeId{})}}),
            Text(ProjectDirectorToolTip));
    }

    WorldOverrideMenu* self = this;
    const LevelEditorMenuContext captured = *context;
    auto sub = ui::MenuFill::TryCreateLambda(
        allocator_, [self, captured](ui::MenuBuilder& inner) noexcept {
            return self->FillDirector(inner, captured, DirectorTarget::Project);
        });
    if (!sub) {
        return Result<void>::Failure(sub.Error());
    }

    // 체크는 World override가 없을 때다(UE IsGameModeActive(…, true) — 실제로 쓰이는 쪽).
    EditorLevelSession* levels = context->levels;
    auto checked = Delegate<bool()>::TryCreateLambda(
        allocator_, [levels]() noexcept { return !HasDirectorOverride(levels); });
    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    menu.AddSubMenu(ProjectDirectorLabel(*context), Move(sub.Value()),
                    {.isChecked = Move(checked.Value()),
                     .check = ui::MenuCheckKind::Radio,
                     .toolTip = Text(ProjectDirectorToolTip)});
    return Result<void>::Success();
}

Result<void> WorldOverrideMenu::AddUnavailableDirector(ui::MenuBuilder& menu) noexcept {
    return AddDisabledDirectorRow(menu, Text(DirectorNotOverriddenText), Text(DirectorToolTip));
}

Result<void> WorldOverrideMenu::AddDisabledDirectorRow(ui::MenuBuilder& menu, Text label,
                                                       Text toolTip) noexcept {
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

    menu.AddSubMenu(Move(label), Move(sub.Value()),
                    {.canExecute = Move(off.Value()),
                     .check = ui::MenuCheckKind::Radio,
                     .toolTip = Move(toolTip)});
    return Result<void>::Success();
}

Result<void> WorldOverrideMenu::FillDirector(ui::MenuBuilder& menu,
                                             const LevelEditorMenuContext& context,
                                             DirectorTarget target) noexcept {
    WorldOverrideMenu* self = this;
    auto sub = ui::MenuFill::TryCreateLambda(
        allocator_, [self, context, target](ui::MenuBuilder& inner) noexcept {
            return self->FillDirectorClasses(inner, context, target);
        });
    if (!sub) {
        return Result<void>::Failure(sub.Error());
    }

    if (target == DirectorTarget::World) {
        menu.AddSubMenu(Text(SelectDirectorClassText), Move(sub.Value()),
                        {.toolTip = Text(SelectDirectorClassToolTip)});
        return Result<void>::Success();
    }

    // 프로젝트 쪽 Select 행은 설정 파일을 쓸 수 있을 때만 켜지고, 아니면 툴팁이 그 까닭이다(UE
    // CannotCreateSelectNativeProjectGameMode·GetSelectMenuTooltip — 609–611·844–852행).
    auto canExecute = Delegate<bool()>::TryCreateLambda(
        allocator_, [self, context]() noexcept { return self->CanChooseProject(context); });
    if (!canExecute) {
        return Result<void>::Failure(canExecute.Error());
    }

    const bool writable = CanChooseProject(context);
    menu.AddSubMenu(Text(SelectDirectorClassText), Move(sub.Value()),
                    {.canExecute = Move(canExecute.Value()),
                     .toolTip = Text(writable ? SelectProjectDirectorClassToolTip
                                              : ProjectSettingsNotWritableToolTip)});
    return Result<void>::Success();
}

Result<void> WorldOverrideMenu::FillDirectorClasses(ui::MenuBuilder& menu,
                                                    const LevelEditorMenuContext& context,
                                                    DirectorTarget target) noexcept {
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
            allocator_, [self, captured, type, target]() noexcept {
                if (target == DirectorTarget::Project) {
                    self->ChooseProject(captured, type);
                } else {
                    self->Choose(captured, type);
                }
            });
        if (!execute) {
            return Result<void>::Failure(execute.Error());
        }

        auto canExecute =
            Delegate<bool()>::TryCreateLambda(allocator_, [self, captured, target]() noexcept {
                return target == DirectorTarget::Project ? self->CanChooseProject(captured)
                                                         : CanChoose(captured);
            });
        if (!canExecute) {
            return Result<void>::Failure(canExecute.Error());
        }

        auto checked =
            Delegate<bool()>::TryCreateLambda(allocator_, [captured, type, target]() noexcept {
                return target == DirectorTarget::Project
                           ? IsProjectDirector(captured, type)
                           : IsDirectorOverride(captured.levels, type);
            });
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

    return Text::Format(DirectorLabelText, {{"Class", ClassName(context, current)}});
}

Text WorldOverrideMenu::ProjectDirectorLabel(const LevelEditorMenuContext& context) noexcept {
    ClassReferenceTextFailure why{};
    auto project = ReadProjectDirector(*context.settings, *context.types, &why);
    if (project) {
        // 빈 값은 실제로 쓰이는 기본 GameDirector다(UE "GameMode: New..."는 만들기가 없어 쓰지
        // 않는다).
        return Text::Format(DirectorLabelText, {{"Class", ClassName(context, project.Value())}});
    }

    // 풀리지 않으면 저장된 글 그대로다(게임 시작은 이 값에서 실패한다 — ERD134). 설정 struct가
    // 없으면(MapsSettings 미등록) 기본 이름이다.
    const auto* maps = static_cast<const MapsSettings*>(
        context.settings->FindSettings(GeneratedType<MapsSettings>::Id()));
    const StringView stored = maps != nullptr ? maps->globalDefaultDirector.View() : StringView();
    if (!projectResolveWarned_) {
        projectResolveWarned_ = true;
        if (maps == nullptr) {
            Log::Warning(LogLevelEditor, "The project Director could not be read: the maps "
                                         "settings are not registered; the default is shown");
        } else {
            Log::Warning(LogLevelEditor,
                         "The project Director '{Name}' could not be resolved: {Reason} ({Error})",
                         stored, ClassReferenceTextFailureReason(why),
                         ErrorCodeName(project.Error()));
        }
    }

    if (maps == nullptr) {
        return Text::Format(DirectorLabelText, {{"Class", ClassName(context, TypeId{})}});
    }

    return Text::Format(DirectorLabelText, {{"Class", Text::FromValue(stored)}});
}

Text WorldOverrideMenu::ClassName(const LevelEditorMenuContext& context, TypeId type) noexcept {
    // 빈 값은 기본 GameDirector다(생성 스키마 — 등록부 없이도 읽힌다).
    Result<Text> named = Result<Text>::Failure(ErrorCode::NotReady);
    if (type == TypeId{}) {
        named = TypeDisplayName(GeneratedType<GameDirector>::Schema());
    } else if (context.types != nullptr) {
        auto lease = context.types->Acquire(type);
        named =
            lease ? TypeDisplayName(lease.Value().Schema()) : Result<Text>::Failure(lease.Error());
    }

    if (named) {
        return Move(named.Value());
    }

    // 형을 못 읽으면(등록부에 없는 형) TypeId 글로 보인다 — 조용히 숨기지 않는다.
    char storage[DirectorIdTextBytes];
    FixedStringBuilder guid{Span<char>(storage)};
    (void)guid.TryAppendFormat("{}", type);
    if (!labelWarned_) {
        labelWarned_ = true;
        Log::Warning(LogLevelEditor,
                     "The Director class {Type} has no readable class name ({Error}); its id "
                     "is shown",
                     guid.View(), ErrorCodeName(named.Error()));
    }

    return Text::FromValue(guid.View());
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

void WorldOverrideMenu::ChooseProject(const LevelEditorMenuContext& context, TypeId type) noexcept {
    if (settings_ == nullptr || context.settings == nullptr || context.types == nullptr) {
        Log::Warning(LogLevelEditor, "The project Director could not be set ({Error})",
                     ErrorCodeName(ErrorCode::NotReady));
        return;
    }

    // 값은 타입 도구 이름(없으면 TypeId 텍스트), None은 빈 글자의 JSON 문자열이다(41.6절 3).
    String json(allocator_);
    if (auto made = ProjectDirectorValue(*context.types, type, json); !made) {
        Log::Warning(LogLevelEditor, "The project Director could not be set ({Error})",
                     ErrorCodeName(made.Error()));
        return;
    }

    // UE도 Transaction 없이 SetGlobalDefaultGameMode 뒤 Maps 절을 저장한다(기록부 밖).
    auto written =
        settings_->WriteProjectSetting(*context.settings, GeneratedType<MapsSettings>::Id(),
                                       ProjectDirectorFieldName, json.View());
    if (!written) {
        Log::Warning(LogLevelEditor, "The project Director could not be set ({Error})",
                     ErrorCodeName(written.Error()));
        return;
    }

    if (written.Value().shadowed) {
        Log::Warning(LogLevelEditor, "The project Director was written but a stronger settings "
                                     "layer overrides it");
    }
}

} // namespace rocks::editor
