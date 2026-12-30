#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

class TypeRegistry;
class World;

// 조준이 고른 것의 목록이다(UE FGameplayAbilityTargetDataHandle — Docs/Design/Abilities 7.3절).
// 항목은 AbilityTargetActors, HitResult, AbilityTargetLocation이나 게임이 만든 ROCKS_STRUCT다.
// Actor는 약하게 가리킨다.
//
// 사용 예(폭발에 닿은 모두에게 피해를 준다. 능력 안이다):
//   AbilityTargetData targets(world);
//   if (targets.AddActors(overlapped.View(), center)) {
//       (void)ApplyEffectToTargets(targets, damageName);
//   }
//
// 수명: 만든 World보다 오래 두지 못한다. 옮긴 뒤의 원본은 다시 대입하거나 없애기만 한다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API AbilityTargetData {
public:
    explicit AbilityTargetData(World& world) noexcept;

    // 오류: 게임의 항목이 베낄 수 없는 구조체면 Unsupported, 할당 실패.
    Result<AbilityTargetData> TryClone() const noexcept;

    // --- 넣기 ---
    // 실패하면 목록은 그대로다. 오류는 할당 실패다.

    // origin은 고르기 시작한 곳이다(cm).
    Result<void> AddActors(Span<const ObjectHandle> actors,
                           const Optional<Vec3d>& origin = {}) noexcept;

    Result<void> AddHit(const HitResult& hit) noexcept;

    Result<void> AddLocation(const Vec3d& origin, const Vec3d& location) noexcept;

    // 게임이 만든 구조체를 넣는다. 엔진은 거기 든 대상을 모르므로 효과를 적용하거나 거를 때
    // 건너뛴다. item이 쥔 메모리도 World가 끝나기 전에 돌아가야 한다. 오류: 등록되지 않은
    // 구조체면 NotFound, InstancedStruct에 담을 수 없는 구조체면 InvalidArgument, 할당 실패.
    template <class T>
    Result<void> Add(T item) noexcept {
        InstancedStruct<> value;
        if (auto made = value.template Emplace<T>(*types_, *allocator_); !made) {
            return made;
        }

        *value.template Get<T>() = Move(item);
        return Add(Move(value));
    }

    Result<void> Add(InstancedStruct<>&& item) noexcept;

    // --- 읽기 ---

    usize Size() const noexcept {
        return items_.Size();
    }

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    // index번째 항목이다. 없는 번호이거나 T가 아니면 null이다.
    //
    // 사용 예:
    //   if (const HitResult* hit = data.Find<HitResult>(0)) { SpawnSparks(hit->impactPoint); }
    template <class T>
    const T* Find(usize index) const noexcept {
        return index < items_.Size() ? items_[index].template Get<T>() : nullptr;
    }

    // index번째 항목이 고른 자리다(cm, UE GetEndPoint). 맞은 자리나 AbilityTargetLocation이
    // 아니거나 없는 번호면 비었다.
    //
    // 사용 예(고른 자리에 포탑을 세운다):
    //   const Optional<Vec3d> place = data.TargetLocation(0);
    //   if (place.HasValue()) {
    //       (void)SpawnActor(turret, Transform(Quatd::Identity(), place.Value(), Vec3d::One()));
    //   }
    Optional<Vec3d> TargetLocation(usize index) const noexcept;

    // 모든 항목이다. 넣거나 옮길 때까지 유효하다.
    Span<const InstancedStruct<>> Items() const noexcept {
        return items_.View();
    }

private:
    AbilityTargetData(TypeRegistry& types, Allocator& allocator) noexcept;

    TypeRegistry* types_;
    Allocator* allocator_;
    Array<InstancedStruct<>> items_;
};

} // namespace rocks
