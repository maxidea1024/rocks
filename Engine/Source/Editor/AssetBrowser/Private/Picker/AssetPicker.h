#pragma once

#include "../Model/AssetBrowserModel.h"
#include "../Views/AssetBrowserRowHost.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <UiCore/Element.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class SearchBox;
class TextLabel;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserAssetSource;
class AssetBrowserScrollPanel;
class AssetKindRegistry;
class AssetThumbnailService;
class EditorAssetSession;

// 에셋 선택기다(Docs/Design/RocksStrata 33.13절 3 — UE SAssetPicker): [검색 상자] / [타일 또는
// 목록] / [항목 수]. 폴더 카드·경로 트리 없이 모든 마운트의 에셋을 허용 타입(부모 사슬)과 더
// 거르기로 걸러 이름 순으로 보인다. 행은 Asset Browser 행(AssetBrowserAssetRow)이고 이름 편집은
// 없다. 설정이 허락하면 밖으로 끈다(AssetPickerConfig::allowDragging). 누르면 고름(onSelected), 두
// 번 누르기·Enter면 확정(onConfirmed)이다. 셸 선택기 공장(ShellAssetBrowsing::MakeAssetPicker)이
// 만들고, 메뉴·대화상자가 담는다.
//
// 색인 Revision이 바뀌면 배치 때 모델을 다시 만든다(고름은 유지 — 사라진 에셋만 빠진다).
//
// 사용 예(공장):
//   auto picker = SharedPtr<AssetPicker>::TryMake(allocator, allocator, session, types, kinds,
//                                                 shaper);
//   if (auto ready = picker.Value()->Initialize(Move(config)); !ready) { return ready; }
//
// 수명: 세션·형식 등록부·종류 등록부·셰이퍼는 이 객체보다 오래 산다. UI 스레드 전용이다.
class AssetPicker final : public ui::Element, public AssetBrowserRowHost {
    ROCKS_UI_ELEMENT(AssetPicker, ui::Element)

public:
    AssetPicker(Allocator& allocator, EditorAssetSession& session, TypeRegistry* types,
                const AssetKindRegistry* kinds, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetPicker() noexcept override;

    // 부품을 만들고 첫 목록을 모은 뒤 처음 고름을 둔다. 오류: 두 번 부르면 AlreadyExists, 빈
    // shaper InvalidArgument, 할당 실패, 부품 오류(모델 만들기 실패는 Warning과 빈 목록).
    Result<void> Initialize(AssetPickerConfig&& config) noexcept;

    // 지금 고른 에셋 id를 보기 순서로 out 끝에 붙인다. 오류: 할당 실패.
    Result<void> SelectedAssets(Array<AssetId>& out) const noexcept;
    // 지금 보이는 에셋 id다(보기 순서 — 시험).
    Span<const AssetId> ShownAssets() const noexcept {
        return shownIds_.View();
    }

    // 검색 글을 바꾼다(검색 상자 글과 같은 길 — 시험·쓰는 쪽).
    void SetSearch(StringView text) noexcept;
    // id를 고른다(Single이면 나머지를 푼다 — 보이지 않으면 NotFound).
    Result<void> SelectAsset(AssetId id) noexcept;
    // 지금 고른 것으로 확정한다(고른 것이 없으면 아무것도 하지 않는다 — Enter와 같다).
    void Confirm() noexcept;
    // 검색 칸이다(담는 쪽이 초점을 준다 — Initialize 전이면 null).
    SharedPtr<ui::Element> SearchField() const noexcept;
    // 이 코드를 담은 모듈의 수명 테이블이다(셸 공장이 준다 — 선택기가 살아 있는 동안 모듈을 내리지
    // 않는다).
    void KeepModule(ModuleLease lease) noexcept {
        lease_ = Move(lease);
    }

    // 타일이 쓰는 썸네일 서비스다(52장 — Initialize 전에 준다, null이면 종류 그림만 보인다).
    void SetThumbnails(AssetThumbnailService* thumbnails) noexcept {
        thumbnails_ = thumbnails;
    }

    // 초점을 받으면 검색 칸으로(config focusSearch — UE bFocusSearchBoxWhenOpened), 아니면
    // 목록으로 넘긴다.
    SharedPtr<ui::Element> FocusDelegate() const noexcept override;

    // 색인과 더 거르기를 지금 다시 본다(AssetPickerConfig::refresh). 고름은 유지한다.
    void RefreshList() noexcept;
    // key의 행을 끌기 시작한 응답이다. 고른 행이면 고른 것을 모두, 아니면 그것만 싣는다.
    ui::PointerReply BeginAssetDrag(uint64 key, const ui::PointerEvent& event) noexcept;

    // AssetBrowserRowHost다(폴더 카드·이름 편집 없음).
    const AssetBrowserModel& Model() const noexcept override {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept override {
        return shaper_;
    }

    Allocator& RowAllocator() const noexcept override {
        return allocator_;
    }

    const AssetKindRegistry* Kinds() const noexcept override {
        return kinds_;
    }

    AssetId AssetIdOf(uint64 key) const noexcept override;
    bool IsUnsaved(AssetId asset) const noexcept override;

    Span<const uint64> Shown() const noexcept override {
        return shown_.View();
    }

    AssetThumbnailService* Thumbnails() const noexcept override {
        return thumbnails_;
    }

    StringView FolderLabel(uint32 folder) const noexcept override;
    StringView FolderTypeName() const noexcept override;
    Text TypeText(const AssetBrowserType& type) const noexcept override;
    StringView TypeLabel(const AssetBrowserType& type) const noexcept override;
    ui::ListView* AssetView() const noexcept override;
    ui::HeaderRow* Header() const noexcept override;
    bool ValidateName(uint64 key, StringView name, Text& error) const noexcept override;
    void CommitRename(uint64 key, StringView name, ui::TextCommitReason reason) noexcept override;
    ui::DragOverReply DragOverFolder(uint64 key, const ui::DragEvent& event) noexcept override;
    void LeaveFolder(const ui::DragEvent& event) noexcept override;
    bool DropOnFolder(uint64 key, const ui::DragEvent& event) noexcept override;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildParts() noexcept;
    // 모델을 다시 만들고 허용 형식 칸을 구한다(실패는 Warning과 빈 목록).
    void Rebuild() noexcept;
    void RebuildIfStale() noexcept;
    // 허용 타입(부모 사슬)에 맞는 형식 칸을 cells_에 모은다.
    void CollectAllowedCells() noexcept;
    // 지금 조건으로 목록을 모으고(고름 유지) 바닥줄을 맞춘다.
    void Refresh() noexcept;
    void UpdateFooter() noexcept;
    // 고른 것을 모아 callback으로 넘긴다.
    void Notify(const AssetPickerCallback& callback) const noexcept;

    // 이 객체가 사는 동안만 있다. 밖에 준 refresh가 약하게 본다.
    struct LifetimeToken {};

    // 먼저 두어 마지막에 놓는다(부품이 모두 풀린 뒤).
    ModuleLease lease_{};
    Allocator& allocator_;
    EditorAssetSession& session_;
    TypeRegistry* types_;
    const AssetKindRegistry* kinds_;
    AssetThumbnailService* thumbnails_ = nullptr;
    // 마지막으로 다시 지을 때의 종류 등록부 Revision이다.
    uint64 kindsRevision_ = 0;
    SharedPtr<ui::TextShaper> shaper_;
    AssetBrowserModel model_;
    AssetPickerConfig config_{};
    Array<TypeId> allowed_;
    // 허용 형식 칸이다(allowed_가 비면 쓰지 않는다).
    Array<uint32> cells_;
    String search_;
    Array<uint64> shown_;
    // shown_와 같은 차례의 에셋 id다.
    Array<AssetId> shownIds_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<AssetBrowserAssetSource> source_;
    SharedPtr<ui::ListView> view_;
    SharedPtr<AssetBrowserScrollPanel> panel_;
    SharedPtr<ui::TextLabel> footer_;
    SharedPtr<LifetimeToken> token_;
    // 목록이 고름 바뀜을 알리는 동안 코드가 고르는 중인지다(onSelected를 부르지 않는다).
    bool selecting_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
