#pragma once

#include "OutlinerModel.h"

#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {
class HeaderRow;
class SearchBox;
class TextLabel;
class TextShaper;
class TreeView;
class UiTimer;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class EditorLevelSession;
class OutlinerRow;
class OutlinerRowSource;
struct PanelSelfCheckContext;

// 열 머리의 열 번호다(STD63 — Item Label, Type. 보이기 눈은 viewport 뒤).
inline constexpr usize OutlinerLabelColumn = 0;
inline constexpr usize OutlinerTypeColumn = 1;

// Outliner 본체다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD63·STD64 — 견본 OutlinerView
// 이전, UE SSceneOutliner Actor 보기). 위 줄(검색 상자), 열 머리(Item Label·Type), 트리, 바닥
// 줄(Actor 수·고른 수)을 세로로 두고, 열린 레벨이 없으면 안내 글 "No level is open"만 보인다. 레벨
// 세션 관찰(레벨 바뀜)과 레벨 문서 revision 관찰에서 다시 만들기를 한 번 미뤄 다음 프레임
// 타이머에서 모델을 다시 만든다(같은 프레임 여러 변경을 합친다 — 화면 트리에 붙지 않았으면 바로
// 한다). 키가 안정이라 펼침·선택·스크롤은 트리가 이어 간다.
//
// 수명: session은 이 본체보다 오래 산다(셸이 독 영역보다 먼저 만든다 — PanelContext::levels).
// 소멸자가 구독을 푼다. UI 스레드 전용이다.
class OutlinerView final : public ui::Element,
                           private EditorLevelSessionListener,
                           private DocumentListener {
    ROCKS_UI_ELEMENT(OutlinerView, ui::Element)

public:
    OutlinerView(Allocator& allocator, EditorLevelSession& session,
                 SharedPtr<ui::TextShaper> shaper) noexcept;
    ~OutlinerView() noexcept override;

    // 부품을 만들고 세션·문서를 구독한 뒤 첫 모델을 만든다. 오류: 할당 실패, 빈 shaper
    // InvalidArgument, 두 번 부르면 AlreadyExists(모델 만들기 실패는 Warning — 빈 트리로 남고 다음
    // 변경에 다시 한다).
    Result<void> Initialize() noexcept;

    // 셸 self-test 검사다(24.5절 세부 7). 실패한 검사마다 Error 로그다. 레벨이 없으면 안내 글만
    // 보이는지, 있으면 모델 뿌리가 모두 트리에 있는지·바닥 줄 수가 맞는지 본다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    const OutlinerModel& Model() const noexcept {
        return model_;
    }

    ui::TreeView* Tree() const noexcept;
    ui::HeaderRow* Header() const noexcept;
    ui::SearchBox* Search() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 지금 바닥 줄의 수다(self-test — 거르기에 든 Actor·고른 수).
    OutlinerActorCounts FooterCounts() const noexcept {
        return footerCounts_;
    }

    uint32 FooterSelected() const noexcept {
        return footerSelected_;
    }

    // 미룬 다시 만들기를 지금 한다(self-test·시험 — 없으면 아무것도 하지 않는다).
    void FlushRebuild() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnLevelChanged(EditorLevelSession& session) noexcept override;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    Result<void> BuildTopBar() noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildTree() noexcept;
    // 지금 레벨 문서를 구독한다(앞 문서는 이미 닫혔다 — 풀지 않고 잊는다).
    void WatchDocument() noexcept;
    void ScheduleRebuild(bool levelChanged) noexcept;
    void Rebuild() noexcept;
    void ApplyFilter(StringView query) noexcept;
    void ApplySort(usize column, ui::ColumnSortMode mode) noexcept;
    void UpdateFooter() noexcept;
    void ShowLevel(bool open) noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    SharedPtr<ui::TextShaper> shaper_;
    OutlinerModel model_;
    SharedPtr<OutlinerRowSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::TextLabel> footer_;
    SharedPtr<ui::TextLabel> empty_;
    // 구독 중인 레벨 문서다(레벨이 없으면 null).
    EditDocument* document_ = nullptr;
    // 거르기 전 펼침 상태다(검색을 지우면 되돌린다).
    Array<uint64> expandedBeforeFilter_;
    // 미룬 다시 만들기 프레임 타이머다(할 일이 없으면 놓는다).
    SharedPtr<ui::UiTimer> rebuildTimer_;
    OutlinerActorCounts footerCounts_{};
    uint32 footerSelected_ = 0;
    bool rebuildPending_ = false;
    // 미룬 다시 만들기에 레벨 바뀜이 들었는지다(그러면 모두 펼친다 — UE 처음 펼침).
    bool levelChangedPending_ = false;
    bool listening_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
