#pragma once

#include "OutlinerActorCounts.h"
#include "OutlinerItem.h"
#include "OutlinerSortColumn.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/WorldEditing/ActorFolderTree.h>
#include <Localization/Loc.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

// 레벨 스크립트 항목의 보이는 이름이다(Docs/Design/LevelScript 11.10절). 모델은 만들 때의 화면
// 언어로 풀어 담고(거르기), 행은 이 글을 그대로 보인다.
inline constexpr TextLiteral OutlinerLevelScriptLabelText =
    Loc("Outliner.LevelScript.Label", "Level Script");

// Outliner 모델이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD64·24.5절 세부 1 — UE
// FActorMode·FActorHierarchy). 열린 레벨의 Actor를 항목으로 모으고 OutlinerActions::ParentActor로
// 트리를 만든다. 레벨 세션 세대·문서 revision이 바뀌면 Rebuild로 통째로 다시 만든다(키는 entityGuid
// 해시라 다시 만들어도 같은 Actor는 같은 키다). 뿌리와 자식은 거르기에 든 것만 정렬 순서로 내준다:
// 정렬은 Item Label(또는 Type 다음 Label) 이름 순(CompareNamesNaturally — 대소문자 무시, 숫자는
// 값), 같은 값은 Spawn 순번 오름이다. 거르기는 보일 이름 부분 일치(대소문자 무시)이고 맞는 항목의
// 조상도 든다(UE 텍스트 필터). 게임 스레드 전용이다.
//
// Actor 폴더(46.5절 — UE FActorFolderTreeItem)도 항목이다. 폴더는 정렬 방향과 무관하게 Actor보다
// 먼저이고 그 안에서 지금 열을 따른다. 부착 부모가 없는 Actor는 자기 폴더의 자식이다(없는 폴더면
// 뿌리). 이름이 맞는 폴더는 안의 것을 끌고 오지 않는다(UE와 같다).
//
// 레벨 스크립트(Docs/Design/LevelScript 11.10절)는 있을 때만 뿌리 항목 하나다. 정렬과 관계없이 맨
// 앞이고 Actor 수·폴더·보임 계산에 들지 않는다. IsActor가 거짓이라 Actor 명령의 대상이 되지 않는다.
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
    // 없다). 도는 게임의 World면 모든 Level의 Actor를 담고(OutlinerActions::ShowsAllLevels), 그때
    // editWorld를 주면 그 World에 짝(같은 Entity Guid)이 없는 Actor에 gameOnly를 세운다. 실패
    // (할당)하면 빈 모델이 되고 그 오류다.
    Result<void> Rebuild(World& world, ObjectHandle level, StringView levelName,
                         const World* editWorld = nullptr) noexcept;
    void Clear() noexcept;

    // World 줄이 있는지(레벨이 있는 Rebuild 성공 뒤 — Clear·실패·레벨 없음이면 거짓)와 그 레벨
    // 이름이다(없으면 빈 글).
    bool HasWorldItem() const noexcept;
    StringView WorldLabel() const noexcept;

    // 폴더를 포함한 모든 항목 수와 index번째 항목이다(거르기와 무관 — 번호는 Rebuild 순서).
    uint32 ItemCount() const noexcept;
    const OutlinerItem& Item(uint32 index) const noexcept;
    // key·actor 항목 번호다(없으면 OutlinerNoItem). actor는 레벨 스크립트도 찾는다.
    uint32 FindByKey(uint64 key) const noexcept;
    uint32 FindByActor(ObjectHandle actor) const noexcept;
    uint32 FindByFolder(const Guid& folder) const noexcept;
    // Actor가 아니거나 없는 항목이면 거짓이다(index에 OutlinerNoItem을 줘도 된다).
    bool IsActor(uint32 index) const noexcept;
    bool IsFolder(uint32 index) const noexcept;
    bool IsLevelScript(uint32 index) const noexcept;
    // 레벨 스크립트 항목이다. 없으면 OutlinerNoItem이다(거르기에 빠져도 찾는다).
    uint32 FindLevelScript() const noexcept;

    // 이 모델을 만들 때 읽은 레벨 폴더다(이름·옮기기 판정과 Move To 목록이 쓴다).
    const ActorFolderTree& Folders() const noexcept {
        return folders_;
    }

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
    // 안에 Actor가 하나도 없는 폴더를 뺄지다(46.6절 Hide Empty Folders — UE
    // FHideEmptyFoldersFilter, 기본 거짓). 바꾸면 KeepFolders가 정한 폴더를 잊는다. 오류: 할당
    // 실패.
    Result<void> SetHideEmptyFolders(bool hide) noexcept;
    // 비어 있어도 보일 폴더를 정한다(방금 만들거나 복제한 폴더 — 만들자마자 사라지지 않게). 앞에
    // 정한 것은 잊고, 비면 모두 없앤다. 다음 Rebuild·거르기·정렬부터 듣는다. 오류: 할당 실패(그때는
    // 일부만 정해질 수 있다).
    Result<void> KeepFolders(Span<const Guid> folders) noexcept;
    // 정렬이다(column 오름·내림). 오류: 할당 실패.
    Result<void> SetSort(OutlinerSortColumn column, bool ascending) noexcept;
    OutlinerSortColumn SortColumn() const noexcept;
    bool IsAscending() const noexcept;

    OutlinerActorCounts CountActors() const noexcept;

    // 항목마다 편집기 임시 숨김을 다시 읽고 바뀐 것이 있으면 참이다(Docs/Design/RocksStrata
    // 44.4.2절 4). 정렬은 바꾸지 않는다(보임 정렬이면 부르는 쪽이 SetSort로 다시 정렬한다).
    bool RefreshVisibility(const World& world) noexcept;
    // World 줄의 보임이다: 뿌리 가운데 하나라도 보이면 참이다(UE RecurseChildren — 빈 폴더는 세지
    // 않는다). 셀 뿌리가 없으면 숨긴 것도 없으므로 참이다.
    bool IsWorldVisible() const noexcept;
    // item과 트리에 든 자손의 Actor를 out 뒤에 더한다(거르기에 빠진 자손은 없다 — UE GetChildren).
    // 폴더 자신은 Actor가 아니므로 더하지 않는다.
    // OutlinerNoItem이면 아무것도 하지 않는다. 오류: 할당 실패.
    Result<void> AppendSubtree(uint32 item, Array<ObjectHandle>& out) const noexcept;
    // folder 항목 안의 Actor를 out 뒤에 더한다(폴더 메뉴 Select — 거르기에 빠진 것도 든다).
    // descendants가 거짓이면 바로 아래 것만이다. 폴더가 아니면 아무것도 하지 않는다. 오류: 할당
    // 실패.
    Result<void> AppendFolderActors(uint32 folder, bool descendants,
                                    Array<ObjectHandle>& out) const noexcept;

