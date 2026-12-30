#pragma once

#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 접속한 사람이 서버에서 돌려 달라고 보낸 콘솔 줄을 받는 곳이다(PlayerController::RunServerCommand
// — Docs/Design/GameNetworking 8.18절). 네트워크가 구현해
// GameplayWorldSubsystem::SetServerCommandHandler로 건다. 권한은 받는 쪽이 본다.
class ServerCommandHandler {
public:
    // controller는 보낸 사람의 PlayerController다. line은 상대가 보낸 그대로이므로 믿지 않는다. RPC
    // 본문 안에서 불리므로 여기서 같은 PlayerController를 빌리지 않는다.
    virtual void OnServerCommand(ObjectHandle controller, StringView line) noexcept = 0;

protected:
    ~ServerCommandHandler() = default;
};

} // namespace rocks
