#pragma once

#include <Base/Types.h>

namespace rocks {

// 파생 에셋 선언 하나가 풀리지 않은 까닭이다(Docs/Design/AssetSystem 23.4절). 선언한 에셋이 쿠킹
// 대상일 때만 오류가 된다.
enum class DerivedAssetProblem : uint8 {
    // 문제없다. 가상 항목이 있다.
    None,
    // 태그 글이 레시피가 아니다.
    InvalidTag,
    // 등록되지 않은 생성기다.
    UnknownGenerator,
    // 생성기가 값을 거부했다.
    RejectedValue,
    // 디스크의 다른 에셋이 같은 id를 쓴다.
    IdCollision
};

} // namespace rocks
