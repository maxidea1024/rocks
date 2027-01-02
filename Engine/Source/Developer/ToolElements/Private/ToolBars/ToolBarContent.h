#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ToolBarStyle.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

// 툴바 버튼 내용(아이콘 + 글자)이다(Docs/Design/UiToolkit 32.4절 — UE SToolBarButtonBlock
// BuildMultiBlockWidget). Normal은 아이콘 아래 가운데 글자(세로), Slim은 아이콘 옆 글자(가로, 글자
// 여백 labelPadding 왼쪽). 아이콘 여백은 글자가 보이면 iconPaddingWithVisibleLabel(없으면
// iconPadding), 아니면 iconPadding이다. icon이 비면 아이콘 칸을 두지 않는다. 글자가 비거나
// showLabel이 거짓이면 글자를 접는다.
struct ToolBarContentArgs {
    ToolBarKind kind = ToolBarKind::Normal;
    VectorImageKey icon{};
    // 아이콘 위 겹침 그림과 색이다(비면 없음 — Docs/Design/RocksStrata 44.4.1 5).
    VectorImageKey overlayIcon{};
    ColorRef overlayColor{ColorSource::Foreground};
    // 칸 글자다(묶인 레이블 — 비면 접는다).
    Text label{};
    bool showLabel = true;
    // 글자 여백을 버린다(아이콘이 다른 요소에 있는 분할 콤보 — UE SToolBarComboButtonBlock).
    bool bareLabel = false;
    // 아이콘 크기 덮어쓰기다(넘침 버튼 펼침 아이콘 16 — 비우면 스타일 iconSize).
    Optional<float> iconSize{};
    // 만든 칸 글자를 받을 자리다(글을 나중에 바꾸는 단추 — 필요 없으면 null).
    SharedPtr<TextLabel>* madeLabel = nullptr;
    // 만든 아이콘 칸을 받을 자리다(아이콘을 나중에 바꾸는 단추 — 필요 없으면 null, 아이콘이 없으면
    // 그대로 둔다).
    SharedPtr<Frame>* madeIcon = nullptr;
    // 겹침 칸을 받을 자리다(겹침 그림을 나중에 바꾸는 단추 — 주면 overlayIcon이 비어도 칸을
    // 만든다).
    SharedPtr<Frame>* madeOverlay = nullptr;
};

Result<SharedPtr<Element>> MakeToolBarContent(Allocator& allocator,
                                              const SharedPtr<TextShaper>& shaper,
                                              const ToolBarStyle& style,
                                              const ToolBarContentArgs& args) noexcept;

// 글자 보이기 규칙이다(UE 178–191·254–276행): 덮어쓰기가 있으면 그것, 스타일 showLabels가 거짓이면
// 숨김, 그 밖에는 보임. 빈 글자는 늘 숨김.
bool ResolveToolBarLabelVisibility(Optional<bool> override, const ToolBarStyle& style,
                                   const Text& label) noexcept;

} // namespace rocks::ui
