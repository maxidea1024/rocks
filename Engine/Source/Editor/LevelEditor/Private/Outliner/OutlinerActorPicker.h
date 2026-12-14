#pragma once

#include "OutlinerAttachCandidate.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks {
class TypeRegistry;
} // namespace rocks

namespace rocks::ui {
class ListView;
class SearchBox;
class TextShaper;
class UiTimer;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

class EditorLevelSession;
class OutlinerActorPickerSource;
class PlacementCatalog;

// Attach To 하위 메뉴의 Actor 선택기다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 19
// — UE SceneOutlinerModule::CreateActorPicker, LevelEditorContextMenu.cpp FillActorMenu): [검색
// 상자] / [후보 목록(클래스 아이콘 + 보이는 이름)]. 후보는 OutlinerActions::AttachCandidates(열린
// 레벨, 고른 Actor, 검색 글)다. 메뉴 위젯 항목(MenuBuilder::AddWidget)으로 담는다.
//
// - 화면 트리에 붙으면 다음 프레임에 검색 상자에 초점을 준다(UE bFocusSearchBoxWhenOpened — 한
//   번).
// - 후보를 누르거나 목록에서 고르고 Enter면 onPicked(그 Actor)다(닫기·부착은 쓰는 쪽 몫). 글이 있는
//   검색 상자의 Enter는 맞는 후보가 하나뿐일 때 그것이다(UE FActorPickingMode).
// - 높이는 400을 넘지 않고(UE MaxHeight(400) — 넘으면 목록이 굴린다), 너비는 내용에 맞추되 처음
//   400에서 줄지 않는다(UE SOnlyExpandsBox).
//
// 사용 예(Outliner 문맥 메뉴):
//   auto picker = SharedPtr<OutlinerActorPicker>::TryMake(allocator, allocator, session, types,
//                                                          shaper);
//   if (picker && picker.Value()->Initialize(selected, Move(onPicked))) {
//       menu.AddWidget(Text(), picker.Value());
//   }
//
// 수명: session·types·shaper는 이 객체보다 오래 산다(Outliner 본체가 쥔 것). UI 스레드 전용이다.
class OutlinerActorPicker final : public ui::Element {
    ROCKS_UI_ELEMENT(OutlinerActorPicker, ui::Element)

public:
    // 높이 상한·처음 너비다(UE MaxHeight(400)·SOnlyExpandsBox 400).
    static constexpr float MaxHeight = 400.0f;
    static constexpr float MinWidth = 400.0f;

    // types가 null이면 모든 행이 Actor 아이콘이다(Initialize가 Warning).
    OutlinerActorPicker(Allocator& allocator, EditorLevelSession& session, TypeRegistry* types,
                        SharedPtr<ui::TextShaper> shaper) noexcept;
    ~OutlinerActorPicker() noexcept override;

    // 부품을 만들고 selected(복사한다)로 첫 후보를 모은다. 오류: 두 번 부르면 AlreadyExists, 빈
    // shaper·빈 selected·묶이지 않은 onPicked InvalidArgument, 할당 실패, 부품 오류(후보 모으기
    // 실패는 Warning과 빈 목록).
    Result<void> Initialize(Span<const ObjectHandle> selected,
                            Delegate<void(ObjectHandle)>&& onPicked) noexcept;

    // 검색 글을 바꾸고 후보를 다시 모은다(검색 상자 글과 같은 길).
    void SetSearch(StringView text) noexcept;
    // 검색 상자 확정이다(Enter이고 글이 있고 후보가 하나면 고른다).
    void CommitSearch(StringView text, ui::TextCommitReason reason) noexcept;
    // 지금 후보다(목록 차례).
    Span<const OutlinerAttachCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

    // 후보 index의 클래스 아이콘이다(범위 밖이면 빈 키).
    ui::VectorImageKey IconAt(usize index) const noexcept;
    // 목록에서 고른 후보로 onPicked를 부른다(고른 것이 없으면 거짓 — Enter와 같다).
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

    // 목록 키(후보 차례 + 1)와 차례 사이 변환이다(키 0은 빈 키 — 차례 IndexNone).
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
    void OnUiHostServicesChanged() noexcept override;

private:
    Result<void> BuildParts() noexcept;
    // 지금 검색 글로 후보와 아이콘을 다시 모으고 목록을 채운다(실패는 Warning과 빈 목록).
    void Refresh() noexcept;
    // candidates_ 차례로 아이콘을 icons_에 더한다(catalog가 null이면 Actor 아이콘). 할당 실패면
    // 거짓.
    bool CollectIcons(PlacementCatalog* catalog) noexcept;
    // 초점 주기를 다음 프레임 타이머로 건다(붙지 않았으면 다음 배치에서 다시 한다).
    void StartFocusTimer() noexcept;
    void Pick(usize index) noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    TypeRegistry* types_;
    SharedPtr<ui::TextShaper> shaper_;
    Array<ObjectHandle> selected_;
    Delegate<void(ObjectHandle)> onPicked_{};
    String search_;
    Array<OutlinerAttachCandidate> candidates_;
    // candidates_와 같은 차례의 클래스 아이콘이다.
    Array<ui::VectorImageKey> icons_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> searchBox_;
    SharedPtr<OutlinerActorPickerSource> source_;
    SharedPtr<ui::ListView> view_;
    SharedPtr<ui::UiTimer> focusTimer_;
    // 지금까지 잰 가장 넓은 너비다(줄지 않는다 — UE SOnlyExpandsBox. 측정은 const라 mutable).
    mutable float expandedWidth_ = MinWidth;
    bool focusDone_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
