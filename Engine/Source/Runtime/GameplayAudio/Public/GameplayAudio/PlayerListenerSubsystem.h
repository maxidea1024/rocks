#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

// 플레이어의 시점을 프레임마다 World 오디오의 듣는 자리에 넣는
// Subsystem이다(Docs/Design/AudioSystem 3.64절 — UE UGameViewportClient::Draw의 리스너 몫과
// APlayerController의 audio listener override).
//
// 듣는 자리는 화면에 그리는 시점과 같다(CameraDirector::OutputView). 화면용 시점(디버그 카메라)도
// 따라가고, pause 중에도 넣는다. 로컬 플레이어가 없으면 아무것도 넣지 않아, 게임이
// AudioWorldSubsystem::SetListener로 직접 넣은 값이 남는다.
//
// 사용 예(3인칭 게임 — 방향은 카메라로 듣고 거리는 캐릭터에서 잰다):
//   auto* listener = world.GetSubsystem<PlayerListenerSubsystem>();
//   (void)listener->SetAttenuationOverride(characterRoot, Vec3d());
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class ROCKS_GAMEPLAYAUDIO_API PlayerListenerSubsystem final : public WorldSubsystem {
public:
    // World Subsystem 목록에 넣을 생성 정보다(이름 "PlayerListener"). Game과 Tryout World에만 선다.
    static WorldSubsystemType Type() noexcept;

    // 듣는 자리를 정한다(UE SetAudioListenerOverride). attachTo가 있으면 그 SceneComponent를
    // 따라간다: 회전은 그 회전에 rotation을 합친 것이고, 자리는 location(cm)을 합친 회전으로 돌려
    // 더한 것이다. attachTo가 null이면 월드 값이다. 컴포넌트가 사라지면 정한 것을 지우고 플레이어의
    // 시점으로 돌아간다(Warning 한 번). 늦어도 다음 프레임에 들린다. 오류: 비유한 값, 이 World의
    // 살아 있는 SceneComponent가 아닌 attachTo는 InvalidArgument이고 전에 정한 것이 남는다.
    Result<void> SetListenerOverride(ObjectHandle attachTo, const Vec3d& location,
                                     const Rotator<double>& rotation) noexcept;
    void ClearListenerOverride() noexcept;

    bool HasListenerOverride() const noexcept {
        return listener_.isSet;
    }

    // 거리 감쇠를 잴 자리를 정한다(UE SetAudioListenerAttenuationOverride). 방향은 그대로 듣는
    // 자리에서 듣는다. attachTo가 있으면 그 자리에 location(cm)을 회전 없이 더하고, null이면 월드
    // 값이다. 컴포넌트가 사라졌을 때와 오류는 SetListenerOverride와 같다.
    Result<void> SetAttenuationOverride(ObjectHandle attachTo, const Vec3d& location) noexcept;
    void ClearAttenuationOverride() noexcept;

    bool HasAttenuationOverride() const noexcept {
        return attenuation_.isSet;
    }

    Result<void> Initialize(World& world) noexcept override;
    void PostInitialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;
    void OnTickFunction(World& world, uint8 function, const TickContext& context) noexcept override;

private:
    // 정한 자리다.
    struct Override {
        bool isSet = false;
        ObjectHandle attachTo;
        Vec3d location;
        Quatd rotation = Quatd::Identity();
    };

    // 듣는 자리 하나다.
    struct Place {
        Vec3d location;
        Quatd rotation = Quatd::Identity();
    };

    // 재생성으로 컴포넌트가 새 객체가 되면 따라간다.
    static uint32 Remap(void* owner, ActorRegenerationRemap remap, void* user) noexcept;
    // 첫 로컬 플레이어의 시점이다. 플레이어나 시점이 없으면 거짓이다.
    static bool FindPlayerView(World& world, Place& place) noexcept;
    // 정한 자리를 월드 값으로 바꾼다. 따라가던 컴포넌트가 사라졌으면 지우고 거짓이다.
    static bool ResolveOverride(World& world, Override& wanted, bool rotates, const char* name,
                                Place& place) noexcept;
    // 따라가던 컴포넌트가 사라진 자리를 지우고 Warning을 남긴다.
    static void EndOverride(Override& wanted, const char* name) noexcept;
    Result<void> MakeOverride(ObjectHandle attachTo, const Vec3d& location, const Quatd& rotation,
                              Override& target) noexcept;

    World* world_ = nullptr;
    Override listener_;
    Override attenuation_;
    // 감쇠 자리를 넣어 두었다. 지우면 다음 프레임에 비운다.
    bool sentAttenuation_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlayerListenerSubsystem, ROCKS_GAMEPLAYAUDIO_API)
