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

// 주 툴바 Sparks 콤보와 그 World Override 절이다(Docs/Design/RocksStrata 41장 41.6절 1 — UE
// FLevelEditorToolBar Blueprints 콤보·LevelEditorActionHelpers::CreateGameModeSubMenu). 메뉴
// `LevelEditor.MainToolBar.Sparks`를 등록해 셸 주 툴바 Content 묶음 Add 뒤에 콤보로 달고, 동적
// 묶음 World Override가 채우기 문맥의 LevelEditorMenuContext로 "Director: …" 라디오 하위 메뉴
// (Select GameDirector Class → None·GameDirector 후보)를 채운다. 고르면 유효 WorldSettings의
// directorOverride를 Transaction "Set Override Director Class"로 쓴다. 모듈 수명 객체가 쥐고 메뉴
// 소유자보다 오래 산다. 게임 스레드 전용이다.
class WorldOverrideMenu final {
public:
    explicit WorldOverrideMenu(Allocator& allocator) noexcept;

    WorldOverrideMenu(const WorldOverrideMenu&) = delete;
    WorldOverrideMenu& operator=(const WorldOverrideMenu&) = delete;

    // owner로 메뉴와 툴바 콤보·묶음을 등록한다(소유자를 놓으면 빠진다). 오류는 등록부의 것이다.
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner) noexcept;

    // 열린 레벨이 있고 읽기 전용이 아니면 참이다(Director 목록 항목 켜짐 — Tryout 중에도).
    static bool CanChoose(const LevelEditorMenuContext& context) noexcept;

private:
    Result<void> Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    // 고를 곳이 없을 때 꺼진 "Director: Not overridden!" 행을 넣는다(빈 팝업 대신 — UE 행은 늘
    // 있다).
    Result<void> AddUnavailableDirector(ui::MenuBuilder& menu) noexcept;
    Result<void> FillDirector(ui::MenuBuilder& menu,
                              const LevelEditorMenuContext& context) noexcept;
    Result<void> FillDirectorClasses(ui::MenuBuilder& menu,
                                     const LevelEditorMenuContext& context) noexcept;
    // 지금 override의 행 글이다("Director: {Class}" — 비면 "Director: Not overridden!"). 형 이름을
    // 못 읽으면 TypeId 글이고 Warning은 이 객체 수명 동안 한 번이다.
    Text DirectorLabel(const LevelEditorMenuContext& context, TypeId current) noexcept;
    // 메뉴 항목 동작이다(실패는 Warning).
    void Choose(const LevelEditorMenuContext& context, TypeId type) noexcept;

    Allocator& allocator_;
    bool labelWarned_ = false;
    bool contextWarned_ = false;
    bool readWarned_ = false;
};

} // namespace rocks::editor
