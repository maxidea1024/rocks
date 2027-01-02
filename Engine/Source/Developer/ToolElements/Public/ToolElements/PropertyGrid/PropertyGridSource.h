#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSection.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class MenuBuilder;

// 디테일 격자의 원본이다(Docs/Design/UiToolkit 35.2절 — 호출자가 구현: Inspector는 리플렉션, 설정
// 화면은 CVar, 갤러리는 견본 자료). 격자는 값을 모른다 — 값 바꿈·커밋은 원본이 만든 값 부품의
// 콜백이 원본으로 바로 간다. 원본은 격자보다 오래 살아야 하고, 항목이 바뀌면
// PropertyGrid::Refresh를 부른다. 키는 뷰 안에서 유일하다(중복이면 Refresh가 InvalidArgument와
// Error 로그).
//
// 사용 예:
//   class MySettings final : public PropertyGridSource {
//       uint32 RootCount() const noexcept override { return 1; }            // 범주 하나
//       uint64 RootKey(uint32) const noexcept override { return CategoryKey; }
//       ...
//       Result<SharedPtr<Element>> MakeValueElement(const PropertyGridItem& item,
//                                                   Allocator& allocator) noexcept override;
//   };
class ROCKS_TOOLELEMENTS_API PropertyGridSource {
public:
    virtual ~PropertyGridSource() noexcept = default;

    // 계층이다: 루트는 범주(또는 범주 없는 항목), 그 아래 묶음·속성·배열 머리, 배열 머리 아래
    // 원소다. 범주는 루트에만, 원소는 배열 머리 아래에만 온다(어기면 Refresh가 InvalidArgument와
    // Error 로그).
    virtual uint32 RootCount() const noexcept = 0;
    virtual uint64 RootKey(uint32 index) const noexcept = 0;
    virtual uint32 ChildCount(uint64 parent) const noexcept;
    virtual uint64 ChildKey(uint64 parent, uint32 index) const noexcept;
    // key의 서술을 out에 채운다. 없는 키면 거짓이다.
    virtual bool Describe(uint64 key, PropertyGridItem& out) const noexcept = 0;

    // 공장(행이 가상화로 다시 쓰일 때마다 다시 만든다 — UE OnGenerateRow): 값 칸(필수), 이름
    // 칸(선택 — 빈 SharedPtr이면 기본 이름 칸), 한 행 전체(선택 — 있으면 이름·값 대신, UE
    // WholeRowContent). 실패는 그 오류다(행 묶기가 실패한다).
    virtual Result<SharedPtr<Element>> MakeValueElement(const PropertyGridItem& item,
                                                        Allocator& allocator) noexcept = 0;
    virtual Result<SharedPtr<Element>> MakeNameElement(const PropertyGridItem& item,
                                                       Allocator& allocator) noexcept;
    virtual Result<SharedPtr<Element>> MakeWholeRowElement(const PropertyGridItem& item,
                                                           Allocator& allocator) noexcept;
    // 이름 뒤 확장이다(선택 — 이름 칸 안 이름 오른쪽, 여백 4: UE NameContent의 추가 칸, 예 변환
    // 배율 잠금). 격자는 값 칸을 먼저 만들고 이 함수를 부르므로 값 부품이 만든 요소를 돌려줘도
    // 된다(그 요소는 같은 행이 함께 놓는다 — 값 부품보다 오래 쓰지 않는다).
    virtual Result<SharedPtr<Element>> MakeNameExtension(const PropertyGridItem& item,
                                                         Allocator& allocator) noexcept;
    // 범주 행 머리 내용이다(선택 — UE IDetailCategoryBuilder::HeaderContent): 화살표 뒤 폭을 이름과
    // 반씩 나눠 쓴다(UE SDetailCategoryTableRow — 두 칸 모두 FillWidth(1)). 범주 행을 묶을 때마다
    // 부른다. 빈 SharedPtr이면 이름이 폭 전체를 쓴다. 내용이 누름을 받지 않으면 누름은 행으로 가
    // 펼침을 바꾼다.
    virtual Result<SharedPtr<Element>> MakeCategoryHeader(const PropertyGridItem& item,
                                                          Allocator& allocator) noexcept;

