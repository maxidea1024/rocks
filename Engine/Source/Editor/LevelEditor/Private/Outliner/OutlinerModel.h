#pragma once

#include "OutlinerActorCounts.h"
#include "OutlinerItem.h"
#include "OutlinerSortColumn.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

// Outliner 모델이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD64·24.5절 세부 1 — UE
// FActorMode·FActorHierarchy). 열린 레벨의 Actor를 항목으로 모으고 OutlinerActions::ParentActor로
// 트리를 만든다. 레벨 세션 세대·문서 revision이 바뀌면 Rebuild로 통째로 다시 만든다(키는 entityGuid
// 해시라 다시 만들어도 같은 Actor는 같은 키다). 뿌리와 자식은 거르기에 든 것만 정렬 순서로 내준다:
// 정렬은 Item Label(또는 Type 다음 Label) 대소문자 무시, 같은 값은 Spawn 순번 오름이다. 거르기는
// 보일 이름 부분 일치(대소문자 무시)이고 맞는 항목의 조상도 든다(UE 텍스트 필터). 게임 스레드
// 전용이다.
//
// World 줄(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.4절 1 — UE FWorldTreeItem)은
// 항목이 아니라 마커다(HasWorldItem·WorldLabel): 트리는 그 줄 하나를 뿌리로 두고 이 모델의
// 뿌리 Actor를 그 자식으로 보인다. 거르기·정렬은 Actor에만 걸린다.
//
// 사용 예:
//   OutlinerModel model(allocator);
//   (void)model.Rebuild(*session.GetWorld(), session.Level(), "Main");
//   for (uint32 i = 0; i < model.RootCount(); ++i) {
//       const OutlinerItem& item = model.Item(model.RootAt(i));
//   }
//
// 수명: 항목 참조·번호는 다음 Rebuild·Clear까지 유효하다(거르기·정렬은 번호를 바꾸지 않는다).
class OutlinerModel final {
public:
    explicit OutlinerModel(Allocator& allocator) noexcept;

    // level에 든 파괴 대기 아닌 Actor로 다시 만든다(거르기·정렬은 유지한다). levelName은 World
    // 줄 이름이다(레벨 경로의 마지막 이름). level이 있고 성공하면 World 마커가 선다(null이면
    // 없다). 실패(할당)하면 빈 모델이 되고 그 오류다.
    Result<void> Rebuild(World& world, ObjectHandle level, StringView levelName) noexcept;
    void Clear() noexcept;

    // World 줄이 있는지(레벨이 있는 Rebuild 성공 뒤 — Clear·실패·레벨 없음이면 거짓)와 그 레벨
    // 이름이다(없으면 빈 글).
    bool HasWorldItem() const noexcept;
    StringView WorldLabel() const noexcept;

    // 모든 항목 수와 index번째 항목이다(거르기와 무관 — 번호는 Rebuild 순서).
    uint32 ItemCount() const noexcept;
    const OutlinerItem& Item(uint32 index) const noexcept;
    // key·actor 항목 번호다(없으면 OutlinerNoItem).
    uint32 FindByKey(uint64 key) const noexcept;
    uint32 FindByActor(ObjectHandle actor) const noexcept;

    // 거르기에 든 뿌리·자식 수와 정렬한 index번째 항목 번호다(범위 밖은 OutlinerNoItem). 뿌리는
    // 트리에서 World 줄의 자식이다.
    uint32 RootCount() const noexcept;
    uint32 RootAt(uint32 index) const noexcept;
    uint32 ChildCount(uint32 parent) const noexcept;
    uint32 ChildAt(uint32 parent, uint32 index) const noexcept;

    // 보일 이름 부분 일치 거르기다. 빈 query는 거르지 않는다. 오류: 할당 실패.
    Result<void> SetFilter(StringView query) noexcept;
    bool IsFiltering() const noexcept;
    StringView Filter() const noexcept;
    // 정렬이다(column 오름·내림). 오류: 할당 실패.
    Result<void> SetSort(OutlinerSortColumn column, bool ascending) noexcept;
    OutlinerSortColumn SortColumn() const noexcept;
    bool IsAscending() const noexcept;

    OutlinerActorCounts CountActors() const noexcept;

private:
    // seed에서 시작해 0·World 줄 키·이미 쓴 키를 비킨 키다.
    uint64 UniqueKey(uint64 seed) const noexcept;
    Result<void> AddActor(World& world, ObjectHandle actor) noexcept;
    bool Precedes(uint32 a, uint32 b) const noexcept;
    // item부터 부모를 따라가면 item으로 돌아오는지다.
    bool IsInCycle(uint32 item) const noexcept;
    // 거르기 마커와 뿌리·자식 목록을 지금 거르기·정렬로 다시 만든다.
    Result<void> ApplyView() noexcept;

    Allocator& allocator_;
    Array<OutlinerItem> items_;
    Array<uint32> roots_;
    HashMap<uint64, uint32> keyIndex_;
    HashMap<ObjectHandle, uint32> actorIndex_;
    String query_;
    String worldLabel_;
    OutlinerSortColumn sortColumn_ = OutlinerSortColumn::Label;
    bool ascending_ = true;
    bool hasWorld_ = false;
};

} // namespace rocks::editor
