#pragma once

#include "PlumeFrontCodeValue.h"
#include "PlumeFrontNone.h"
#include "PlumeFrontSeedCounter.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 노드 낮추기 상태 사본이다(6.12.9절 PU4d4d — if 두 쪽·버리는 for 몸 앞뒤). 보이는
// 이름 수와 그 값, 노드 안 맵 사슬 머리·썼는지, 코드 맵 쓰기 기록 수, seed 호출 번호다.
struct FrontCodeSnapshot {
    explicit FrontCodeSnapshot(Allocator& allocator) noexcept : values(allocator) {
    }

    Array<FrontCodeValue> values;
    uint32 mapHead = FrontNone;
    bool mapWritten = false;
    usize mapWrites = 0;
    FrontSeedCounter counter;
};

} // namespace rocks::plume_compiler_detail