    // 행 동작 알림이다(기본은 아무것도 안 한다).
    virtual void OnResetToDefault(uint64 key) noexcept;
    virtual void OnEditConditionChanged(uint64 key, bool enabled) noexcept;
    virtual void OnArrayAdd(uint64 key) noexcept;
    virtual void OnArrayClear(uint64 key) noexcept;
    virtual void OnArrayInsert(uint64 key) noexcept;
    virtual void OnArrayDelete(uint64 key) noexcept;
    virtual void OnArrayDuplicate(uint64 key) noexcept;
    virtual bool CanArrayDuplicate(uint64 key) const noexcept;
    // 원소 메뉴 Insert를 켤지다(기본 참 — 원소 수 한도가 있는 원본이 거짓으로 둔다).
    virtual bool CanArrayInsert(uint64 key) const noexcept;
    // 복사·붙여넣기(행 메뉴·Shift+오른쪽/왼쪽 누름 — 범주 메뉴의 범주 복사·붙여넣기 포함)다. 기본은
    // 둘 다 거짓이다 — 구현한 원본만 켠다(아무것도 하지 않는 항목을 켜 두지 않는다). CanPaste가
    // 참이어도 읽기 전용·비활성·편집 조건 끔 행은 격자가 끈다.
    virtual void OnCopy(uint64 key) noexcept;
    virtual void OnPaste(uint64 key) noexcept;
    virtual bool CanCopy(uint64 key) const noexcept;
    virtual bool CanPaste(uint64 key) const noexcept;
    virtual void OnCopyCategory(uint64 key) noexcept;
    virtual void OnPasteCategory(uint64 key) noexcept;
    // 키보드 초점이 key 행(이름·값 칸·단추)을 떠났다. 행 안에서 옮긴 초점은 알리지 않고, 글 칸의
    // 초점 잃음 확정이 먼저 온다. 초점을 가진 동안 덮지 않은 값 칸을 다시 보이는 자리다. 이 안에서
    // 행을 다시 짓거나 초점을 옮기지 않는다(다음 프레임으로 미룬다).
    virtual void OnRowFocusLeft(uint64 key) noexcept;
    // 행 메뉴의 Edit 묶음 끝에 더할 항목이다.
    virtual void CustomMenuItems(uint64 key, MenuBuilder& menu) noexcept;
    // 사용자가 펼침을 바꿨다(저장용 — 범주·속성은 PropertyGrid::MakePersistKey(item, false), 고급은
    // 범주 항목과 advanced = 참). 펼침 화살표·범주 누름·키보드·모두 펼치기/접기·HighlightItem이
    // 모두 온다. 검색 중(검색이 펼친 것)과 검색 끝 복원은 오지 않는다.
    virtual void OnExpansionChanged(const PropertyGridItem& item, bool advanced,
                                    bool expanded) noexcept;
    // 처음 보일 때의 펼침이다(저장값이 있으면 그것, 없으면 defaultExpanded — UE GConfig 기본값과
    // 같다). defaultExpanded는 격자가 정한다: 범주는 펼침이되 고급 항목만 가진 범주는 접힘(UE
    // DetailCategoryBuilderImpl.cpp 1080행), 속성·묶음·고급은 접힘. 기본 구현은 defaultExpanded다.
    virtual bool InitialExpansion(const PropertyGridItem& item, bool advanced,
                                  bool defaultExpanded) const noexcept;

    // 구획이다(35.24절 — 기본은 없음). OffersSections가 참인 원본만 보기 메뉴에 Show Sections가
    // 있다. ListSections는 지금 계층에 있는 구획을 단추 차례대로 out에 더한다(격자가 Refresh마다
    // 부른다). IsInSection은 범주 루트 categoryKey가 그 구획에 드는지다.
    virtual bool OffersSections() const noexcept;
    virtual Result<void> ListSections(Array<PropertyGridSection>& out) noexcept;
    virtual bool IsInSection(uint64 categoryKey, StringView section) const noexcept;
    // 기억한 고름을 out에 더한다(비면 All). 사용자가 고름을 바꾸면 OnSectionsSelected가 온다.
    virtual Result<void> SelectedSections(Array<String>& out) const noexcept;
    virtual void OnSectionsSelected(Span<const String> sections) noexcept;
};

} // namespace rocks::ui
