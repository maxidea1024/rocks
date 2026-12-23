#pragma once

#include <Object/EditChange.h>
#include <Object/Object.h>
#include <Object/ValueSame.h>

// 코드 통지(Object::NotifyChanged·SetAndNotify)와 생성 setter(ROCKS_SETTER)의 본체다
// (Docs/Design/ChangeNotification.ko.md CN-D9·CN-D13). 생성 헤더가 include하므로 사용자는 따로
// include하지 않는다.
namespace rocks::detail {

// 두 템플릿 인자가 같은 멤버를 가리키는지 템플릿 인자 동등성으로 본다. 멤버 포인터의 ==는 virtual
// 멤버 함수에서 상수식이 아니므로(값이 정해지지 않는다) 쓰지 않는다. 형식이 다르면 다른 형식이라
// 거짓이고, 파생 클래스 이름으로 만든 기반 멤버 포인터(&Derived::baseField)는 기반 멤버와 같다.
template <auto Member>
struct MemberTag {};

template <auto Left, auto Right>
inline constexpr bool SameMemberV = IsSameV<MemberTag<Left>, MemberTag<Right>>;

// 생성 NotifyId의 "대상 아님" static_assert가 템플릿 인자에 의존하게 한다.
template <auto>
inline constexpr bool NotNotifyTargetV = false;

// 생성 getter의 함수 모양이다(Docs/Design/ChangeNotification.ko.md CN-D25): 값 반환(할당 없는 값),
// const 참조 반환, `Result<void> Method(T& out) const noexcept`.
enum class GetterShape : uint8 {
    Value,
    Reference,
    Fill
};

// 생성 GetterMethod<Member>()가 고른 모양과 멤버 함수 포인터다(템플릿 인자로 넘긴다 — 구조 형식).
template <GetterShape Shape, class Method>
struct GetterPickValue {
    static constexpr GetterShape shape = Shape;
    Method method;
};

template <GetterShape Shape, class Method>
consteval GetterPickValue<Shape, Method> GetterPick(Method method) noexcept {
    return GetterPickValue<Shape, Method>{method};
}

template <class M, class C>
struct SetterAccess<M C::*> {
    // object(C 또는 파생)의 Member에 value를 넣는다(CN-D13 대입 규칙 — 같으면 false, 넣었으면
    // true). 할당하는 값은 사본을 먼저 만든 뒤 교환하므로 실패하면 필드가 그대로다. 옛 값은
    // 돌아가기 전에 반환한다.
    template <M C::* Member, class Value = M>
    static Result<bool> Assign(Object& object, SetterParam<Value> value) noexcept {
        static_assert(!IsFunctionV<M>, "SetAndNotify and ROCKS_SETTER need a data member");
        static_assert(IsBaseOfV<Object, C>,
                      "SetAndNotify and ROCKS_SETTER need a member of a reflected class");
        M& field = static_cast<C&>(object).*Member;
        if (ValueSame<M>::Same(field, value)) {
            return Result<bool>::Success(false);
        }

        // 리플렉션 쓰기(상자 경유)와 같게 값 트리 안의 struct 검증 hook을 먼저 본다(거부는
        // InvalidArgument — 필드 그대로).
        if constexpr (ValueValidate<M>::HasHook) {
            if (auto checked = ValidateValueTree(value); !checked) {
                return Result<bool>::Failure(checked.Error());
            }
        }

        if constexpr (IsPlainCopyV<M>) {
            field = value;
        } else if constexpr (IsArrayV<M>) {
            using Element = RemoveExtentT<M>;
            if constexpr (IsPlainCopyV<Element>) {
                for (usize index = 0; index < sizeof(M) / sizeof(Element); ++index) {
                    field[index] = value[index];
                }
            } else {
                static_assert(ValueCopy<M>::Supported,
                              "the static array field cannot be copied by value (ValueCopy)");
                // 원소 자신의 allocator(String[N] 등), 없으면 객체 Registry의 것이다.
                Allocator* allocator = ValueAllocatorOf(object, field[0]);
                if (!allocator) {
                    return Result<bool>::Failure(ErrorCode::Unsupported);
                }

                // 정적 배열의 복사는 원소를 모두 따로 만든 뒤 옮긴다(실패하면 그대로).
                if (auto copied = ValueCopy<M>::Copy(field, value, *allocator); !copied) {
                    return Result<bool>::Failure(copied.Error());
                }
            }
        } else {
            static_assert(ValueCopy<M>::Supported && ValueSwap<M>::Supported,
                          "the field cannot be copied by value (ValueCopy) - Registry reference "
                          "fields are written in place through ObjectRegistry (RMC2903)");
            Allocator* allocator = ValueAllocatorOf(object, field);
            if (!allocator) {
                return Result<bool>::Failure(ErrorCode::Unsupported);
            }

            M copy = MakeAllocatedValue<M>(*allocator);
            if (auto copied = ValueCopy<M>::Copy(copy, value, *allocator); !copied) {
                return Result<bool>::Failure(copied.Error());
            }

            // 할당 없는 교환이 commit이다. copy가 옛 값을 쥐고 이 함수 끝에서 반환한다.
            ValueSwap<M>::Swap(field, copy);
        }

        return Result<bool>::Success(true);
    }

