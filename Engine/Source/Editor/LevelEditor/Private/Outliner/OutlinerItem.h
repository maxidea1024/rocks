#pragma once

#include "OutlinerItemKind.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 부모·항목이 없다는 마커다(뿌리 항목의 부모, 찾지 못한 항목).
inline constexpr uint32 OutlinerNoItem = NumericLimits<uint32>::Max();

// 트리의 World 줄 키다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.4절 1 — UE
// FWorldTreeItem). World 줄은 모델 항목이 아니므로 FindByKey가 찾지 않는다. Actor 키는 이 값과 0을
// 비킨다.
inline constexpr uint64 OutlinerWorldItemKey = NumericLimits<uint64>::Max();

// Outliner 모델의 항목 하나 = 열린 레벨의 Actor나 Actor 폴더, 레벨 스크립트
// 하나다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 1·46.5절). key는 Actor
// entityGuid나 폴더 id의 해시(다시 만들어도 같은 것은 같은 키 — 펼침·선택이 이어진다), parent는
// 부모 Actor(OutlinerActions::ParentActor — 같은 레벨에 없으면 자기 폴더) 또는 부모 폴더의 항목
// 번호(맨 위면 OutlinerNoItem), label은 보일 이름(Actor label — 비면 타입 이름이고 labelEmpty가
// 참), type은 타입 도구 이름, typeId는 그 타입(행 클래스 아이콘 — 읽지 못하면 빈 TypeId), order는
// Spawn 순번(같은 값 정렬의 마지막 기준)이다. children은 거르기에 든 자식 항목 번호를 지금 정렬
// 순서로 담는다. 폴더 항목은 actor·type·typeId가 비고 folder가 그 폴더 id다. 레벨 스크립트 항목은
// actor가 그 스크립트이고 label은 정해진 글(화면 언어)이며 부모·폴더·숨김이 없다.
struct OutlinerItem {
    explicit OutlinerItem(Allocator& allocator) noexcept
        : label(allocator), type(allocator), children(allocator) {
    }

    OutlinerItemKind kind = OutlinerItemKind::Actor;
    uint64 key = 0;
    ObjectHandle actor{};
    Guid folder{};
    uint32 parent = OutlinerNoItem;
    uint64 order = 0;
    String label;
    String type;
    TypeId typeId{};
    bool labelEmpty = false;
    // 편집 World에 짝이 없는 게임 Actor다(게임이 만들었다 — 이름을 다른 색으로 그린다).
    bool gameOnly = false;
    // 편집기 임시 숨김이다(눈 칸·보임 정렬 — OutlinerModel::RefreshVisibility가 다시 읽는다).
    // 폴더는 안(하위 폴더까지)에 보이는 Actor가 하나도 없을 때 숨김이다(UE RecurseChildren).
    bool hidden = false;
    // 폴더 안(하위 폴더까지)에 거르기에 든 Actor가 있는지다. 없으면 눈 칸이 비고 숨김이 아니다.
    bool containsActors = false;
    // 폴더 안(하위 폴더까지)에 거르기와 무관하게 Actor가 하나도 없는지다(Hide Empty Folders —
    // 46.6절). Actor 항목은 거짓이다.
    bool empty = false;
    // 지금 거르기에 들어 있는지다(맞거나 맞는 항목의 조상).
    bool included = true;
    Array<uint32> children;
};

} // namespace rocks::editor
