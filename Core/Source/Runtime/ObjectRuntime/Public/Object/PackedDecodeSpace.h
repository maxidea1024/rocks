#pragma once

#include <Serialization/Archive.h>

namespace rocks {

// 묶음 배열(WireType::PackedRecords)을 읽는 codec에 복원 문맥이 내주는 한도와 할당기다(Docs/Design/
// PackedStructArray.ko.md 4.3·4.4절 — FieldDecodeContext::OpenPackedSpace).
struct PackedDecodeSpace {
    // 이관의 임시 Record와 모은 값을 할당한다. 할당 byte를 작업량으로 세지 않는다. 모은 값이
    // 문맥의 보관본이 되므로 문맥보다 오래 산다.
    Allocator* allocator = nullptr;
    // 이관이 쓰는 Record의 크기 한도다. 작업량은 codec이 원소 수로 따로 청구하므로 무제한이다.
    ArchiveLimits archive;
    // 이관하는 Record 하나의 필드 수 한도다.
    uint32 maxFields = 0;
    // 문맥이 읽는 입력 전체의 byte 한도다. 원소 메모리가 이 값의 4배를 넘는 묶음은 거부한다.
    usize maxTotalBytes = 0;
    // 남은 원소 누계다. 이관하기 전에 원소 수를 이 값으로 본다.
    uint32 maxElements = 0;
};

} // namespace rocks
