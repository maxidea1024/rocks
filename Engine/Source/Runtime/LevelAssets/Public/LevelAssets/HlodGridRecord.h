#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <World/Streaming/StreamingGrid.h>

namespace rocks {

// 굽기가 쓴 HLOD 격자 하나다(Docs/Design/Hlod 2.4절). 값은 굽던 때의 것이다. 쿠킹은 이것으로 셀을
// 나누고, 지금 설정과 다르면 낡은 굽기로 본다.
ROCKS_STRUCT()
struct HlodGridRecord {
    ROCKS_GENERATED_BODY()

    // 이름은 "<소스 격자>:<격자>"다.
    ROCKS_PROPERTY() StreamingGrid grid;
    // 대신하는 보통 격자의 이름이다. 이름이 빈 주 격자도 정한 이름으로 적는다.
    ROCKS_PROPERTY() Name sourceGrid;
    // 그 격자의 로드 범위(cm)다.
    ROCKS_PROPERTY() int32 sourceLoadingRange = 0;
    // 단계다(0부터).
    ROCKS_PROPERTY() uint8 stage = 0;
    // 거짓이면 이 격자의 대신은 늘 올라와 있다.
    ROCKS_PROPERTY() bool spatiallyLoaded = true;

    friend bool operator==(const HlodGridRecord&, const HlodGridRecord&) noexcept = default;
};

} // namespace rocks
