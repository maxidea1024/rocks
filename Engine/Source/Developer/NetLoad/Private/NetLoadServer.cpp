#include "NetLoadServer.h"

#include "NetLoadField.h"

#include <Config/Config.module.generated.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Input/InputSettings.h>
#include <NetBase/NetMemory.h>
#include <NetDiagnostics/NetDiagnostics.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetInstanceSubsystem.h>
#include <NetLoad/NetLoad.module.generated.h>
#include <NetLoad/NetLoadActors.generated.h>
#include <NetLoad/NetLoadServe.h>
#include <NetSession/NetSessionSettings.h>
#include <NetTransport/NetTransportSettings.h>
#include <Object/NativeClass.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::net {
namespace {

// 게임 객체가 서버를 찾는 곳이다. 서버가 하나뿐이라 하나면 된다.
constinit NetLoadServer* activeLoadServer = nullptr;

class NetLoadDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(NetLoadDirector, GameDirector, 0x6d1f03a9c27e4b58ull, 0x91b0e47d5c3a286full)

public:
    explicit NetLoadDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        defaultPawnType = ObjectTypeIdOf<NetLoadPawn>();
    }

    // 원점에서 시작했다가 다음 tick에 제자리로 가면 원점의 객체가 들었다 나간다.
    Result<ObjectHandle> SpawnDefaultPawnFor(ObjectHandle, ObjectHandle) noexcept override {
        return activeLoadServer->TrySpawnPawn(GetWorld());
    }
};

class NetLoadGame final : public GameInstance {
    ROCKS_NATIVE_TYPE(NetLoadGame, GameInstance, 0x2ac84e96f0b5713dull, 0xe85d16f3a940b7c2ull)

public:
    explicit NetLoadGame(Allocator& allocator) noexcept : GameInstance(allocator) {
    }

protected:
    Result<void> OnPostInit() noexcept override {
        return activeLoadServer->TryConfigureHost(GetSubsystem<NetInstanceSubsystem>()->Host());
    }
};

Result<void> RegisterLoadGame(TypeRegistry& types) noexcept {
    if (auto game = RegisterNativeClass<NetLoadGame>(types); !game) {
        return Result<void>::Failure(game.Error());
    }

    auto director = RegisterNativeClass<NetLoadDirector>(types);
    return director ? Result<void>::Success() : Result<void>::Failure(director.Error());
}

Result<void> RegisterLoadTypes(ModuleRegistration& modules) noexcept {
    return generated::NetLoad::RegisterModuleTypes(modules);
}

RegistryOptions WithNames(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

} // namespace

NetLoadServer::NetLoadServer() noexcept
    : settingTypes_(allocator_), settingModules_(settingTypes_, allocator_),
      settingNames_(allocator_),
      settingObjects_(allocator_, settingTypes_, {0x4e4c4f4144, 1}, WithNames(settingNames_)) {
}

NetLoadServer::~NetLoadServer() noexcept {
    if (isRunning_ && !engine_->Shutdown()) {
        platform::Fatal("The engine of a network load did not shut down");
    }

    engine_.Reset();
    client_.Reset();
    settings_.Reset();
    if (activeLoadServer == this) {
        activeLoadServer = nullptr;
    }

    // 만들다 만 것도 닫을 수 있다. 더 할 일이 없으므로 결과는 보지 않는다.
    (void)settingObjects_.Shutdown(settingObjects_.OwnerAccess());
    (void)settingModules_.Unregister();
    (void)settingNames_.Shutdown();
    (void)settingTypes_.Shutdown();
}

Result<void> NetLoadServer::Set(StringView name, StringView value) noexcept {
    return settings_->AddAssignment(config::ConfigLayer::Session, "NetLoad", name, value);
}

Result<void> NetLoadServer::SetNumber(StringView name, uint64 value) noexcept {
    StringBuilder<32> text(allocator_);
    auto written = text.TryAppendFormat("{}", value);
    if (!written) {
        return written;
    }

    return Set(name, text.View());
}

