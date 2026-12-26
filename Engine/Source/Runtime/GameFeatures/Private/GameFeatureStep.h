#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 기능이 기다리는 일이다(Docs/Design/ModularGameplay 6.4절). 기다리지 않는 걸음은 한 번에 끝난다.
enum class GameFeatureStep : uint8 {
    None,
    // Registered로 가려고 기능 데이터를 읽는다.
    LoadingData,
    // Loaded로 가려고 bundle과 정책이 더한 에셋을 읽는다.
    LoadingAssets,
    // 끄기(또는 실패한 켜기의 되돌림)를 action이 붙잡고 있다.
    WaitingForHolds
};

} // namespace rocks::detail
