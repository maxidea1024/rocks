#pragma once

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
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

class NetLoadField;
struct NetLoadServeDesc;

// 부하를 받는 전용 서버 엔진이다. 실제 전용 서버처럼 설정 문맥을 두고, 소켓과 시각은 메모리 망의
// 것이거나(RunNetLoad) OS의 것이다(ServeNetLoad). 프로세스에 하나만 둔다.
class NetLoadServer {
public:
    NetLoadServer() noexcept;
    ~NetLoadServer() noexcept;

    NetLoadServer(const NetLoadServer&) = delete;
    NetLoadServer& operator=(const NetLoadServer&) = delete;

    // 한 번 부른다. field는 접속자의 시작 자리를 준다. serve가 null이면 메모리 망을 쓴다. 둘 다
    // 서버보다 오래 산다. 오류: 다른 것이 이미 있으면 AlreadyExists, 엔진과 설정의 것.
    Result<void> TryStart(ModuleLoader& modules, const NetLoadDesc& desc, const NetLoadField& field,
                          const NetLoadServeDesc* serve = nullptr) noexcept;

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

    // 시작한 접속자의 Pawn이다. 시작한 차례다. ForgetLostPawns가 비운 자리는 null이다.
    Span<const ObjectHandle> Pawns() const noexcept {
        return pawns_.View();
    }

    // 나간 접속자의 자리를 비운다. 다음 접속자가 그 자리를 쓴다.
    void ForgetLostPawns() noexcept;

    // 다음 접속자의 Pawn을 빈자리 가운데 앞의 것에 만든다. 게임의 GameDirector가 부른다.
    Result<ObjectHandle> TrySpawnPawn(World& world) noexcept;
    // 게임이 시작할 때 부른다.
    Result<void> TryConfigureHost(NetHost& host) noexcept;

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
    const NetLoadField* field_ = nullptr;
    const NetLoadServeDesc* serve_ = nullptr;
    Array<ObjectHandle> pawns_{allocator_};
    // client_가 가리킨다.
    GameInstanceConfig game_;
    UniquePtr<GameInstanceClient> client_;
    UniquePtr<Engine> engine_;
    // 접속자가 서버를 부르는 장면이다.
    bool usesCallers_ = false;
    bool isRunning_ = false;
};

} // namespace rocks::net