Result<void> NetLoadServer::TryPrepareSettings(const NetLoadDesc& desc) noexcept {
    if (auto types = generated::Config::RegisterModuleTypes(settingModules_); !types) {
        return types;
    }

    if (auto names = settingNames_.Initialize(); !names) {
        return names;
    }

    // 배포 구성에서도 이 프로그램이 정한 값으로 돈다.
    config::ConfigContextOptions options;
    options.releaseRules = false;
    auto made =
        UniquePtr<config::ConfigContext>::TryMake(allocator_, allocator_, settingObjects_, options);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    settings_ = Move(made.Value());
    if (auto ready = settings_->Initialize(); !ready) {
        return ready;
    }

    using Register = Result<void> (*)(config::ConfigContext&) noexcept;
    // 다른 모듈의 함수 주소는 모듈마다 DLL인 빌드(EngineModular)에서 상수식이 아니다.
    const Register registers[] = {
        &input::RegisterInputSettings,   &RegisterNetTransportSettings, &RegisterNetSessionSettings,
        &RegisterNetDiagnosticsSettings, &RegisterNetGameSettings,
    };
    for (const Register add : registers) {
        if (auto added = add(*settings_); !added) {
            return added;
        }
    }

    // 봇이 모두 한 주소에서 한꺼번에 들어오므로 접속의 한도를 푼다.
    const struct {
        StringView name;
        uint64 value;
    } numbers[] = {
        {"net.session.max_players", desc.connections},
        {"net.session.max_pending", desc.connections},
        {"net.handshake.prefix_rate", 100'000},
        {"net.handshake.prefix_burst", 100'000},
        {"net.handshake.cookie_threshold", 65'536},
        {"net.handshake.cookie_rate", 1'000'000},
        {"net.tick.rate", desc.tickRate},
        {"net.rate.max", desc.sendRate},
        // 접속자마다의 Pawn, PlayerController, PlayerState와 GameState의 자리를 더한다.
        {"net.repl.max_objects", uint64{desc.actors} + desc.burstActors + desc.burstLevelActors +
                                     desc.crowdActors + uint64{desc.connections} * 4 + 64},
    };
    for (const auto& number : numbers) {
        if (auto set = SetNumber(number.name, number.value); !set) {
            return set;
        }
    }

    if (serve_ == nullptr) {
        // 재는 것에 지표의 메모리와 로그가 섞이지 않는다. 지표의 비용은 desc.settings로 켜서
        // 잰다.
        if (auto set = SetNumber("net.metrics.interval_ms", 0); !set) {
            return set;
        }

        // 메모리의 합격선은 캡처 ring을 빼고 본다(11.4절).
        if (auto set = SetNumber("net.capture.ring_bytes", 0); !set) {
            return set;
        }
    }

    if (auto set = Set("net.server.allow_unverified_players", "true"); !set) {
        return set;
    }

    for (const NetLoadSetting& setting : desc.settings) {
        if (auto set = Set(setting.name, setting.value); !set) {
            return set;
        }
    }

    return settings_->Sync();
}

Result<void> NetLoadServer::TryStart(ModuleLoader& modules, const NetLoadDesc& desc,
                                     const NetLoadField& field,
                                     const NetLoadServeDesc* serve) noexcept {
    if (activeLoadServer != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (serve == nullptr) {
        // 가상 망의 대기열이 자라는 것은 서버의 할당이 아니다.
        const ScopedNetAllocatorOverride scope(allocator_);
        if (auto ready = network_.TryInitialize({}); !ready) {
            return ready;
        }
    }

    if (auto reserved = pawns_.TryReserve(desc.connections); !reserved) {
        return reserved;
    }

    field_ = &field;
    serve_ = serve;
    usesCallers_ = desc.scene == NetLoadScene::Upstream;
    activeLoadServer = this;
    if (auto ready = TryPrepareSettings(desc); !ready) {
        return ready;
    }

    static const GameInstanceSubsystemType subsystems[] = {NetInstanceSubsystem::Type()};
    const double tickSeconds = 1.0 / static_cast<double>(desc.tickRate);
    game_.timeStep = {tickSeconds, 0.25, 8};
    game_.netMode = NetMode::DedicatedServer;
    game_.gameInstanceType = ObjectTypeIdOf<NetLoadGame>();
    game_.defaultDirectorType = ObjectTypeIdOf<NetLoadDirector>();
    game_.defaultMap.name = "NetLoad";
    game_.subsystems = subsystems;
    EngineConfig config;
    config.modules = &modules;
    config.settings = settings_.Get();
    config.fixedFrameDeltaSeconds = tickSeconds;
    config.worldSeed = desc.seed;
    config.registerTypes = &RegisterLoadGame;
    config.registerModuleTypes = &RegisterLoadTypes;
    if (serve != nullptr && serve->configure != nullptr) {
        serve->configure(serve->context, config, game_.timeStep);
    }

    auto client = UniquePtr<GameInstanceClient>::TryMake(allocator_, allocator_, game_);
    if (!client) {
        return Result<void>::Failure(client.Error());
    }

    client_ = Move(client.Value());
    auto engine = UniquePtr<Engine>::TryMake(allocator_, allocator_);
    if (!engine) {
        return Result<void>::Failure(engine.Error());
    }

    engine_ = Move(engine.Value());
    config.client = client_.Get();
    auto started = engine_->Initialize(config);
    isRunning_ = started.IsOk();
    return started;
}

World& NetLoadServer::CurrentWorld() noexcept {
    World* world = nullptr;
    (void)client_->WithInstance([&](GameInstance& game) noexcept { world = game.CurrentWorld(); });
    if (world == nullptr) {
        platform::Fatal("The server of a network load has no world");
    }

    return *world;
}

NetHost& NetLoadServer::Host() noexcept {
    NetHost* host = nullptr;
    (void)client_->WithInstance([&](GameInstance& game) noexcept {
        host = &game.GetSubsystem<NetInstanceSubsystem>()->Host();
    });
    if (host == nullptr) {
        platform::Fatal("The server of a network load has no network host");
    }

    return *host;
}

void NetLoadServer::ForgetLostPawns() noexcept {
    const World& world = CurrentWorld();
    for (ObjectHandle& pawn : pawns_) {
        if (world.GetOwningActor(pawn) != pawn || world.IsPendingDestroy(pawn)) {
            pawn = {};
        }
    }
}

Result<ObjectHandle> NetLoadServer::TrySpawnPawn(World& world) noexcept {
    usize seat = 0;
    while (seat < pawns_.Size() && !pawns_[seat].IsNull()) {
        ++seat;
    }

    if (seat == pawns_.Size()) {
        if (auto added = pawns_.TryPushBack({}); !added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }
    }

    const Vec3d place = field_->PlayerPlace(static_cast<uint32>(seat));
    const SpawnParams at = SpawnParams::At(Transform(Quatd::Identity(), place, Vec3d::One()));
    auto made =
        usesCallers_ ? world.SpawnActor<NetLoadCaller>(at) : world.SpawnActor<NetLoadPawn>(at);
    if (made) {
        pawns_[seat] = made.Value();
    }

    return made;
}

Result<void> NetLoadServer::TryConfigureHost(NetHost& host) noexcept {
    NetHostDesc desc;
    desc.auth = &auth_;
    if (serve_ == nullptr) {
        desc.memoryNetwork = &network_;
    } else {
        desc.bindAddress = serve_->address;
        desc.port = serve_->address.Port();
    }

    // 쿠킹한 콘텐츠가 없다. 봇은 이 값을 세션에서 읽어 그대로 낸다.
    desc.contentHash.bytes[0] = 1;
    return host.TryConfigure(Move(desc));
}

} // namespace rocks::net
