#pragma once

#include <Core/Result.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>

namespace rocks::ui {
class MenuBuilder;
} // namespace rocks::ui

namespace rocks::editor {

class MenuFillContext;
class MenuOwnerToken;
class MenuRegistry;
class SettingsEditorModuleApi;

// 주 툴바 Sparks 콤보와 그 Project Settings·World Override 절이다(Docs/Design/RocksStrata 41장
// 41.6절 1·3 — UE FLevelEditorToolBar Blueprints 콤보·LevelEditorActionHelpers::
// CreateGameModeSubMenu). 메뉴 `LevelEditor.MainToolBar.Sparks`를 등록해 셸 주 툴바 Content 묶음
// Add 뒤에 콤보로 단다. 동적 묶음 Project Settings는 프로젝트 기본 Director(MapsSettings::
// globalDefaultDirector)를, 그 뒤 World Override는 열린 레벨의 directorOverride를 채우기 문맥의
// LevelEditorMenuContext로 "Director: …" 라디오 하위 메뉴(Select GameDirector Class → None·
// GameDirector 후보)로 채운다. World 쪽은 Transaction "Set Override Director Class"로 쓰고, Project
// 쪽은 SettingsEditorModuleApi::WriteProjectSetting으로 프로젝트 층 파일에 쓴다(기록부 밖). 모듈
// 수명 객체가 쥐고 메뉴 소유자보다 오래 산다. 게임 스레드 전용이다.
class WorldOverrideMenu final {
public:
    explicit WorldOverrideMenu(Allocator& allocator) noexcept;

    WorldOverrideMenu(const WorldOverrideMenu&) = delete;
    WorldOverrideMenu& operator=(const WorldOverrideMenu&) = delete;

    // owner로 메뉴와 툴바 콤보·묶음을 등록한다(소유자를 놓으면 빠진다). settings는 프로젝트 값
    // 쓰기 길이고 이 객체보다 오래 산다(의존 모듈). 오류는 등록부의 것이다.
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner,
                          SettingsEditorModuleApi& settings) noexcept;

    // 열린 레벨이 있고 읽기 전용이 아니면 참이다(Director 목록 항목 켜짐 — Tryout 중에도).
    static bool CanChoose(const LevelEditorMenuContext& context) noexcept;

private:
    // 하위 목록이 고치는 값이다(UE bInProjectSettings).
    enum class DirectorTarget : uint8 {
        World,
        Project,
    };

    Result<void> Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    Result<void> FillProject(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    // 고를 곳이 없을 때 꺼진 "Director: Not overridden!" 행을 넣는다(빈 팝업 대신 — UE 행은 늘
    // 있다).
    Result<void> AddUnavailableDirector(ui::MenuBuilder& menu) noexcept;
    // label의 꺼진 라디오 하위 메뉴 행이다(열리지 않는다).
    Result<void> AddDisabledDirectorRow(ui::MenuBuilder& menu, Text label, Text toolTip) noexcept;
    Result<void> FillDirector(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                              DirectorTarget target) noexcept;
    Result<void> FillDirectorClasses(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                                     DirectorTarget target) noexcept;
    // 지금 override의 행 글이다("Director: {Class}" — 비면 "Director: Not overridden!").
    Text DirectorLabel(const LevelEditorMenuContext& context, TypeId current) noexcept;
    // 프로젝트 행 글이다("Director: {Class}" — 비면 기본 GameDirector, 풀리지 않으면 저장된 글과
    // Warning 한 번).
    Text ProjectDirectorLabel(const LevelEditorMenuContext& context) noexcept;
    // 클래스 type의 표시 이름이다. 형 이름을 못 읽으면 TypeId 글이고 Warning은 이 객체 수명 동안
    // 한 번이다.
    Text ClassName(const LevelEditorMenuContext& context, TypeId type) noexcept;
    // 메뉴 항목 동작이다(실패는 Warning).
    void Choose(const LevelEditorMenuContext& context, TypeId type) noexcept;
    void ChooseProject(const LevelEditorMenuContext& context, TypeId type) noexcept;
    // 프로젝트 값을 쓸 수 있는지다(설정 문맥·쓰기 길·프로젝트 층 — UE CanSelectGameModeBlueprint).
    bool CanChooseProject(const LevelEditorMenuContext& context) const noexcept;

    Allocator& allocator_;
    SettingsEditorModuleApi* settings_ = nullptr;
    bool labelWarned_ = false;
    bool contextWarned_ = false;
    bool readWarned_ = false;
    bool projectContextWarned_ = false;
    bool projectResolveWarned_ = false;
};

} // namespace rocks::editor
