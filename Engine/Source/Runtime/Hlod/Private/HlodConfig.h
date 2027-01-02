#pragma once

#include "HlodDebugMode.h"
#include "HlodTransitionSettings.h"

#include <Core/Result.h>

namespace rocks {

class World;

namespace config {
class ConfigContext;
} // namespace config

// 콘솔 영역 hlod와 이 모듈의 CVar를 등록한다(Docs/Design/Hlod 6.7절). 같은 문맥에 두 번 불러도
// 된다.
ROCKS_HLOD_API Result<void> RegisterHlodConfig(config::ConfigContext& context) noexcept;

// world에서 지금 쓰는 값이다. 설정 문맥이 없는 World는 CVar의 기본값이다.
struct HlodConfig {
    detail::HlodTransitionSettings transition;
    // 거짓이면 HLOD 셀을 읽지 않는다.
    bool loadsCells = true;
    detail::HlodDebugMode debug = detail::HlodDebugMode::Off;
    // 거짓이면 대신이 그림자를 드리우지 않는다.
    bool shadows = true;
};

HlodConfig ReadHlodConfig(World& world) noexcept;

} // namespace rocks
