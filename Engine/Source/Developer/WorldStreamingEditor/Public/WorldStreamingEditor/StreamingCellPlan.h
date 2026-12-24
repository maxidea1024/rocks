#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <WorldStreamingEditor/StreamingCellPlacement.h>

namespace rocks {

// 나눈 셀 하나다(Docs/Design/WorldStreaming 3.3절). 쿠킹이 이것으로 StreamingCellRecord를 만든다.
struct StreamingCellPlan {
    explicit StreamingCellPlan(Allocator& allocator) noexcept
        : name(allocator), layers(allocator), rows(allocator), regions(allocator) {
    }

    // 진단 이름이다: "<격자>_L<단계>_X<x>_Y<y>[_Z<z>]"(3D 격자만 Z) 또는 "<격자>_NonSpatial", 층이
    // 있으면 층 번호마다 "_<번호>"가 붙는다.
    String name;
    // WorldStreamingSettings::Grid 번호다.
    uint16 grid = 0;
    // 거짓이면 공간 밖 셀이다(층 상태로만 켜진다). placement.hierarchyLevel은
    // NonSpatialHierarchyLevel, 칸 번호는 0이다.
    bool spatial = true;
    StreamingCellPlacement placement;
    // WorldStreamingSettings::layers 번호다(오름차순).
    Array<uint16> layers;
    // 칸 상자(cm)다. 공간 밖 셀은 contentBounds와 같다.
    Box<double> cellBounds;
    // 든 행의 bounds와 든 공간 자료의 content를 합한 상자(cm)다.
    Box<double> contentBounds;
    // 정렬 값이다: 격자 priority + 층 priority 합(int32 범위로 자른다).
    int32 priority = 0;
    // 든 행의 입력 descriptors 번호다(StreamingDescriptorLess 순).
    Array<uint32> rows;
    // 든 공간 자료의 입력 regions 번호다(오름차순).
    Array<uint32> regions;
};

} // namespace rocks
