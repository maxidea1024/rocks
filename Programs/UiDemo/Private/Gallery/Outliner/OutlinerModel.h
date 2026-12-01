#pragma once

#include "OutlinerActorCounts.h"
#include "OutlinerItem.h"
#include "OutlinerSortColumn.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>

namespace rocks::ui::gallery {

// 부모가 없다는 표지다(World의 부모, 찾지 못한 항목).
inline constexpr uint32 OutlinerNoItem = NumericLimits<uint32>::Max();

// 견본 Outliner의 장면 모델이다(Docs/Design/UiToolkit 26.11절). 항목은 고정 id로 찾고, 트리는
// 거르기에 든 자식만 정렬 규칙(폴더 먼저, 그다음 이름·형식 — 대소문자 무시)으로 내준다. 이름
// 검사·폴더 만들기·지우기·숨김은 UE SSceneOutliner·FActorFolders 규칙을 따른다.
//
// 사용 예:
//   OutlinerModel model(allocator);
//   (void)model.Seed();
//   for (uint32 i = 0; i < model.ChildCount(model.WorldId()); ++i) { ... model.ChildAt(...) ... }
class OutlinerModel final {
public:
    explicit OutlinerModel(Allocator& allocator) noexcept;

    // 견본 장면을 채운다(비어 있을 때만 — 아니면 AlreadyExists). 할당 실패는 그 오류다.
    Result<void> Seed() noexcept;

    uint32 WorldId() const noexcept;
    // 모든 항목이다(거르기와 무관 — 넣은 순서).
    Span<const OutlinerItem> Items() const noexcept;
    const OutlinerItem* Find(uint32 id) const noexcept;
    uint32 ParentOf(uint32 id) const noexcept;
    // 거르기에 든 자식 수와 정렬한 index번째 자식이다(없으면 OutlinerNoItem).
    uint32 ChildCount(uint32 parent) const noexcept;
    uint32 ChildAt(uint32 parent, uint32 index) const noexcept;
    // 거르기와 무관하게 아래(자손)에 액터가 있는지다(없으면 눈이 없다 — D10).
    bool HasActorsBelow(uint32 id) const noexcept;
    // 액터는 자기 숨김, 폴더·World는 아래 액터가 모두 숨었는지다(아래 액터가 없으면 거짓).
    bool IsHidden(uint32 id) const noexcept;
    // 액터면 그것, 폴더·World면 아래 모든 액터를 숨기거나 보인다.
    void SetHidden(uint32 id, bool hidden) noexcept;

    // 이름 검사 오류 문구다(UE ValidateFolderName·ValidateActorName — 앞뒤 공백을 자른 name).
    // 통과하면 빈 문자열이다.
    StringView ValidateName(uint32 id, StringView name) const noexcept;
    // 검사를 통과한 이름(앞뒤 공백을 자른다)으로 바꾼다. 검사 실패·없는 id는 InvalidArgument다.
    Result<void> Rename(uint32 id, StringView name) noexcept;
    // parent(폴더·World) 아래에 "NewFolderN" 폴더를 만들고 그 id다. parent가 액터면
    // InvalidArgument.
    Result<uint32> AddFolder(uint32 parent) noexcept;
    // 항목을 지운다(World는 InvalidArgument). 폴더를 지우면 아래 항목은 그 부모로 올라간다.
    Result<void> Remove(uint32 id) noexcept;

    // 이름 부분 일치(대소문자 무시) 거르기다. 맞는 항목과 그 조상이 든다. 빈 query는 거르지 않는다.
    Result<void> SetFilter(StringView query) noexcept;
    bool IsFiltering() const noexcept;
    // 정렬이다. enabled가 거짓이면 넣은 순서다.
    void SetSort(bool enabled, OutlinerSortColumn column, bool ascending) noexcept;
    bool IsSorted() const noexcept;
    OutlinerSortColumn SortColumn() const noexcept;
    bool IsAscending() const noexcept;

    OutlinerActorCounts CountActors() const noexcept;

private:
    OutlinerItem* FindMutable(uint32 id) noexcept;
    usize IndexOf(uint32 id) const noexcept;
    bool IsBelow(uint32 id, uint32 ancestor) const noexcept;
    bool Precedes(const OutlinerItem& a, const OutlinerItem& b) const noexcept;
    Result<uint32> Add(uint32 parent, OutlinerItemKind kind, const OutlinerActorClass& type,
                       StringView label) noexcept;
    void ApplyFilter() noexcept;

    Allocator& allocator_;
    Array<OutlinerItem> items_;
    String query_;
    uint32 nextId_ = 0;
    uint32 nextOrder_ = 0;
    bool sorted_ = true;
    OutlinerSortColumn sortColumn_ = OutlinerSortColumn::Label;
    bool ascending_ = true;
};

} // namespace rocks::ui::gallery
