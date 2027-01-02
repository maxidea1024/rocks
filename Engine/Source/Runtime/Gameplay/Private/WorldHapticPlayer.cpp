#include <Attenuation/ShapeAttenuation.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/WorldHapticPlayer.h>
#include <World/World.h>

// 월드의 진동 목록이다(Docs/Design/InputActions 10.4·10.5절 — UE ForceFeedbackComponent.cpp
// FForceFeedbackManager::Tick·Update, UForceFeedbackComponent::Advance·Update).
namespace rocks {

WorldHapticPlayer::WorldHapticPlayer(Allocator& allocator) noexcept : playing_(allocator) {
}

WorldHapticPlayer::Playing* WorldHapticPlayer::Find(WorldHapticId id) noexcept {
    for (Playing& playing : playing_) {
        if (playing.id == id) {
            return &playing;
        }
    }

    return nullptr;
}

Result<WorldHapticId> WorldHapticPlayer::Play(ObjectHandle component, WorldHapticSource source,
                                              float startTime) noexcept {
    if (!source.effect || !math::IsFinite(startTime) || startTime < 0.0f ||
        !source.location.IsFinite()) {
        return Result<WorldHapticId>::Failure(ErrorCode::InvalidArgument);
    }

    Playing playing;
    playing.id = nextId_;
    playing.component = component;
    playing.duration = source.effect->Duration();
    playing.source = Move(source);
    playing.playTime = startTime;
    if (auto added = playing_.TryPushBack(Move(playing)); !added) {
        return Result<WorldHapticId>::Failure(added.Error());
    }

    return Result<WorldHapticId>::Success(nextId_++);
}

bool WorldHapticPlayer::Stop(WorldHapticId id) noexcept {
    for (usize index = 0; index < playing_.Size(); ++index) {
        if (playing_[index].id == id) {
            (void)playing_.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

void WorldHapticPlayer::Detach(WorldHapticId id,
                               SharedPtr<const ShapeAttenuationSettings> attenuation) noexcept {
    if (Playing* playing = Find(id)) {
        playing->component = {};
        playing->source.attenuation = Move(attenuation);
    }
}

void WorldHapticPlayer::Clear() noexcept {
    playing_.Clear();
}

bool WorldHapticPlayer::IsPlaying(WorldHapticId id) const noexcept {
    for (const Playing& playing : playing_) {
        if (playing.id == id) {
            return !playing.finished;
        }
    }

    return false;
}

bool WorldHapticPlayer::Refresh(World& world, Playing& playing) noexcept {
    if (playing.component.IsNull()) {
        return false;
    }

    const input::HapticEffect* before = playing.source.effect.Get();
    const bool alive =
        world
            .With<HapticComponent>(playing.component,
                                   [&playing](const HapticComponent& component) noexcept {
                                       component.ReadPlayingSource(playing.source);
                                   })
            .IsOk();
    if (playing.source.effect.Get() != before) {
        playing.duration = playing.source.effect->Duration();
    }

    return alive;
}

void WorldHapticPlayer::Advance(World& world, const TickContext& context) noexcept {
    for (Playing& playing : playing_) {
        const bool alive = Refresh(world, playing);
        playing.playTime +=
            playing.source.ignoreTimeDilation ? context.unscaledDeltaSeconds : context.deltaSeconds;
        // 컴포넌트가 World 모르게 사라졌으면 반복을 멈출 쪽이 없다.
        const bool repeats = playing.source.looping && playing.duration != 0.0f &&
                             (alive || playing.component.IsNull());
        playing.finished = static_cast<float>(playing.playTime) > playing.duration && !repeats;
    }

    // 알림이 목록을 바꿀 수 있어 하나마다 처음부터 찾는다. 새로 넣은 것은 끝난 것이 아니다.
    usize index = 0;
    while (index < playing_.Size()) {
        if (!playing_[index].finished) {
            ++index;
            continue;
        }

        const WorldHapticId id = playing_[index].id;
        const ObjectHandle component = playing_[index].component;
        (void)playing_.TryRemoveAt(index);
        if (!component.IsNull()) {
            (void)world.With<HapticComponent>(
                component, [id](HapticComponent& value) noexcept { value.OnPlaybackFinished(id); });
        }

        index = 0;
    }
}

input::MotorValues WorldHapticPlayer::Accumulate(World& world, const Vec3d& location) noexcept {
    input::MotorValues values;
    for (Playing& playing : playing_) {
        if (playing.finished) {
            continue;
        }

        float attenuation = 1.0f;
        if (Refresh(world, playing)) {
            (void)world.With<HapticComponent>(playing.component,
                                              [&](const HapticComponent& component) noexcept {
                                                  attenuation = component.AttenuationAt(location);
                                              });
        } else if (playing.source.attenuation) {
            attenuation =
                EvaluateShapeAttenuation(playing.source.attenuation->View(), location,
                                         playing.source.location, playing.source.rotation, 1.0f);
        }

        const float strength = playing.source.intensity * attenuation;
        // 비유한 세기도 여기서 빠진다.
        if (!(strength > 0.0f) || !math::IsFinite(strength)) {
            continue;
        }

        // UE GetValues: PlayTime - Duration * Floor(PlayTime / Duration). 길이 0은 0이다.
        const float time = static_cast<float>(playing.playTime);
        const float duration = playing.duration;
        const float evaluated =
            duration > 0.0f ? time - duration * math::Floor(time / duration) : 0.0f;
        playing.source.effect->AccumulateValues(evaluated, values, strength);
    }

    return values;
}

} // namespace rocks
