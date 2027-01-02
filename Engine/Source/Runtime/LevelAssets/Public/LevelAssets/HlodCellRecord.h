#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 굽기가 본 소스 셀 하나다(Docs/Design/Hlod 2.4절). 단계 0의 소스는 보통 셀이고, 단계 n의 소스는
// 단계 n - 1의 HLOD 셀이다. 대신을 만들지 않은 셀도 적는다. 그래야 구운 뒤에 생긴 셀과 구별된다.
ROCKS_STRUCT()
struct HlodCellRecord {
    ROCKS_GENERATED_BODY()

    explicit HlodCellRecord(Allocator& allocator) noexcept : name(allocator) {
    }

    // 셀 id다(StreamingCellId — WorldStreamingEditor).
    ROCKS_PROPERTY() Guid cell;
    // 로그와 보고에 쓰는 이름이다(StreamingCellPlan::name).
    ROCKS_PROPERTY() String name;
    // 이 셀이 소스인 단계다.
    ROCKS_PROPERTY() uint8 stage = 0;
    // 셀에 든 스트리밍 행(entity, bounds)의 해시다. 쿠킹이 구운 뒤에 Actor가 오갔는지 안다. 단계 0
    // 밖에서는 비어 있다.
    ROCKS_PROPERTY() ContentHash rows;
};

} // namespace rocks
