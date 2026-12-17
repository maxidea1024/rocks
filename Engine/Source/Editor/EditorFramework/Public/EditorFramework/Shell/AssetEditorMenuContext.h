#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class CommandList;
class DockManager;

} // namespace rocks::ui

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;

// 에셋 편집기 창의 메뉴·툴바 채우기 문맥 객체다(Docs/Design/MaterialEditor 5.7절 — UE
// UAssetEditorToolkitMenuContext). host가 창마다 하나 두고 그 창 메뉴 막대·툴바 채우기
// 문맥(MenuFillContext::Add)에 넣는다. 편집기 모듈의 동적 묶음은 Find<AssetEditorMenuContext>()로
// 어느 창인지 안다. 칸은 창이 사는 동안 유효하다(commands·docks는 없을 수 있다).
//
// 사용 예(편집기 모듈 동적 묶음):
//   const auto* editor = context.Find<AssetEditorMenuContext>();
//   if (editor == nullptr || editor->window == nullptr) { /* Warning 뒤 비움 */ }
struct AssetEditorMenuContext {
    static constexpr StringView MenuContextName = "AssetEditor";

    // 창이 편집하는 에셋이다.
    AssetId asset{};
    // 편집기 공장이 만든 창 명령 목록이다(AssetEditorContent::commands — 없으면 null).
    const ui::CommandList* commands = nullptr;
    // 창 내용 안 독 영역이다(AssetEditorContent::docks — 없으면 null).
    ui::DockManager* docks = nullptr;
    // 창 서비스다.
    AssetEditorWindow* window = nullptr;
    // 편집기 표시 이름이다(AssetEditorDesc::displayName 복제 — 기본 공장은 null, Window 메뉴 탭
    // 묶음 머리글).
    const Text* displayName = nullptr;
};

} // namespace rocks::editor
