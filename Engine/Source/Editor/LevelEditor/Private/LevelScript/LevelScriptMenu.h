#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class LevelScriptOpener;
class MenuFillContext;
class MenuOwnerToken;
class MenuRegistry;

// 주 툴바 Sparks 메뉴의 "Level Scripts" 묶음이다(Docs/Design/LevelScript 11.10절 "자리" — UE
// FLevelEditorToolBar의 "Level Blueprints" 묶음). "Open Level Script" 하나를 Project Settings 묶음
// 앞에 둔다. 모듈 수명 객체이고 메뉴 소유자보다 오래 산다.
class LevelScriptMenu final {
public:
    LevelScriptMenu(Allocator& allocator, LevelScriptOpener& opener) noexcept;

    LevelScriptMenu(const LevelScriptMenu&) = delete;
    LevelScriptMenu& operator=(const LevelScriptMenu&) = delete;

    // owner로 묶음을 더한다(소유자를 놓으면 빠진다). WorldOverrideMenu가 메뉴를 등록한 뒤에
    // 부른다. 오류는 등록부의 것이다.
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner) noexcept;

    // 묶음을 채운다. 문맥이 없으면 항목은 꺼진다.
    Result<void> Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;

private:
    Allocator& allocator_;
    LevelScriptOpener& opener_;
};

} // namespace rocks::editor
