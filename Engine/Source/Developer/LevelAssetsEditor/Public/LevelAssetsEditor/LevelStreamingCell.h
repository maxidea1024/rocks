#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 편집 중인 레벨을 나눈 셀 하나다(LevelStreamingOwners::cells).
struct LevelStreamingCell {
    explicit LevelStreamingCell(Allocator& allocator) noexcept
        : name(allocator), layers(allocator) {
    }

    // 셀 id다(StreamingCellPlanId). 다른 셀이 생기거나 없어져도 그대로라 쿠킹한 셀과 견줄 때 쓴다.
    Guid id;
    // 로그와 보고에 쓰는 이름이다(StreamingCellPlan::name).
    String name;
    // 격자 번호다(WorldStreamingSettings::Grid — 0이 주 격자).
    uint16 grid = 0;
    // 거짓이면 위치와 무관하게 층 상태로만 켜지는 셀이다.
    bool spatial = true;
    // WorldStreamingSettings::layers 번호다(오름차순·중복 없음).
    Array<uint16> layers;
    // 칸 상자(cm)다. 공간 밖 셀은 contentBounds와 같다.
    Box<double> cellBounds;
    // 든 행의 상자를 합한 것(cm)이다.
    Box<double> contentBounds;
    // 든 스트리밍 행의 수다. 0이면 navigation 자료만 든 셀이다.
    uint32 rowCount = 0;
    // 든 행의 해시다(HashHlodSourceRows). 굽기가 적어 두면 쿠킹이 구운 뒤에 Actor가 오갔는지 안다.
    ContentHash rows;
};

} // namespace rocks
