#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <WorldConditions/WorldConditionContextLayout.h>
#include <WorldConditions/WorldConditionDataRef.h>
#include <WorldConditions/WorldConditionInvalidator.h>
#include <WorldConditions/WorldConditionLimits.h>

namespace rocks {

class ObjectRegistry;
class WorldConditionState;
class WorldConditionStateMemory;

// 식을 평가할 때 조건이 읽는 값들이다(UE FWorldConditionContextData·FWorldConditionContext —
// Docs/Design/SmartObject 2.4절). 부르는 동안 스택에 두고 채운 뒤 같은 layout으로 만든 식들에
// 넘긴다. 값은 빌리기만 한다. 할당하지 않는다.
//
// 사용 예:
//   WorldConditionContext context(objects, access, layout);
//   context.SetObject("UserActor", user);
//   context.SetService(smartObjects);
//   if (state.IsTrue(context)) { ... }
class ROCKS_WORLDCONDITIONS_API WorldConditionContext {
public:
    // objects는 문맥 객체가 사는 Registry다. objects와 layout은 이 문맥보다 오래 살아야 한다.
    WorldConditionContext(ObjectRegistry& objects, const ObjectAccessContext& access,
                          const WorldConditionContextLayout& layout) noexcept
        : objects_(objects), access_(access), layout_(layout) {
    }

    WorldConditionContext(const WorldConditionContext&) = delete;
    WorldConditionContext& operator=(const WorldConditionContext&) = delete;

    // 이름이 name인 객체 값을 넣는다. 빈 handle은 값을 지운다. 객체가 없거나 그
    // 클래스가 아니면 앞 값을 지우고 거짓이다. 그런 이름이 없거나 서술이 클래스가 아니면 그대로
    // 두고 거짓이다.
    bool SetObject(StringView name, ObjectHandle object) noexcept;
    bool SetObject(WorldConditionDataRef data, ObjectHandle object) noexcept;

    // 이름이 name인 struct 값을 넣는다. value는 부르는 동안 유효해야 하고 nullptr은 값을 지운다.
    // 형식이 서술과 다르면 앞 값을 지우고 거짓이다. 그런 이름이 없거나 서술이 struct가 아니면
    // 그대로 두고 거짓이다.
    bool SetStruct(StringView name, TypeId type, const void* value) noexcept;
    bool SetStruct(WorldConditionDataRef data, TypeId type, const void* value) noexcept;

    template <class T>
    bool SetStruct(StringView name, const T& value) noexcept {
        return SetStruct(name, TypeIdOf<T>(), &value);
    }

    // 객체 값이다. 넣지 않았거나 빈 번호면 빈 handle이다.
    ObjectHandle FindObject(WorldConditionDataRef data) const noexcept;

    // struct 값이다. 넣지 않았거나 빈 번호거나 형식이 다르면 nullptr이다.
    const void* FindStruct(WorldConditionDataRef data, TypeId type) const noexcept;

    template <class T>
    const T* FindStruct(WorldConditionDataRef data) const noexcept {
        return static_cast<const T*>(FindStruct(data, TypeIdOf<T>()));
    }

    // 리플렉션하지 않는 형식을 조건에 준다(World·subsystem 등). 같은 형식을 다시 넣으면 바뀐다.
    // WorldConditionMaxServices를 넘으면 Error 뒤 거짓이다. 다른 모듈의 조건이 찾는 형식은 그 공개
    // 헤더에 ROCKS_DECLARE_NATIVE_TYPE_KEY가 있어야 한다(Core/TypeKey.h). 없으면 모듈마다 열쇠가
    // 달라 찾지 못한다.
    template <class T>
    bool SetService(T& service) noexcept {
        return SetServiceByKey(TypeKeyOf<T>(), &service);
    }

    // 준 적이 없으면 nullptr이다. 그 서비스가 꼭 필요한 조건은 Activate에서 확인한다.
    template <class T>
    T* FindService() const noexcept {
        return static_cast<T*>(FindServiceByKey(TypeKeyOf<T>()));
    }

    // 지금 부르고 있는 조건의 캐시를 지우는 손잡이다(UE GetInvalidationHandle). 조건의 콜백
    // 안에서만 부른다. 밖이면 Error 뒤 빈 손잡이다.
    WorldConditionInvalidator MakeInvalidator() const noexcept;

    ObjectRegistry& Objects() const noexcept {
        return objects_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    const WorldConditionContextLayout& Layout() const noexcept {
        return layout_;
    }

private:
    friend class WorldConditionState;

    struct Value {
        // 클래스 data면 object, struct data면 value다.
        ObjectHandle object;
        const void* value = nullptr;
    };

    struct Service {
        const void* key = nullptr;
        void* service = nullptr;
    };

    bool SetServiceByKey(const void* key, void* service) noexcept;
    void* FindServiceByKey(const void* key) const noexcept;

    ObjectRegistry& objects_;
    // World::Access()처럼 값으로 주는 것도 받으므로 복사해 둔다.
    ObjectAccessContext access_;
    const WorldConditionContextLayout& layout_;
    Value values_[WorldConditionMaxContextData];
    Service services_[WorldConditionMaxServices];
    usize serviceCount_ = 0;
    // 콜백 동안 그 조건의 상태와 번호다(WorldConditionState가 채운다).
    const SharedPtr<WorldConditionStateMemory>* calling_ = nullptr;
    uint8 callingIndex_ = 0;
};

} // namespace rocks
