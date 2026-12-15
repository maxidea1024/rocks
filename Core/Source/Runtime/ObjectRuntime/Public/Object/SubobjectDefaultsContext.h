#pragma once

#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/TypeLease.h>

namespace rocks {

class ConstructionContext;
class TypeRegistry;

// 소유 클래스가 선언 subobject에 기본값을 주는 문맥이다(UE 생성자의 CreateDefaultSubobject 뒤
// 설정에 대응 — Docs/Design/Prefab 10.2절). 소유 클래스의 static InitSubobjectDefaults가 받는다.
// 두 모드가 같은 함수를 쓴다: instancing(ConstructionContext::CreateDeclaredSubobjects — staged
// 소유 객체·subobject)과 기록(subobject 기본값 레코드 — Registry 밖 임시 인스턴스, PF1c). 어느
// 모드든 World 장부 밖이다 — 값만 설정하고 Registry·World·다른 객체를 건드리지 않는다(생성자
// 결정성 계약과 같다, 두 번 실행한 인코딩이 같아야 한다).
//
// 수명: 그 hook 호출 동안만 유효하다(보관하지 않는다).
//
// 손 함수표 hook(Sparks 클래스 — Docs/Design/ExternalFieldStorage.ko.md XF-D37)은 멤버 포인터가
// 없으므로 DeclaringType()으로 자기 문맥을 찾고 IndexOf로 항목을 고른 뒤, instancing 모드면
// PathTarget::Staged(*Transaction(), SubobjectHandle(index))에 경로로 쓴다(기록 모드는
// Transaction()이 null이다 — 쓸 수 없으면 Unsupported를 돌려준다: 그 소유 클래스는 선언 subobject
// 레코드가 없다(ClassDefaultsReason::SubobjectHookUnsupported). Registry 밖 subobject에 경로로
// 쓰려면 PathTarget::Raw(*Subobject(index), 그 lease)다).
//
// 사용 예(파생 클래스가 상속 subobject와 자기 subobject를 덮는다 — protected 필드의 멤버 포인터는
// 자기 클래스 이름으로 만든다):
//   Result<void> Lamp::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
//       if (auto bulb = context.With(&Lamp::bulb_, [](PointLightComponent& light) noexcept {
//               light.SetMobility(ComponentMobility::Stationary);
//               return Result<void>::Success();
//           });
//           !bulb) {
//           return bulb;
//       }
//
//       return context.With(&Lamp::shade_, [](StaticMeshComponent& mesh) noexcept {
//           mesh.SetCastShadow(false);
//           return Result<void>::Success();
//       });
//   }
class ROCKS_OBJECTRUNTIME_API SubobjectDefaultsContext {
public:
    // owner는 소유 객체, ownerType은 그 타입 lease(펼친 subobject 표·연산), subobjects는 표 순서의
    // subobject 객체다(크기 = 표 크기). 셋 다 이 문맥보다 오래 산다.
    // transaction·handles는 instancing 모드의 트랜잭션과 표 순서의 subobject handle이다(기록 모드는
    // null·빈 span). subobjectTypes는 기록 모드에서 임시 subobject를 만든 표 순서 lease다(문맥보다
    // 오래 산다 — 기록 모드는 반드시 넘긴다: 없으면 SubobjectType을 쓰는 hook이 실패한다,
    // instancing 모드는 빈 span).
    SubobjectDefaultsContext(Object& owner, const TypeLease& ownerType,
                             Span<Object* const> subobjects,
                             ConstructionContext* transaction = nullptr,
                             Span<const ObjectHandle> handles = {},
                             Span<const TypeLease> subobjectTypes = {}) noexcept;

    SubobjectDefaultsContext(const SubobjectDefaultsContext&) = delete;
    SubobjectDefaultsContext& operator=(const SubobjectDefaultsContext&) = delete;

