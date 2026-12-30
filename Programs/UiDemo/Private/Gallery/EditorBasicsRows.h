#pragma once

#include "GalleryGrid.h"

#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Controls/EditableComboBox.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Controls/InlineErrorText.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/SectionHeader.h>
#include <UiFramework/Layout/Separator.h>

// Widgets 탭의 에디터 기본 부품 행이다(Docs/Design/UiToolkit 31.8절 — UW4c): 세그먼트, 머리글,
// 링크, 구분선, 동작 버튼 여섯, 문자열·편집 콤보, 제안 상자, 오류 글자·아이콘·알림 상자, 펼침 영역.
// 화면 이름에는 UE 클래스 이름을 쓰지 않는다(16장).
namespace rocks::ui::gallery {

inline constexpr usize ActionButtonSampleCount = 6;

struct EditorBasicsSamples {
    SharedPtr<SegmentedControl> segmented;
    SharedPtr<SegmentedControl> segmentedMulti;
    SharedPtr<SectionHeader> header;
    SharedPtr<Hyperlink> hyperlink;
    SharedPtr<ActionButton> actions[ActionButtonSampleCount];
    SharedPtr<TextComboBox> textCombo;
    SharedPtr<EditableComboBox> editableCombo;
    SharedPtr<SuggestionTextBox> suggestion;
    SharedPtr<InlineErrorText> errorText;
    SharedPtr<ErrorHint> errorHint;
    SharedPtr<NoticeBox> notice;
    SharedPtr<ExpandableArea> expandable;
    // 링크 누름·이름 바꾸기·제안 확정 횟수다(self-test가 본다).
    SharedPtr<uint32> navigations;
    SharedPtr<uint32> renames;
    SharedPtr<uint32> adds;
};

void AddEditorBasicsRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status,
                         EditorBasicsSamples& samples) noexcept;

} // namespace rocks::ui::gallery