private:
    // seed에서 시작해 0·World 줄 키·이미 쓴 키를 비킨 키다.
    uint64 UniqueKey(uint64 seed) const noexcept;
    Result<void> AddFolder(const LevelFolder& folder) noexcept;
    // actor를 kind(Actor·LevelScript) 항목으로 더한다. editWorld는 게임 World를 보일 때만 준다.
    Result<void> AddActor(World& world, ObjectHandle actor, OutlinerItemKind kind,
                          const World* editWorld) noexcept;
    // 부착 부모·폴더로 parent를, Actor가 든 폴더로 empty를 채운다.
    void LinkParents(World& world) noexcept;
    // 폴더의 hidden·containsActors를 거르기에 든 Actor로 다시 정한다.
    void UpdateFolderVisibility() noexcept;
    bool Precedes(uint32 a, uint32 b) const noexcept;
    // item부터 부모를 따라가면 item으로 돌아오는지다.
    bool IsInCycle(uint32 item) const noexcept;
    // 거르기 마커와 뿌리·자식 목록을 지금 거르기·정렬로 다시 만든다.
    Result<void> ApplyView() noexcept;

    Allocator& allocator_;
    ActorFolderTree folders_;
    Array<OutlinerItem> items_;
    Array<uint32> roots_;
    HashMap<uint64, uint32> keyIndex_;
    HashMap<ObjectHandle, uint32> actorIndex_;
    HashMap<Guid, uint32> folderIndex_;
    String query_;
    String worldLabel_;
    // 비어 있어도 보일 폴더다.
    HashSet<Guid> keptFolders_;
    bool hideEmptyFolders_ = false;
    OutlinerSortColumn sortColumn_ = OutlinerSortColumn::Label;
    bool ascending_ = true;
    bool hasWorld_ = false;
};

} // namespace rocks::editor
