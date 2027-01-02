#pragma once

#include <Attenuation/ShapeAttenuationSettings.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Input/MotorValues.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct TickContext;

// 월드의 진동 하나의 번호다. 0은 없음이고, 한 World에서 다시 쓰지 않는다.
using WorldHapticId = uint64;
inline constexpr WorldHapticId InvalidWorldHapticId = 0;

// 월드의 한 자리에서 나는 진동의 값이다(Docs/Design/InputActions 10.4절).
struct WorldHapticSource {
    // 커브 에셋 slot을 비운 효과다. 재생하는 동안 나눠 가진다.
    SharedPtr<const input::HapticEffect> effect;
    // null이면 거리와 상관없이 같은 세기다.
    SharedPtr<const ShapeAttenuationSettings> attenuation;
    Vec3d location;
    Quatd rotation = Quatd::Identity();
    float intensity = 1.0f;
    bool looping = false;
    // 참이면 World의 시간 배율을 무시한다.
    bool ignoreTimeDilation = false;
};

// World 하나에서 재생 중인 진동의 목록이다(UE FForceFeedbackManager — Docs/Design/InputActions
// 10.4절). GameplayWorldSubsystem이 하나 갖고 PreRender 단계마다 Advance를 부른다.
// PlayerController는 자기 자리의 값을 Accumulate로 받아 플레이어의 진동과 합친다.
//
// 재생하는 쪽은 HapticComponent나 GameplayWorldSubsystem의 함수를 쓴다. 컴포넌트의 것은 살아 있는
// 동안 값과 자리를 컴포넌트에서 읽는다.
//
// 할당: Play만 한다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API WorldHapticPlayer {
public:
    explicit WorldHapticPlayer(Allocator& allocator) noexcept;
    WorldHapticPlayer(const WorldHapticPlayer&) = delete;
    WorldHapticPlayer& operator=(const WorldHapticPlayer&) = delete;

    // startTime초 자리부터 재생한다. component는 값을 읽고 끝을 알릴 HapticComponent다(null이면
    // source 그대로 낸다). 오류: 효과 없음, 음수·비유한 startTime, 비유한 자리는 InvalidArgument,
    // 할당 실패.
    Result<WorldHapticId> Play(ObjectHandle component, WorldHapticSource source,
                               float startTime = 0.0f) noexcept;

    // 알림 없이 멈춘다. 없는 번호면 거짓이다.
    bool Stop(WorldHapticId id) noexcept;

    // 컴포넌트가 사라진다: 마지막으로 읽은 자리와 값으로 끝까지 낸다. attenuation은 그때의 감쇠다.
    void Detach(WorldHapticId id, SharedPtr<const ShapeAttenuationSettings> attenuation) noexcept;

    // 모두 알림 없이 멈춘다.
    void Clear() noexcept;

    // 시각을 진행하고, 끝난 것을 하나씩 빼며 컴포넌트에 알린다. 알림 안에서 이 객체의 함수를 불러도
    // 된다.
    void Advance(World& world, const TickContext& context) noexcept;

    // location에 있는 플레이어가 느끼는 네 모터의 값이다(모두 최댓값으로 합친다). 시각은 바꾸지
    // 않는다.
    input::MotorValues Accumulate(World& world, const Vec3d& location) noexcept;

    bool IsPlaying(WorldHapticId id) const noexcept;

    usize Count() const noexcept {
        return playing_.Size();
    }

private:
    struct Playing {
        WorldHapticId id = InvalidWorldHapticId;
        ObjectHandle component;
        WorldHapticSource source;
        float duration = 0.0f;
        double playTime = 0.0;
        // 끝났고 아직 알리지 않았다. 값을 내지 않는다.
        bool finished = false;
    };

    Playing* Find(WorldHapticId id) noexcept;
    // 살아 있는 컴포넌트에서 지금 값을 읽는다(재생 중에 바꾼 필드와 에셋의 새 판도 쓴다).
    // 컴포넌트가 없으면 거짓이고 마지막 값이 남는다.
    static bool Refresh(World& world, Playing& playing) noexcept;

    Array<Playing> playing_;
    WorldHapticId nextId_ = InvalidWorldHapticId + 1;
};

} // namespace rocks
