#pragma once

#include <Core/Build/BuildInfo.h>

namespace rocks::net {

// 이 실행 파일이 게임 서버를 열 수 있는지다(Docs/Design/GameNetworking 2.7절). 게임 서버는 전용
// 서버뿐이고, 에디터·도구와 개발 구성의 게임은 시험하려고 한 프로세스 안에 서버를 둔다. 배포한
// 게임은 단독 플레이 때문에 서버 코드를 갖고 있어도 남을 받지 않는다.
constexpr bool MayHostGame(build::TargetType target, bool isRelease) noexcept {
    switch (target) {
    case build::TargetType::Server:
    case build::TargetType::Editor:
    case build::TargetType::Program:
        return true;
    case build::TargetType::Game:
        return !isRelease;
    case build::TargetType::Client:
        break;
    }

    return false;
}

} // namespace rocks::net
