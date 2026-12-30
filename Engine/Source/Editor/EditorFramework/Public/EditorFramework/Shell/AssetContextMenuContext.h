#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetBrowsing;

// 에셋 문맥 메뉴가 채우기 문맥에 싣는 고른 에셋이다(Docs/Design/AudioSystem 3.60.5절 — UE
// UContentBrowserAssetContextMenuContext). 다른 모듈이 종류 메뉴(AssetKindRegistry::MenuName)에
// 더한 동적 묶음이 무엇을 골랐는지 이것으로 안다. 폴더·빈 자리 메뉴에는 없다.
//
// 사용 예(동적 묶음 채우기):
//   const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
//   if (selected != nullptr && selected->assets.Size() == 1) { ... selected->assets[0] ... }
struct AssetContextMenuContext {
    static constexpr StringView MenuContextName = "AssetContextMenu";

    // 보기 순서다. 메뉴를 연 브라우저가 쥐며 다음 메뉴를 열기 전까지 산다. 항목 동작은 id를
    // 복사해 쥔다.
    Span<const AssetId> assets{};
    // 메뉴를 연 브라우저의 요소다. 대화상자를 여는 항목이 창과 언어를 이것으로 찾는다. 브라우저가
    // 닫히면 풀린다.
    WeakPtr<ui::Element> anchor{};
    // 메뉴를 연 셸의 에셋 브라우저 서비스다(만든 에셋을 보이거나 이름을 짓게 한다). 셸 밖이면
    // null이다. 셸이 끝날 때까지 산다.
    ShellAssetBrowsing* browsing = nullptr;
    // 메뉴를 연 브라우저 보기의 요소다. 항목 동작이 그 창 위에 대화상자를 열 때 쓴다. 동작은 약한
    // 참조를 복사해 쥔다.
    WeakPtr<ui::Element> owner{};
};

} // namespace rocks::editor