    // value(리플렉션 쓰기의 상자 값 — 호출자가 버린다)를 교환으로 넣는다(생성 setter thunk —
    // CN-D14). 같으면 false다. 사본을 만들지 않으므로 할당 실패가 없다(값 검증은 상자 위 경로가
    // 이미 했다).
    template <M C::* Member, class Value = M>
    static Result<bool> AssignOwned(Object& object, Value& value) noexcept {
        static_assert(!IsFunctionV<M>, "the setter thunk needs a data member");
        M& field = static_cast<C&>(object).*Member;
        if (ValueSame<M>::Same(field, value)) {
            return Result<bool>::Success(false);
        }

        if constexpr (IsPlainCopyV<M>) {
            field = value;
        } else {
            static_assert(ValueSwap<M>::Supported,
                          "the field cannot be swapped without allocation");
            ValueSwap<M>::Swap(field, value);
        }

        return Result<bool>::Success(true);
    }

    // object의 Getter 값을 out(상자 안의 M — allocator로 만든 기본 값)에 넣는다(생성 getter thunk —
    // CN-D25). 값 반환은 대입, const 참조 반환은 allocator로 복사(정적 배열은 원소마다), 채우기
    // 모양은 out을 넘긴다. 실패는 그 오류다(out은 호출자가 버린다).
    template <M C::* Member, auto Pick>
    static Result<void> GetInto(const Object& object, void* out, Allocator& allocator) noexcept {
        if constexpr (IsSameV<decltype(Pick.method), decltype(nullptr)>) {
            // 모양이 없다 — 생성 GetterMethod의 static_assert가 이미 막았다.
            return Result<void>::Failure(ErrorCode::Unsupported);
        } else {
            const C& self = static_cast<const C&>(object);
            M& target = *static_cast<M*>(out);
            if constexpr (Pick.shape == GetterShape::Value) {
                target = (self.*Pick.method)();
                return Result<void>::Success();
            } else if constexpr (Pick.shape == GetterShape::Reference) {
                const M& source = (self.*Pick.method)();
                if constexpr (IsPlainCopyV<M>) {
                    target = source;
                    return Result<void>::Success();
                } else if constexpr (IsArrayV<M> && IsPlainCopyV<RemoveExtentT<M>>) {
                    for (usize index = 0; index < sizeof(M) / sizeof(RemoveExtentT<M>); ++index) {
                        target[index] = source[index];
                    }

                    return Result<void>::Success();
                } else {
                    static_assert(ValueCopy<M>::Supported,
                                  "the Getter field cannot be copied by value (ValueCopy) - use "
                                  "'Result<void> Method(T& out) const noexcept' (RMC2905)");
                    return ValueCopy<M>::Copy(target, source, allocator);
                }
            } else {
                return (self.*Pick.method)(target);
            }
        }
    }

