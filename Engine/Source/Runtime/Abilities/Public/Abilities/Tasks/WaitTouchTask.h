#pragma once

#include <Abilities/AbilityTargetFilter.h>
#include <Abilities/AbilityTask.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

class PrimitiveComponent;

namespace detail {
class AbilityTargetSieve;
} // namespace detail

// 몸 Actor가 무엇에 닿기를 기다린다(UE UAbilityTask_WaitOverlap — Docs/Design/Abilities 7.2절).
// 새로 닿은 것만 듣는다. 시작할 때 이미 겹쳐 있던 것은 PrimitiveComponent::OverlappingComponents로
// 본다. 겹침은 Actor가 Playing이 된 때부터 센다.
//
// 사용 예(돌진하다 처음 부딪친 적을 넘어뜨린다):
//   AbilityTargetFilter enemies;
//   enemies.self = AbilityTargetSelf::ExceptSelf;
//   enemies.requiredClass = ClassRef<Actor>::Of<Monster>();
//   (void)WaitTouchTask::Start(*this, {.filter = enemies}, [this](const HitResult& hit) noexcept {
//       (void)ApplyEffectTo(hit.actor, knockdownName);
//       (void)End();
//   });
class ROCKS_ABILITIES_API WaitTouchTask final : public AbilityTask {
public:
    // hit의 actor와 component는 늘 상대다. hit는 부르는 동안만 유효하다. 쓸고 가다 닿은 것이 아니면
    // actor와 component, 상대 컴포넌트의 자리인 location과 impactPoint만 채운다. OverlapEnded는 늘
    // 그렇다.
    using Callback = Function<void(const HitResult& hit)>;

    enum class When : uint8 {
        // 겹치기 시작했다.
        OverlapBegan,
        // 겹침이 끝났다. 상대가 사라져서 끝난 것도 듣는다. 몸이 사라져서 끝난 것은 듣지 않는다.
        OverlapEnded,
        // 부딪쳤다. 시뮬레이션하는 몸이면 닿아 있는 동안 스텝마다 온다.
        Hit,
    };

    struct Options {
        When when = When::OverlapBegan;
        // 들을 PrimitiveComponent다. null이면 몸 Actor의 루트이고, 루트가 PrimitiveComponent가
        // 아니면 몸 Actor의 첫 PrimitiveComponent다.
        ObjectHandle component{};
        // 들을 상대다. 자신은 시작할 때의 몸 Actor다. unique면 같은 Actor를 한 번만 듣는다.
        AbilityTargetFilter filter{};
        // 참이면 한 번 듣고 끝난다.
        bool once = true;
    };

    // 오류: 들을 PrimitiveComponent가 없으면 NotFound, component가 PrimitiveComponent가 아니면
    // TypeMismatch, filter의 것은 FilterAbilityTargets와 같고, 나머지는 AbilityTask::StartNew와
    // 같다.
    template <class Call>
    static Result<SharedPtr<WaitTouchTask>> Start(Ability& ability, const Options& options,
                                                  Call&& function) noexcept {
        return StartNew<WaitTouchTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitTouchTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;
    ~WaitTouchTask() noexcept override;

    StringView DebugName() const noexcept override {
        return "WaitTouchTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;

    Result<DelegateHandle> Subscribe(PrimitiveComponent& component) noexcept;
    void Unsubscribe(PrimitiveComponent& component) noexcept;
    // other의 자리다. 이미 사라졌으면 듣는 컴포넌트의 자리다.
    Vec3d LocationOf(World& world, ObjectHandle other) const noexcept;
    // hit가 null이면 상대만 안다.
    void OnTouch(ObjectHandle actor, ObjectHandle component, const HitResult* hit) noexcept;

    Callback callback_;
    Options options_;
    SharedPtr<detail::AbilityTargetSieve> sieve_;
    // 듣는 컴포넌트와 등록이다.
    ObjectHandle component_{};
    DelegateHandle subscription_{};
    // 더 듣지 않는다. 한 번만 듣는 task의 함수가 또 닿게 해도 다시 부르지 않는다.
    bool closed_ = false;
};

} // namespace rocks
