#pragma once

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstanceClient.h>
#include <NetGame/NetHost.h>
#include <NetLoad/NetLoadRun.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks::net {

// 부하를 받는 전용 서버 엔진이다. 실제 전용 서버처럼 설정 문맥을 두고, 소켓과 시각만 메모리 망의
// 것이다. 프로세스에 하나만 둔다.
class NetLoadServer {
public:
    NetLoadServer() noexcept;
    ~NetLoadServer() noexcept;

    NetLoadServer(const NetLoadServer&) = delete;
    NetLoadServer& operator=(const NetLoadServer&) = delete;

    // 한 번 부른다. 오류: 다른 것이 이미 있으면 AlreadyExists, 엔진과 설정의 것.
    Result<void> TryStart(ModuleLoader& modules, const NetLoadDesc& desc) noexcept;

    Result<void> RunFrame() noexcept {
        return engine_->RunFrame();
    }

    NetMemoryNetwork& Network() noexcept {
        return network_;
    }

    Engine& GameEngine() noexcept {
        return *engine_;
    }

    World& CurrentWorld() noexcept;
    NetHost& Host() noexcept;
    // 접속자의 Pawn이다. 아직 없으면 null이다.
    ObjectHandle PawnOf(uint32 player) noexcept;

private:
    Result<void> TryPrepareSettings(const NetLoadDesc& desc) noexcept;
    Result<void> Set(StringView name, StringView value) noexcept;
    Result<void> SetNumber(StringView name, uint64 value) noexcept;

    SystemAllocator allocator_;
    NetMemoryNetwork network_;
    NetAuthNone auth_;
    // 설정 문맥이 쓰는 것이다.
    TypeRegistry settingTypes_;
    ModuleRegistration settingModules_;
    NamePool settingNames_;
    ObjectRegistry settingObjects_;
    UniquePtr<config::ConfigContext> settings_;
    // client_가 가리킨다.
    GameInstanceConfig game_;
    UniquePtr<GameInstanceClient> client_;
    UniquePtr<Engine> engine_;
    bool isRunning_ = false;
};

} // namespace rocks::net
