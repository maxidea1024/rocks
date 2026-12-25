#pragma once

#include "OutlinerPickerEntry.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {
class ListView;
class SearchBox;
class TextShaper;
class UiTimer;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

class OutlinerPickerSource;

// Outliner 하위 메뉴에 담는 선택기의 바탕이다(Docs/Design/RocksStrata 36.3절 19·46.5절 — UE
// SceneOutlinerModule의 Actor·폴더 선택기): [검색 상자] / [목록(아이콘 + 이름)]. 파생이 검색 글에
// 맞는 줄을 모으고(Collect) 고른 줄을 처리한다(OnPicked). Attach To는 OutlinerActorPicker, Move
// To는 OutlinerFolderPicker다. 메뉴 위젯 항목(MenuBuilder::AddWidget)으로 담는다.
//
// - 화면 트리에 붙으면 다음 프레임에 검색 상자에 초점을 준다(UE bFocusSearchBoxWhenOpened — 한
//   번).
// - 줄을 누르거나 목록에서 고르고 Enter면 OnPicked다(닫기·명령은 쓰는 쪽 몫). 글이 있는 검색
//   상자의 Enter는 맞는 줄이 하나뿐일 때 그것이다(UE FActorPickingMode).
// - 높이는 400을 넘지 않고(UE MaxHeight(400) — 넘으면 목록이 굴린다), 너비는 내용에 맞추되 처음
//   400에서 줄지 않는다(UE SOnlyExpandsBox).
//
// 수명: shaper는 이 객체보다 오래 산다(Outliner 본체가 쥔 것). UI 스레드 전용이다.
class OutlinerPicker : public ui::Element {
    ROCKS_UI_ELEMENT(OutlinerPicker, ui::Element)

public:
    // 높이 상한·처음 너비다(UE MaxHeight(400)·SOnlyExpandsBox 400).
    static constexpr float MaxHeight = 400.0f;
    static constexpr float MinWidth = 400.0f;

    ~OutlinerPicker() noexcept override;

    // 검색 글을 바꾸고 줄을 다시 모은다(검색 상자 글과 같은 길).
    void SetSearch(StringView text) noexcept;
    // 검색 상자 확정이다(Enter이고 글이 있고 줄이 하나면 고른다).
    void CommitSearch(StringView text, ui::TextCommitReason reason) noexcept;
    // 지금 줄들이다(목록 차례).
    Span<const OutlinerPickerEntry> Entries() const noexcept {
        return entries_.View();
    }

    // 목록에서 고른 줄로 OnPicked를 부른다(고른 것이 없으면 거짓 — Enter와 같다).
    bool PickSelected() noexcept;
    // 걸린 초점 주기를 지금 한다(self-check — 프레임 타이머를 기다리지 않는다). 걸린 것이 없으면
    // 아무것도 하지 않는다.
    void RunPendingFocus() noexcept;
    bool IsFocusPending() const noexcept {
        return !focusDone_;
    }

    ui::SearchBox* Search() const noexcept;
    ui::ListView* List() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 목록 키(줄 차례 + 1)와 차례 사이 변환이다(키 0은 빈 키 — 차례 IndexNone).
    static uint64 KeyOfIndex(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static usize IndexOfKey(uint64 key) noexcept {
        return key == 0 ? IndexNone : static_cast<usize>(key - 1);
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // name은 로그에 쓸 선택기 이름이다(정적 글 — "Attach To").
    OutlinerPicker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                   StringView name) noexcept;

    // 부품을 만들고 첫 줄을 모은다(파생이 자기 값을 둔 뒤 부른다). 오류: 두 번 부르면
    // AlreadyExists, 빈 shaper InvalidArgument, 할당 실패, 부품 오류(줄 모으기 실패는 Warning과 빈
    // 목록).
    Result<void> InitializePicker() noexcept;

    // search에 맞는 줄을 out 뒤에 더한다(검색 글이 바뀔 때마다 부른다). 실패하면 목록이 빈다.
    virtual Result<void> Collect(StringView search, Array<OutlinerPickerEntry>& out) noexcept = 0;
    // 마지막 Collect의 index번째 줄을 골랐다. 메뉴를 닫아 이 선택기를 떼어도 된다.
    virtual void OnPicked(usize index) noexcept = 0;

    Allocator& PickerAllocator() const noexcept {
        return allocator_;
    }

    void OnUiHostServicesChanged() noexcept override;

private:
    Result<void> BuildParts() noexcept;
    // 지금 검색 글로 줄을 다시 모으고 목록을 채운다(실패는 Warning과 빈 목록).
    void Refresh() noexcept;
    // 초점 주기를 다음 프레임 타이머로 건다(붙지 않았으면 다음 배치에서 다시 한다).
    void StartFocusTimer() noexcept;
    void Pick(usize index) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    StringView name_;
    String search_;
    Array<OutlinerPickerEntry> entries_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<OutlinerPickerSource> source_;
    SharedPtr<ui::ListView> view_;
    SharedPtr<ui::UiTimer> focusTimer_;
    // 지금까지 잰 가장 넓은 너비다(줄지 않는다 — UE SOnlyExpandsBox. 측정은 const라 mutable).
    mutable float expandedWidth_ = MinWidth;
    bool focusDone_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
