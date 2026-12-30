#pragma once

#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <StateTree/Execution/StateTreeObjectHome.h>
#include <StateTree/Execution/StateTreeObjectState.h>

namespace rocks {

class ObjectRegistry;

// 노드가 객체를 확인하는 길이다(Docs/Design/StateTree 11.11절 SRD104). StateTree 모듈은 World를
// 모르므로 tree를 돌리는 쪽이 실행 문맥에 준다.
//
// 사용 예:
//   const StateTreeObjectAccess objects(registry, access);
//   StateTreeExecutionContext context(data, tags);
//   context.SetObjectAccess(&objects);
//   context.Start();
//
// 스레드: registry를 가진 쪽 스레드 전용이다. registry는 이 값보다 오래 살아야 한다.
class ROCKS_STATETREE_API StateTreeObjectAccess {
public:
    StateTreeObjectAccess(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    virtual ~StateTreeObjectAccess() noexcept = default;

    StateTreeObjectAccess(const StateTreeObjectAccess&) = delete;
    StateTreeObjectAccess& operator=(const StateTreeObjectAccess&) = delete;

    // 이 접근이 대신하는 주인이다(UE 문맥의 Owner). 없으면 빈 handle이다. 실행 사건과 14.4절의
    // 검사가 쓴다.
    virtual ObjectHandle Owner() const noexcept {
        return ObjectHandle{};
    }

    // 객체의 상태다. 거부는 Error를 남긴다. 파생 클래스가 Alive를 더 좁힐 수 있다.
    virtual StateTreeObjectState Inspect(ObjectHandle object) const noexcept;

    // 객체가 살아 있는지다. 거부되면 거짓이다.
    bool IsValid(ObjectHandle object) const noexcept {
        return Inspect(object) == StateTreeObjectState::Alive;
    }

    // 객체가 살아 있고 클래스가 classType이거나 그 파생인지다. 거부되면 거짓이다.
    bool IsA(ObjectHandle object, TypeId classType) const noexcept;

    // 같은 객체이거나 둘 다 없는지다(UE의 참조는 사라진 객체를 null로 본다). 어느 쪽이든 거부되면
    // 모르는 것이라 거짓이다.
    bool AreSame(ObjectHandle left, ObjectHandle right) const noexcept;

    // Soft 참조가 가리키는 객체다. 로드하지 않는다. 이미 로드된 것이 아니면 빈 handle이다(UE
    // FSoftObjectPtr::Get). 기본은 늘 비어 있다. 에셋 로더를 아는 파생 클래스가 준다. 오류: 할당
    // 실패.
    virtual Result<ObjectHandle> FindLoaded(const SoftObjectRef<Object>& reference) const noexcept {
        static_cast<void>(reference);
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    // object를 가리키는 Soft 참조를 out에 쓴다. 빈 handle이면 null 참조다. 오류: 패키지 밖 객체면
    // NotFound, 접근의 오류, 할당 실패. 실패하면 out은 그대로다.
    virtual Result<void> MakeSoftReference(ObjectHandle object,
                                           SoftObjectRef<Object>& out) const noexcept;

    // object의 필드를 view로 빌린다. 객체가 없는 것으로 볼지는 부르는 쪽이 IsValid로 먼저 묻는다.
    // expected와 오류는 ObjectFieldView::Open과 같다.
    //
    // 사용 예:
    //   ObjectFieldView view(allocator);
    //   if (objects.IsValid(actor) && objects.OpenField(view, actor, classType, field)) { ... }
    Result<void> OpenField(ObjectFieldView& view, ObjectHandle object, TypeId classType,
                           const Guid& field,
                           const ObjectFieldShape* expected = nullptr) const noexcept;

    // 파생 클래스가 더 주는 것이다(없으면 nullptr — Docs/Design/StateTree 12.2절). 노드가
    // StateTreeBuildContext::RequireObjectService<T>로 바라면 그것이 없는 실행은 시작하지 못한다.
    //
    // 사용 예(노드 콜백):
    //   const MyAccess& mine = *context.ObjectAccess()->FindService<MyAccess>();
    template <class T>
    const T* FindService() const noexcept {
        return static_cast<const T*>(FindServiceByKey(TypeKeyOf<T>()));
    }

    // key 서비스의 주소다. 파생 클래스는 자기가 주는 형식의 열쇠에 그 형식의 주소를 돌려준다.
    virtual const void* FindServiceByKey(const void* key) const noexcept {
        static_cast<void>(key);
        return nullptr;
    }

protected:
    // object가 든 registry다. 기본은 생성자가 받은 것이다. 다른 registry의 객체도 다루는 파생
    // 클래스가 바꾼다. 어느 registry의 것도 아니면 기본을 준다(그 뒤의 접근이 없는 객체로 본다).
    virtual StateTreeObjectHome HomeOf(ObjectHandle object) const noexcept {
        static_cast<void>(object);
        return {&registry_, access_};
    }

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
};

} // namespace rocks
