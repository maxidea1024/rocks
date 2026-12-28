#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Gameplay/Gameplay.module.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayerSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::GameInstanceSubsystemCatalog)
ROCKS_DEFINE_HOST_SERVICE(rocks::LocalPlayerSubsystemCatalog)

namespace rocks {

namespace {

// Gameplay 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 리플렉션 타입은 엔진의 모듈 타입
// 등록기가 등록하고, 기본 클래스 설정(GameplayClassesSettings — Docs/Design/EngineRuntime 40장
// ERD132)은 HostSettings가 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
// 시작 때 GameInstance·LocalPlayer Subsystem catalog를 만들어 호스트 서비스로 올린다(40장 ERD135 —
// Gameplay에 의존하는 게임 모듈은 이 뒤에 시작해 Startup에서 catalog를 찾는다).
class GameplayModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<GameplayClassesSettings>();
    }

    // 두 catalog를 만들어 서비스로 올린다. 소유 스레드는 로더 스레드(Startup을 부른 스레드)다.
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto instances = UniquePtr<GameInstanceSubsystemCatalog>::TryMake(allocator_, allocator_);
        auto players = UniquePtr<LocalPlayerSubsystemCatalog>::TryMake(allocator_, allocator_);
        if (!instances || !players) {
            const ErrorCode error = !instances ? instances.Error() : players.Error();
            Log::Error(LogSubsystemCatalog,
                       "The gameplay subsystem catalogs could not be created: {Error}",
                       ErrorCodeName(error));
            return Result<void>::Failure(error);
        }

        HostServices& services = context.Services();
        if (auto registered = services.Register(*instances.Value()); !registered) {
            Log::Error(LogSubsystemCatalog,
                       "The GameInstance subsystem catalog could not be offered as a host "
                       "service: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto registered = services.Register(*players.Value()); !registered) {
            Log::Error(LogSubsystemCatalog,
                       "The LocalPlayer subsystem catalog could not be offered as a host "
                       "service: {Error}",
                       ErrorCodeName(registered.Error()));
            (void)services.Unregister(*instances.Value());
            return registered;
        }

        services_ = &services;
        instanceCatalog_ = Move(instances.Value());
        playerCatalog_ = Move(players.Value());
        return Result<void>::Success();
    }

    // Gameplay에 의존하는 모듈이 모두 내려간 뒤(그 Shutdown이 자기 설명을 뺐다) 서비스를 떼고
    // catalog를 파괴한다. 남은 등록은 catalog 소멸이 Warning으로 알린다.
    void Shutdown() noexcept override {
        if (services_ == nullptr) {
            return;
        }

        const bool playersRemoved = services_->Unregister(*playerCatalog_);
        const bool instancesRemoved = services_->Unregister(*instanceCatalog_);
        if (!playersRemoved || !instancesRemoved) {
            Log::Warning(LogSubsystemCatalog,
                         "A gameplay subsystem catalog was not the registered host service at "
                         "shutdown");
        }

        playerCatalog_.Reset();
        instanceCatalog_.Reset();
        services_ = nullptr;
    }

private:
    // catalog의 등록 목록·owner 문자열 할당자다(모듈 수명).
    SystemAllocator allocator_;
    // catalog를 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
    UniquePtr<GameInstanceSubsystemCatalog> instanceCatalog_;
    UniquePtr<LocalPlayerSubsystemCatalog> playerCatalog_;
};

} // namespace

} // namespace rocks

// Gameplay 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::GameplayModule, Gameplay)

namespace rocks {

const char* NetModeName(NetMode mode) noexcept {
    switch (mode) {
    case NetMode::Standalone:
        return "Standalone";
    case NetMode::DedicatedServer:
        return "DedicatedServer";
    case NetMode::ListenServer:
        return "ListenServer";
    case NetMode::Client:
        return "Client";
    }

    return "Unknown";
}

namespace {

char LowerAscii(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool SameKey(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < left.ByteCount(); ++index) {
        if (LowerAscii(left.Data()[index]) != LowerAscii(right.Data()[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

bool FindMapOption(StringView options, StringView key, StringView& value) noexcept {
    // '?'로 나눈 항목마다 "key" 또는 "key=value"다. 앞의 맵 이름 부분(첫 '?' 전)은 보지 않는다.
    const char* const data = options.Data();
    const usize size = options.ByteCount();
    usize at = 0;
    while (at < size && data[at] != '?') {
        ++at;
    }

    while (at < size) {
        const usize start = at + 1;
        usize end = start;
        while (end < size && data[end] != '?') {
            ++end;
        }

        usize equals = start;
        while (equals < end && data[equals] != '=') {
            ++equals;
        }

        if (SameKey(options.SliceBytes(start, equals - start), key)) {
            value = equals < end ? options.SliceBytes(equals + 1, end - equals - 1)
                                 : options.SliceBytes(end, 0);
            return true;
        }

        at = end;
    }

    return false;
}

Result<void> RegisterGameplayTypes(ModuleRegistration& registration) noexcept {
    return generated::Gameplay::RegisterModuleTypes(registration);
}

Player::Player(Allocator& allocator) noexcept
    : accountId_(allocator), displayName_(allocator), options_(allocator), address_(allocator) {
}

Player::~Player() noexcept = default;

PlayerJoinInfo Player::JoinInfo() const noexcept {
    PlayerJoinInfo info;
    info.accountId = accountId_.View();
    info.displayName = displayName_.View();
    info.options = options_.View();
    info.address = address_.View();
    info.admin = admin_;
    info.developer = developer_;
    return info;
}

Result<void> Player::SetJoinInfo(const PlayerJoinInfo& info) noexcept {
    // 넘으면 로그인이 PlayerState에 적지 못한다.
    if (info.displayName.ByteCount() > PlayerState::MaxNameBytes ||
        info.accountId.ByteCount() > PlayerState::MaxAccountIdBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 모두 복사한 뒤에만 바꾼다(실패하면 값이 섞이지 않게).
    Allocator& allocator = accountId_.GetAllocator();
    String accountId(allocator);
    String displayName(allocator);
    String options(allocator);
    String address(allocator);
    if (auto copied = accountId.TryAssign(info.accountId); !copied) {
        return copied;
    }

    if (auto copied = displayName.TryAssign(info.displayName); !copied) {
        return copied;
    }

    if (auto copied = options.TryAssign(info.options); !copied) {
        return copied;
    }

    if (auto copied = address.TryAssign(info.address); !copied) {
        return copied;
    }

    accountId_ = Move(accountId);
    displayName_ = Move(displayName);
    options_ = Move(options);
    address_ = Move(address);
    admin_ = info.admin;
    developer_ = info.developer;
    return Result<void>::Success();
}

LocalPlayer::LocalPlayer(Allocator& allocator) noexcept
    : Player(allocator), subsystems_(allocator), inputSettings_(allocator) {
}

LocalPlayer::~LocalPlayer() noexcept = default;

} // namespace rocks
