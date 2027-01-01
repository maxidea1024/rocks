#pragma once

#include <Core/Containers/Array.h>
#include <World/LevelExpandedReference.h>

namespace rocks::detail {

// 편집 World가 연 Level의 펼친 노드 참조 행 하나다.
struct KeptLevelReference {
    explicit KeptLevelReference(Allocator& allocator) noexcept : row(allocator), counts(allocator) {
    }

    LevelExpandedReference row;
    // 경로의 배열 단계마다 열 때의 원소 수다. 달라졌으면 자리가 다른 원소일 수 있다.
    Array<uint32> counts;
    // 대상을 찾지 못해 자리가 비어 있다. 저장이 이 행을 다시 낸다. 거짓이면 이은 행이며, 저장할 때
    // 보관한 행의 자리를 찾는 데만 쓴다.
    bool kept = false;
};

// 대상을 찾지 못한 행이 있는 Level의 행 목록이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.16절). 저장한 순서를 지킨다. 그런 행이 없는 Level에는 만들지 않는다.
struct KeptLevelReferences {
    explicit KeptLevelReferences(Allocator& allocator) noexcept : entries(allocator) {
    }

    Array<KeptLevelReference> entries;
    // kept인 항목 수다.
    uint32 count = 0;
};

} // namespace rocks::detail
