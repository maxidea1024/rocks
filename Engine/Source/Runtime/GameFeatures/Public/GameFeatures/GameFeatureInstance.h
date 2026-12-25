#pragma once

#include <Gameplay/GameInstance.h>
#include <World/WorldTypes.h>

namespace rocks {

class GameFeatureSubsystem;

// 게임 기능이 보는 게임 하나다(UE의 action이 WorldContext마다 하는 일 — Docs/Design/ModularGameplay
// 6.7절). GameFeatures 모듈이 목록에 올리므로 GameInstanceConfig::moduleSubsystems를 켠 게임은
// 링크만 하면 된다. 엔진에 GameFeatureSubsystem이 없으면 만들지 않는다.
//
// 게임 World를 처음 열 때, 맵의 Actor가 생기기 전에 모든 기능을 시작 상태까지 올린다. 그다음 켜진
// 기능의 action마다 GameFeatureActionRun::OnInstanceAdded와 OnWorldAdded를 부른다. 플레이어가
// 들어오면 OnPlayerJoined를 부른다.
//
// 사용 예(action의 실행 객체):
//   Result<void> OnInstanceAdded(GameFeatureInstance& instance) noexcept override {
//       if (instance.GetNetMode() == NetMode::DedicatedServer) {
//           return Result<void>::Success();
//       }
//       auto* weather = instance.GetSubsystem<WeatherSubsystem>();
//       return weather != nullptr ? weather->AddRain(rain_)
//                                 : Result<void>::Failure(ErrorCode::NotFound);
//   }
//
// 스레드: 게임 스레드 전용이다.
class ROCKS_GAMEFEATURES_API GameFeatureInstance final : public GameInstanceSubsystem {
public:
    GameFeatureInstance() noexcept = default;
    ~GameFeatureInstance() override = default;
    GameFeatureInstance(const GameFeatureInstance&) = delete;
    GameFeatureInstance& operator=(const GameFeatureInstance&) = delete;

    // 목록에 넣는 생성 정보다(moduleSubsystems를 켜지 않은 게임·시험). ActorExtensionSubsystem이
    // 함께 있어야 한다.
    static GameInstanceSubsystemType Type() noexcept;

    // 이 게임의 GameInstance Subsystem이다. 없거나 게임이 끝나는 중이면 null이다. 포인터는
    // OnInstanceRemoved까지 유효하다.
    template <class T>
    T* GetSubsystem() const noexcept {
        static_assert(IsBaseOfV<GameInstanceSubsystem, T>);
        return static_cast<T*>(
            static_cast<GameInstanceSubsystem*>(FindSubsystem(SubsystemKeyOf<T>())));
    }

    // 지금 연 게임 World의 네트워크 모드다.
    NetMode GetNetMode() const noexcept {
        return netMode_;
    }

    // 지금 연 게임 World다. World가 없는 동안(맵 사이, 게임이 끝나는 중)은 null이다.
    World* CurrentWorld() const noexcept {
        return world_;
    }

    Result<void> Initialize(GameInstance& game) noexcept override;
    void Deinitialize(GameInstance& game) noexcept override;
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override;
    void OnWorldClosing(GameInstance& game, World& world) noexcept override;
    void OnPlayerJoined(GameInstance& game, World& world,
                        ObjectHandle playerController) noexcept override;
    void OnInstanceTick(GameInstance& game) noexcept override;

private:
    void* FindSubsystem(SubsystemKey key) const noexcept;
    // World가 객체를 새것으로 바꾸는 가운데 부른다. 게임 코드를 부를 수 없어 표시만 남긴다.
    static uint32 MarkRegenerated(void* owner, ActorRegenerationRemap remap, void* user) noexcept;

    GameFeatureSubsystem* features_ = nullptr;
    // GameInstance를 빌리지 않고 그 Subsystem을 읽는 창이다.
    OuterSubsystemLookup lookup_;
    World* world_ = nullptr;
    NetMode netMode_ = NetMode::Standalone;
    // 게임 World를 열어 기능에 들어갔다.
    bool joined_ = false;
    // 이 World의 객체가 새것이 되었다. 다음 OnInstanceTick이 기능에 알린다.
    bool regenerated_ = false;
};

} // namespace rocks

// 다른 모듈이 GetGameInstanceSubsystem<GameFeatureInstance>(world)로 찾는다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameFeatureInstance, ROCKS_GAMEFEATURES_API)
