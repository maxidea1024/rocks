#pragma once

#include <EditorFramework/DragDrop/EditorDropHint.h>

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class InlineEditableText;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserRowHost;

// 폴더 트리 행 높이다(트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다 — UE SPathView 22).
inline constexpr float AssetBrowserFolderRowHeight = 22.0f;

// 폴더 트리 행이다(Docs/Design/RocksStrata 22.5절 ST8a4 1 — 견본 BrowserFolderRow, UE SPathView
// 폴더 행): 들여쓰기 + 펼침 화살표(단추 — 누름이 선택으로 가지 않는다) + 폴더 아이콘 + 이름.
// 가상 뿌리 All은 "All"이다. 끌어 옮기기의 놓을 곳이다(22.5절 ST8a5c 2 — All은 거부). 이름은
// InlineEditableText다(평소 읽기 전용·누름 통과 — F2·메뉴 Rename·New Folder 임시 항목이
// BeginEditing으로 그 행만 편집 상태로 둔다, 36장 36.3절 1). 본체는 AssetBrowserRowHost다 — Asset
// Browser 보기와 경로 선택기(38장 세부 5 — 이름 편집·끌어 놓기 없음)가 같은 행을 쓴다.
class AssetBrowserFolderRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserFolderRow, ui::Element)

public:
    AssetBrowserFolderRow(Allocator& allocator, AssetBrowserRowHost& view) noexcept;
    ~AssetBrowserFolderRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item(폴더 viewKey 또는 All 키)을 보인다. 오류: Initialize 전·모르는 키 NotReady, 셰이핑
    // 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    uint64 Key() const noexcept;
    // 이름 편집을 연다(user의 초점 — 끝나면 다시 읽기 전용).
    void BeginEditing(uint32 user) noexcept;
    ui::InlineEditableText* NameEditor() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

    // 놓을 곳이다(22.5절 ST8a5c 2 — 판정은 본체, 표시는 hint_).
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    Allocator& allocator_;
    AssetBrowserRowHost& view_;
    EditorDropHint hint_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::InlineEditableText> name_;
    ui::TableItem item_{};
    bool initialized_ = false;
};

// view가 보는 폴더 행을 만들어 준비한다(트리와 Favorites 영역의 행 원본이 쓴다). 오류: 할당 실패.
Result<SharedPtr<ui::Element>> MakeAssetBrowserFolderRow(Allocator& allocator,
                                                         AssetBrowserRowHost& view) noexcept;

} // namespace rocks::editor
