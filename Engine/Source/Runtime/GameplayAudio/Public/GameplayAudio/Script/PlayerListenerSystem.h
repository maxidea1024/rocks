#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <World/SceneComponent.h>

namespace rocks {

// Sparks가 플레이어의 듣는 자리를 정하는 World 객체다(UE APlayerController의
// SetAudioListenerOverride 쪽 — Docs/Design/AudioSystem 3.64.6절). C++는 PlayerListenerSubsystem을
// 바로 쓴다.
//
// 편집 World처럼 듣는 플레이어가 없는 World에서는 아무 일도 하지 않고 참이다. 비유한 값과 사라진
// 컴포넌트는 거짓이고 Warning이 남으며, 전에 정한 것이 그대로다. Sparks에서는 비유한 값을 만들 때
// fault이고, 사라진 컴포넌트를 담은 변수는 null로 읽혀 월드 값이 된다.
//
// 사용 예(Sparks — 3인칭 카메라에서 거리는 캐릭터에서 잰다):
//   on Start() {
//       _ = World.System<PlayerListenerSystem>().SetAttenuationOverride(Root, vec3(0, 0, 0));
//   }
ROCKS_CLASS(ScriptType)
class ROCKS_GAMEPLAYAUDIO_API PlayerListenerSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit PlayerListenerSystem(Allocator& allocator) noexcept;
    ~PlayerListenerSystem() noexcept;

    // 듣는 자리를 정한다. attachTo가 있으면 그것을 따라간다: 그 회전에 rotation(도)을 합치고, 합친
    // 회전으로 돌린 location(cm)을 그 자리에 더한다. 없으면 월드 값이다.
    ROCKS_FUNCTION(ScriptCallable)
    bool SetListenerOverride(WeakObjectRef<SceneComponent> attachTo, Vec3d location,
                             Rotator<double> rotation) const noexcept;
    // 플레이어의 시점으로 돌아간다.
    ROCKS_FUNCTION(ScriptCallable) void ClearListenerOverride() const noexcept;
    // 거리 감쇠를 잴 자리를 정한다. attachTo가 있으면 그 자리에 location(cm)을 회전 없이 더한다.
    ROCKS_FUNCTION(ScriptCallable)
    bool SetAttenuationOverride(WeakObjectRef<SceneComponent> attachTo,
                                Vec3d location) const noexcept;
    // 거리도 듣는 자리에서 잰다.
    ROCKS_FUNCTION(ScriptCallable) void ClearAttenuationOverride() const noexcept;
};

} // namespace rocks
