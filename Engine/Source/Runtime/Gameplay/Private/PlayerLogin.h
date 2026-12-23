#pragma once

#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// GameInstance::LoginPlayer가 GameDirector::Login을 부르는 동안의 값이다(Docs/Design/EngineRuntime
// 44.12절). SpawnPlayerController가 읽고 만든 것을 적는다.
struct PlayerLogin {
    ObjectHandle player;
    StringView accountId;
    bool remote = false;
    // SpawnPlayerController가 만든 PlayerController와, 그것이 잇는 간직해 둔 PlayerState다.
    ObjectHandle controller;
    ObjectHandle resumed;
};

} // namespace rocks::detail
