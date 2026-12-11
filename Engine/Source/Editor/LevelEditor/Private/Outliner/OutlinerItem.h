#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 부모·항목이 없다는 표지다(뿌리 항목의 부모, 찾지 못한 항목).
inline constexpr uint32 OutlinerNoItem = ~uint32{0};

// Outliner 모델의 항목 하나 = 열린 레벨의 Actor 하나다(Docs/Design/RocksStrata/
// 24-LevelOutliner.ko.md 24.5절 세부 1). key는 Actor entityGuid의 해시(다시 만들어도 같은 Actor는
// 같은 키 — 펼침·선택이 이어진다), parent는 루트 부착 부모 Actor 항목 번호(같은 레벨에 없으면
// OutlinerNoItem), label은 보일 이름(Actor label — 비면 타입 이름이고 labelEmpty가 참), type은
// 타입 도구 이름, order는 Spawn 순번(같은 값 정렬의 마지막 기준)이다. children은 거르기에 든 자식
// 항목 번호를 지금 정렬 순서로 담는다.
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
    bool labelEmpty = false;
    // 지금 거르기에 들어 있는지다(맞거나 맞는 항목의 조상).
    bool included = true;
    Array<uint32> children;
};

} // namespace rocks::editor
