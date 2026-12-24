#pragma once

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

// Outliner 모델의 항목 하나 = 열린 레벨의 Actor 하나다(Docs/Design/RocksStrata/
// 24-LevelOutliner.ko.md 24.5절 세부 1). key는 Actor entityGuid의 해시(다시 만들어도 같은 Actor는
// 같은 키 — 펼침·선택이 이어진다), parent는 부모 Actor(OutlinerActions::ParentActor) 항목 번호(같은
// 레벨에 없으면 OutlinerNoItem), label은 보일 이름(Actor label — 비면 타입 이름이고 labelEmpty가
// 참), type은 타입 도구 이름, typeId는 그 타입(행 클래스 아이콘 — 읽지 못하면 빈 TypeId), order는
// Spawn 순번(같은 값 정렬의 마지막 기준)이다. children은 거르기에 든 자식 항목 번호를 지금 정렬
// 순서로 담는다.
struct OutlinerItem {
    explicit OutlinerItem(Allocator& allocator) noexcept
        : label(allocator), type(allocator), children(allocator) {
    }

    uint64 key = 0;
    ObjectHandle actor{};
    uint32 parent = OutlinerNoItem;
    uint64 order = 0;
    String label;
    String type;
    TypeId typeId{};
    bool labelEmpty = false;
    // 지금 거르기에 들어 있는지다(맞거나 맞는 항목의 조상).
    bool included = true;
    Array<uint32> children;
};

} // namespace rocks::editor
