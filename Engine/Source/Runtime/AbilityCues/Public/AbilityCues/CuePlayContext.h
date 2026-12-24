#pragma once

#include <Abilities/AbilityCueEvent.h>
#include <Abilities/AbilityCueParameters.h>
#include <AbilityCues/CuePlace.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

class World;

namespace detail {
class AbilityCuePlayer;
struct QueuedAbilityCue;
} // namespace detail

// 연출 항목이 낼 때 받는 것이다(Docs/Design/Abilities 8.4절). CueRuntimeElement::Play가 끝나면
// 사라진다.
//
// 사용 예(대상을 따라다니는 빛을 켠다):
//   Result<void> LightRuntime::Play(CuePlayContext& context) const noexcept {
//       auto light = SpawnLight(context.GetWorld(), context.Place());
//       if (!light) {
//           return Result<void>::Failure(light.Error());
//       }
//
//       return context.StopWith([light = light.Value()](World& world) noexcept {
//           (void)world.DestroyActor(light);
//       });
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITYCUES_API CuePlayContext {
public:
    using StopFunction = Function<void(World&)>;

    CuePlayContext(const CuePlayContext&) = delete;
    CuePlayContext& operator=(const CuePlayContext&) = delete;

    World& GetWorld() const noexcept {
        return world_;
    }

    AbilityCueEvent Event() const noexcept;
    // 보낸 신호의 태그다. 에셋이 맡은 태그의 하위 태그일 수 있다.
    tags::TagId Tag() const noexcept;
    // 이 항목이 든 AbilityCue 에셋이다.
    AssetId Cue() const noexcept;
    // 신호를 보낸 AbilitySystemComponent와 그 몸 Actor다. 이미 사라졌을 수 있다.
    ObjectHandle Component() const noexcept;
    ObjectHandle Target() const noexcept;
    const AbilityCueParameters& Parameters() const noexcept;

    const CuePlace& Place() const noexcept {
        return place_;
    }

    // 붙어 있는 동안 켜 두는 목록(loop)인지다. 이때만 StopWith를 쓴다.
    bool IsLoop() const noexcept {
        return stops_ != nullptr;
    }

    // 켠 것을 끄는 함수를 맡긴다. 신호가 떨어지거나 대상이 사라지거나 World가 끝날 때 한 번
    // 부른다. 대상과 켠 것이 이미 사라진 뒤일 수 있으므로 약한 handle로 쥔다. 맡지 못하면 stop을
    // 바로 불러 끄고 오류를 돌려준다. 오류: loop가 아니면 InvalidArgument, 할당 실패.
    template <class Callable>
    Result<void> StopWith(Callable&& stop) noexcept {
        if (stops_ == nullptr) {
            stop(world_);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto reserved = stops_->TryEnsureCapacity(stops_->Size() + 1); !reserved) {
            stop(world_);
            return reserved;
        }

        auto kept = StopFunction::TryCreate(stops_->GetAllocator(), Forward<Callable>(stop));
        if (!kept) {
            // 만들지 못하면 stop은 그대로다.
            stop(world_);
            return Result<void>::Failure(kept.Error());
        }

        return stops_->TryPushBack(Move(kept.Value()));
    }

private:
    friend class detail::AbilityCuePlayer;

    CuePlayContext(World& world, const detail::QueuedAbilityCue& cue, AssetId asset,
                   const CuePlace& place, Array<StopFunction>* stops) noexcept
        : world_(world), cue_(cue), asset_(asset), place_(place), stops_(stops) {
    }

    World& world_;
    const detail::QueuedAbilityCue& cue_;
    AssetId asset_;
    const CuePlace& place_;
    // 켠 것을 끄는 함수를 맡는 곳이다. loop가 아니면 null이다.
    Array<StopFunction>* stops_;
};

} // namespace rocks
