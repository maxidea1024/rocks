#pragma once

#include "../Model/AssetBrowserQuery.h"
#include <EditorFramework/DragDrop/EditorDropHint.h>

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/TableRowStyle.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Frame;
class InlineEditableText;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserRowHost;
class AssetPreviewOverlay;
class AssetThumbnail;
struct AssetBrowserType;

// 에셋 목록의 행 모양이다(UE SAssetView 열 보기): 줄무늬이고, 선택한 행의 글은 밝은 선택 색 위에서
// 읽히는 어두운 색이다.
ui::TableRowStyle AssetListRowStyle() noexcept;

// 자산 보기 항목이다(Docs/Design/RocksStrata 22.5절 ST8a4 1 — 견본 BrowserAssetRow, UE
// SAssetTileItem·SAssetListItem). 타일은 [썸네일(52장 — 준비 전은 종류 그림) / 이름 / 형식], 목록은
// 열 머리 열 배치를 따라 [아이콘 + 이름 | 형식 | 경로]다. 폴더 카드는 폴더 아이콘·"Folder"·폴더
// 경로다. 이름은 InlineEditableText다(평소 읽기 전용 — 이름 바꾸기 때만 그 행을 편집 상태로, 22.5절
// ST8a5b 2). 폴더 카드는 끌어 옮기기의 놓을 곳이다(22.5절 ST8a5c 2 — 에셋 위는 처리하지 않는다).
class AssetBrowserAssetRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserAssetRow, ui::Element)

public:
    AssetBrowserAssetRow(Allocator& allocator, AssetBrowserRowHost& view,
                         AssetBrowserViewMode mode) noexcept;
    ~AssetBrowserAssetRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists, 셰이핑 오류.
    Result<void> Initialize() noexcept;
    // item(목록 부품 키)을 보인다. 오류: Initialize 전·모르는 키 NotReady, 셰이핑 오류(Warning).
    Result<void> Bind(ui::TableItem item) noexcept;
    // 썸네일 요청을 놓는다(목록이 행을 반납할 때 — 다음 Bind가 다시 요청한다).
    void ReleaseThumbnail() noexcept;
    void SetSelected(bool selected) noexcept;
    // 이 항목만 선택돼 있는지다(UE IsSelectedExclusively).
    bool IsRowSelected() const noexcept;
    uint64 Key() const noexcept;
    // 이름 편집을 시작한다(그동안만 읽기 전용을 푼다 — 끝나면 되돌린다, 22.5절 ST8a5b 2).
    void BeginEditing(uint32 user) noexcept;
    // 이름 편집 부품이다(self-test).
    ui::InlineEditableText* NameEditor() const noexcept;
    // 지금 보이는 형식 글자 레이블이다(self-test).
    ui::TextLabel* TypeLabel() const noexcept;
    // 폴더 카드인가다(self-test).
    bool ShowsFolder() const noexcept;
    // 저장 안 된 표시(왼쪽 아래 별표)를 지금 상태로 맞춘다. 바뀌었을 때만 다시 그린다.
    void RefreshUnsaved() noexcept;
    bool ShowsUnsaved() const noexcept;
    // 본체의 타일 크기에 맞춘다(크기를 바꿨을 때 — 이름 편집은 이어진다). 목록 보기면 무동작이다.
    void ApplyThumbnailSize() noexcept;
    // 이 크기의 타일이 이름과 형식을 보이는지다(가장 작은 타일은 이름을 고치는 동안만 보인다).
    bool HasVisibleCaption() const noexcept;
    // 타일 썸네일이다(목록 보기면 null — self-test).
    AssetThumbnail* Thumbnail() const noexcept {
        return thumbnail_.Get();
    }
    // 타일의 재생·정지 단추 부품이다(목록 행은 null — self-test).
    AssetPreviewOverlay* PreviewOverlay() const noexcept;
    // 지금 목록 전체에서 column 열에 필요한 폭을 잰다(화면 밖 항목도 행 없이 잰다). 오류: 모르는
    // 열 InvalidArgument, 모르는 키 NotFound, 셰이핑 오류.
    static Result<float> MeasureListColumn(AssetBrowserRowHost& view, usize column) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

    // 놓을 곳이다(22.5절 ST8a5c 2 — 판정은 본체, 표시는 hint_).
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    // 그림 부품(목록 아이콘 또는 타일 썸네일)을 만들어 넣는다.
    Result<void> MakePicture() noexcept;
    // 썸네일과 종류 그림을 지금 크기로 보인다.
    Result<void> ShowPicture(AssetId asset, ui::VectorImageKey icon, ui::ThemeSlot tint,
                             bool isFolder) noexcept;
    // 이름과 형식 글의 보임을 지금 크기에 맞춘다.
    void SyncCaption() noexcept;
    Result<void> ArrangeTile(const ui::Geometry& geometry) noexcept;
    Result<void> ArrangeFolderTag(const ui::Geometry& thumbnail) noexcept;
    Result<void> MakeFolderTag() noexcept;
    Result<void> MakeUnsavedBadge() noexcept;
    // 목록 아이콘(왼쪽 위가 at)의 왼쪽 아래에 별표를 놓는다.
    Result<void> ArrangeListBadge(const ui::Geometry& row, Vec2 at) noexcept;
    Result<void> PaintTile(ui::PaintList& list, int32 layer) const noexcept;
    // 마우스가 타일 위에 있거나 놓을 수 있는 것을 끌고 있는지다.
    bool IsLifted() const noexcept;
    // 선택·올림에 따라 타일의 글자색을 바꾸고 다시 그린다.
    void UpdateTileLook() noexcept;
    Result<void> ArrangeListRow(const ui::Geometry& geometry) noexcept;
    Result<void> ArrangeBareRow(const ui::Geometry& geometry) noexcept;

    Allocator& allocator_;
    AssetBrowserRowHost& view_;
    AssetBrowserViewMode mode_;
    EditorDropHint hint_;
    // 보기 방식에 따라 하나만 있다: 목록은 종류 그림, 타일은 썸네일이다.
    SharedPtr<ui::Frame> icon_;
    SharedPtr<AssetThumbnail> thumbnail_;
    SharedPtr<ui::InlineEditableText> label_;
    SharedPtr<ui::TextLabel> type_;
    SharedPtr<ui::TextLabel> path_;
    // 타일 썸네일 위 재생·정지 단추다(목록 행은 없다).
    SharedPtr<AssetPreviewOverlay> preview_;
    // 가장 작은 폴더 타일의 그림 위에 겹치는 이름이다(목록 행은 없다).
    SharedPtr<ui::Frame> folderTag_;
    SharedPtr<ui::TextLabel> folderTagLabel_;
    // 저장 안 된 표시다. 타일은 상태 막대 안의 별표, 목록은 별표만이다.
    SharedPtr<ui::Frame> unsaved_;
    ui::TableItem item_{};
    // 지금 항목의 에셋이다(폴더 카드는 null id).
    AssetId asset_;
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool showsFolder_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