    // field(소유 클래스의 Subobject 필드 멤버 포인터 — base 필드도 된다)가 가리키는 subobject로
    // fn(T&) → Result<void>를 부르고 그 결과를 돌려준다.
    //
    // 오류: 소유 객체가 Owner가 아님, field가 선언 subobject 필드가 아님 — InvalidArgument(fn을
    // 부르지 않는다).
    template <class Owner, class T, class F>
    Result<void> With(ObjectRef<T> Owner::* field, F&& fn) noexcept {
        static_assert(
            IsBaseOfV<Object, Owner> && IsBaseOfV<Object, T>,
            "SubobjectDefaultsContext::With takes an ObjectRef member of an Object class");
        if (!ownerType_.IsNativeA(NativeTypeKey<Owner>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Owner& owner = static_cast<Owner&>(owner_);
        const usize index = FindIndex(&(owner.*field));
        if (index == NoIndex || subobjects_[index] == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 표의 생성 타입은 필드의 T 또는 그 파생이다(상속 항목의 SubobjectClass 교체 — MetaCompiler
        // RMC3002·등록 검사, Docs/Design/Prefab 10.2·16.40절).
        return fn(static_cast<T&>(*subobjects_[index]));
    }

    // With와 같되 subobject를 필드 T의 파생 U로 넘긴다(상속 subobject를 SubobjectClass로 바꾼
    // 클래스가 교체 형의 필드에 기본값을 준다 — UE SetDefaultSubobjectClass 뒤 생성자 설정 대응,
    // Docs/Design/Prefab 16.40절).
    //
    // 오류: 소유 객체가 Owner가 아님, field가 선언 subobject 필드가 아님, 실제 생성 형(펼친 표 항목
    // 형)이 U의 파생이 아님(예: 교체하지 않은 클래스) — InvalidArgument(fn을 부르지 않는다).
    //
    // 사용 예:
    //   return context.With<CrowdFollowingComponent>(
    //       &CrowdAiController::pathFollowing, [](CrowdFollowingComponent& crowd) noexcept {
    //           crowd.SetCrowdSeparation(true, false);
    //           return Result<void>::Success();
    //       });
    template <class U, class Owner, class T, class F>
    Result<void> With(ObjectRef<T> Owner::* field, F&& fn) noexcept {
        static_assert(IsBaseOfV<Object, Owner> && IsBaseOfV<Object, T> && IsBaseOfV<T, U>,
                      "SubobjectDefaultsContext::With<U> takes an ObjectRef<T> member and a U "
                      "derived from T");
        if (!ownerType_.IsNativeA(NativeTypeKey<Owner>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Owner& owner = static_cast<Owner&>(owner_);
        const usize index = FindIndex(&(owner.*field));
        if (index == NoIndex || subobjects_[index] == nullptr ||
            !ownerType_.SubobjectIsNativeA(index, NativeTypeKey<U>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return fn(static_cast<U&>(*subobjects_[index]));
    }

    // IndexOf가 찾지 못했다는 표지다.
    static constexpr usize NoIndex = NumericLimits<usize>::Max();

    // 소유 객체다.
    Object& Owner() const noexcept {
        return owner_;
    }

    // 소유 객체의 타입 lease(가장 파생된 타입 — 펼친 표)다.
    const TypeLease& OwnerType() const noexcept {
        return ownerType_;
    }

    // 지금 부르는 hook을 가진 base 사슬 클래스의 lease다(자기 선언 항목을 고르는 손 함수표 hook이
    // 자기 문맥 — 예: Ops().externalInstance.context — 을 찾는다).
    const TypeLease& DeclaringType() const noexcept {
        return *declaring_;
    }

    // SubobjectGuid id인 펼친 표 항목 번호다. 없으면 NoIndex.
    usize IndexOf(Guid id) const noexcept;

    // 펼친 표 index의 subobject 객체다(범위 밖이면 nullptr).
    Object* Subobject(usize index) const noexcept;

    // instancing 모드의 트랜잭션이다(기록 모드면 nullptr).
    ConstructionContext* Transaction() const noexcept {
        return transaction_;
    }

    // instancing 모드에서 펼친 표 index의 staged subobject handle이다(기록 모드·범위 밖이면 null).
    ObjectHandle SubobjectHandle(usize index) const noexcept;

    // 기록 모드에서 펼친 표 index의 임시 subobject를 만든 타입 lease다(PathTarget::Raw에 넘긴다 —
    // 다시 얻으면 그 사이 등록된 다른 revision일 수 있다). instancing 모드·범위 밖이면 nullptr.
    const TypeLease* SubobjectType(usize index) const noexcept;

    // ApplySubobjectDefaults가 hook마다 사슬 클래스를 정한다(hook은 부르지 않는다).
    void SetDeclaringType(const TypeLease& declaring) noexcept {
        declaring_ = &declaring;
    }

private:
    // field(소유 필드 주소)에 맞는 펼친 표 항목 번호다(subobject 객체가 있는 범위). 없으면 NoIndex.
    usize FindIndex(const void* field) const noexcept;

    Object& owner_;
    const TypeLease& ownerType_;
    const TypeLease* declaring_;
    Span<Object* const> subobjects_;
    ConstructionContext* transaction_;
    Span<const ObjectHandle> handles_;
    Span<const TypeLease> subobjectTypes_;
};

class TypeRegistry;

// ownerType 소유 클래스의 base 사슬 InitSubobjectDefaults를 가장 먼 base부터 부른다(Docs/Design/
// Prefab 10.2절 — instancing·기록 두 모드가 쓴다). subobjects는 펼친 표 순서의 subobject 객체다.
// transaction·handles는 instancing 모드의 트랜잭션과 표 순서 handle이다(기록 모드는 null·빈 span —
// SubobjectDefaultsContext::Transaction·SubobjectHandle). subobjectTypes는 기록 모드의 표 순서
// lease다(기록 모드는 반드시 — SubobjectDefaultsContext::SubobjectType).
// 오류: 사슬이 MaxSubobjectOwnerDepth보다 깊음 CapacityExceeded, base 타입 조회 오류, hook이 돌려준
// 오류.
ROCKS_OBJECTRUNTIME_API Result<void>
ApplySubobjectDefaults(TypeRegistry& types, const TypeLease& ownerType, Object& owner,
                       Span<Object* const> subobjects, ConstructionContext* transaction = nullptr,
                       Span<const ObjectHandle> handles = {},
                       Span<const TypeLease> subobjectTypes = {}) noexcept;

} // namespace rocks