    // Getter 필드의 같은 값 판정에서 메모리가 value와 같을 때 getter 값도 같은지다(CN-D25 — 생성
    // setter·thunk). 채우기 모양은 임시 값 없이 비교할 수 없으므로 다르다고 본다(Apply·통지가
    // 한 번 더 날 수 있다 — 값은 그대로다).
    // (Value는 M이다 — 함수 멤버의 SetterAccess도 이 선언을 만들므로 M을 바로 쓰지 않는다.)
    template <auto Pick, class Value = M>
    static bool GetterSame(const Object& object, const Value& value) noexcept {
        if constexpr (IsSameV<decltype(Pick.method), decltype(nullptr)> ||
                      Pick.shape == GetterShape::Fill) {
            return false;
        } else {
            return ValueSame<M>::Same((static_cast<const C&>(object).*Pick.method)(), value);
        }
    }

    // Member(Notify 필드·계산 값 함수)의 변경을 object의 구독자에게 알린다(CN-D9).
    template <M C::* Member>
    static Result<void> Notify(Object& object) noexcept {
        return object.NotifySelf(GeneratedType<C>::template NotifyId<Member>());
    }

    // 복제 필드의 ID다. 아니면 빈 값이다. 복제 필드가 있는 클래스만 생성 헤더에 NetId가 있다.
    template <M C::* Member>
    static consteval Guid NetIdOf() noexcept {
        if constexpr (requires { GeneratedType<C>::template NetId<Member>(); }) {
            return GeneratedType<C>::template NetId<Member>();
        } else {
            return Guid{};
        }
    }

    template <M C::* Member>
    static consteval bool IsNetField() noexcept {
        return NetIdOf<Member>() != Guid{};
    }

    // 복제 필드 Member가 바뀌었음을 표시한다(Notify가 없는 필드의 생성 setter와
    // Object::MarkNetDirty). Notify 필드는 통지가 함께 표시한다.
    template <M C::* Member>
    static void MarkNet(Object& object) noexcept {
        object.MarkNetSelf(NetIdOf<Member>());
    }

    // 통지할 쓰기의 대입 전 검사다(접근 문맥·스레드·종료 — Registry가 없으면 Success). 생성
    // setter의 Notify 필드와 SetAndNotify가 대입 전에 부른다.
    static Result<void> Prepare(const Object& object) noexcept {
        return object.CheckNotifyAccess();
    }

    // 대입 전 검사 → Assign → 바뀌었으면 Notify다(Object::SetAndNotify). 생성 setter가 있는 필드는
    // setter를 쓴다(Apply를 건너뛰지 않게 — CN-D13).
    template <M C::* Member, class Value = M>
    static Result<bool> SetAndNotify(Object& object, SetterParam<Value> value) noexcept {
        static_assert(!GeneratedType<C>::template HasSetter<Member>,
                      "the field has a ROCKS_SETTER: call the generated setter so Apply runs "
                      "(ChangeNotification CN-D13)");
        if (auto ready = Prepare(object); !ready) {
            return Result<bool>::Failure(ready.Error());
        }

        auto assigned = Assign<Member>(object, value);
        if (!assigned || !assigned.Value()) {
            return assigned;
        }

        if (auto notified = Notify<Member>(object); !notified) {
            return Result<bool>::Failure(notified.Error());
        }

        return Result<bool>::Success(true);
    }

private:
    // 사본의 allocator다: 필드 자신의 것(String·Array·Map·Set·Soft의 경로, 값을 담은
    // InstancedStruct), 없으면 객체 Registry의 객체 allocator(Registry가 없으면 nullptr).
    template <class Value>
    static Allocator* ValueAllocatorOf(const Object& object, const Value& field) noexcept {
        if constexpr (requires { field.GetAllocator(); }) {
            // InstancedStruct는 포인터를 돌려준다(비어 있으면 nullptr — 객체 allocator로).
            if constexpr (IsPointerV<decltype(field.GetAllocator())>) {
                Allocator* own = field.GetAllocator();
                return own ? own : object.ValueAllocator();
            } else {
                return &field.GetAllocator();
            }
        } else if constexpr (requires { field.objectPath.GetAllocator(); }) {
            return &field.objectPath.GetAllocator();
        } else {
            return object.ValueAllocator();
        }
    }
};

} // namespace rocks::detail
