#pragma once

#include <Base/TypeTraits.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PropertyBinding/PropertyCopyEnd.h>
#include <StateTree/StateTreePropertyRefType.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeExecutionContext;

// 값의 사본이 아니라 소스 자리를 가리키는 노드 instance 멤버다(UE FStateTreePropertyRef·
// FStateTreeBlueprintPropertyRef — Docs/Design/StateTree 8.7절). 큰 struct를 복사하지 않거나
// 매개변수에 바로 쓸 때 둔다. 가리킬 수 있는 것은 전역·상태 매개변수의 멤버와, evaluator·전역 task·
// 상태 task의 BindOutput 멤버(또는 그 노드의 property ref), 그리고 읽기만 되는 상태·전환 event의
// 멤버다. 무엇을 가리킬지는 에셋 binding이 정하고 컴파일이 index를 채운다.
//
// 사용 예(instance struct 멤버와 노드 콜백):
//   ROCKS_PROPERTY(Edit, Category = "Parameter")
//   StateTreePropertyRef counter = StateTreePropertyRef::To<int32>();
//
//   auto* instance = context.InstanceDataAs<MyInstance>(*this);
//   int32 value = 0;
//   if (auto read = instance->counter.TryRead(context, value); read) {
//       static_cast<void>(instance->counter.TryWrite(context, value + 1));
//   }
//
// 읽기·쓰기 오류(값은 그대로다 — 예외는 OutOfMemory 줄):
//   - NotReady: 묶이지 않음, 노드 콜백 밖, 다른 문맥(콜백이 받은 context만 쓴다).
//   - NotFound: 소스 자리가 지금 없음(그 상태가 활성이 아니거나 event 없이 들어감), 배열 원소
//     범위 밖, InstancedStruct에 담긴 형식이 다름.
//   - Unsupported: event를 가리키는 ref에 TryWrite(event는 보낸 뒤 바뀌지 않는다).
//   - TypeMismatch: T가 가리키는 값의 형식이 아님(승격·파생을 하지 않는다).
//   - OutOfMemory: 값 복사의 할당 실패. 매개변수 묶음의 struct 배열만은 길이와 앞 원소가
//     이미 바뀌어 있을 수 있다(원소마다 옮긴다 — 8.2절).
//
// 다른 template의 instance로 옮기지 않는다(번호는 그 template의 것이다). 형식을 정확히 이 struct로
// 알아보므로 상속할 수 없다.
//
// 스레드: instance data를 가진 쪽 스레드 전용이다.
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreePropertyRef final {
    ROCKS_GENERATED_BODY()

    // T... 가운데 하나를 가리키는 ref다. 묶지 않으면 컴파일 Error다. 받는 형식은 수·bool·enum·
    // Guid·Name·String·Text·값 struct·weak·Soft·Class 참조와 그 Array다. enum·struct·참조 대상의
    // 생성 헤더가 보이는 번역 단위에서 쓴다.
    template <class... T>
    static StateTreePropertyRef To() noexcept {
        static_assert(sizeof...(T) != 0, "A property reference needs at least one type");
        static constexpr StateTreePropertyRefType table[] = {
            detail::StateTreePropertyRefTypeOf<T>()...};
        StateTreePropertyRef made;
        made.types = table;
        made.typeCount = static_cast<uint32>(sizeof...(T));
        return made;
    }

    // To와 같지만 묶지 않아도 된다(UE Optional 메타 — IsBound로 본다).
    template <class... T>
    static StateTreePropertyRef ToOptional() noexcept {
        StateTreePropertyRef made = To<T...>();
        made.optional = true;
        return made;
    }

    // 컴파일이 소스 자리를 정했는지다. 참이어도 그 자리가 지금 없을 수 있다(TryRead가 NotFound).
    bool IsBound() const noexcept {
        return index.IsValid();
    }

    // 받는 형식 목록이다(비면 To로 만들지 않은 ref다).
    Span<const StateTreePropertyRefType> Types() const noexcept {
        return Span<const StateTreePropertyRefType>(types, typeCount);
    }

    // 가리키는 값을 out에 복사한다. String·Array처럼 할당하는 값은 instance data의 allocator로
    // 만들어지므로 out은 그 allocator보다 먼저 소멸해야 한다.
    template <class T>
    Result<void> TryRead(StateTreeExecutionContext& context, T& out) const noexcept {
        return Read(context, detail::StateTreePropertyRefTypeOf<T>(), ValueEndOf<T>(), &out);
    }

    // value를 가리키는 자리에 복사한다. 그 자리를 소스로 하는 뒤 복사가 새 값을 읽는다.
    template <class T>
    Result<void> TryWrite(StateTreeExecutionContext& context, const T& value) const noexcept {
        return Write(context, detail::StateTreePropertyRefTypeOf<T>(), ValueEndOf<T>(), &value);
    }

    // 가리키는 값의 주소다. 위 오류이거나 C++ 형식 값의 주소가 없으면 nullptr이다: 매개변수 묶음의
    // 수·enum·참조 멤버, 묶음의 enum·struct 배열, bit 멤버(TryRead·TryWrite를 쓴다),
    // event(TryRead만 쓴다). 주소는 그 노드 콜백이 끝날 때까지만 쓰고, 다른 자리에 쓰거나
    // SetGlobalParameters를 부른 뒤에는 다시 얻는다.
    template <class T>
    T* GetMutablePtr(StateTreeExecutionContext& context) const noexcept {
        return static_cast<T*>(Address(context, detail::StateTreePropertyRefTypeOf<T>()));
    }

    // 받는 형식 표(정적 수명)와 그 수다. To가 채운다.
    ROCKS_NATIVE() const StateTreePropertyRefType* types = nullptr;
    ROCKS_NATIVE() uint32 typeCount = 0;
    // 묶지 않아도 되는지다. ToOptional이 켠다.
    ROCKS_NATIVE() bool optional = false;
    // template PropertyReferences 번호다. 컴파일이 instance 기본값에 채운다(UE RefAccessIndex).
    ROCKS_NATIVE() StateTreeIndex16 index;

private:
    // C++ 값 T의 복사 끝이다(값 연산 표와, 배열이면 원소 함수).
    template <class T>
    static PropertyCopyEnd ValueEndOf() noexcept {
        PropertyCopyEnd end;
        end.ops = &detail::ValueOpsOf<T>();
        if constexpr (detail::ArrayField<T>::Supported) {
            using Element = typename detail::ArrayField<T>::Element;
            end.elementOps = &detail::ValueOpsOf<Element>();
            end.elementAddress = [](void* arrayValue, usize at) noexcept -> void* {
                T& array = *static_cast<T*>(arrayValue);
                return at < array.Size() ? &array[at] : nullptr;
            };
            end.arrayResize = &ResizeArray<T>;
        }

        return end;
    }

    // 배열 길이를 count로 맞춘다. 늘어난 원소는 배열의 allocator로 만든다(allocator로만 만드는
    // struct도 된다). 할당에 실패하면 배열은 그대로다.
    template <class T>
    static Result<void> ResizeArray(void* arrayValue, usize count) noexcept {
        using Element = typename detail::ArrayField<T>::Element;
        T& array = *static_cast<T*>(arrayValue);
        if (count < array.Size()) {
            return array.TryRemoveAt(count, array.Size() - count);
        }

        if (auto reserved = array.TryReserve(count); !reserved) {
            return reserved;
        }

        while (array.Size() < count) {
            auto added =
                array.TryPushBack(detail::MakeAllocatedValue<Element>(array.GetAllocator()));
            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Read(StateTreeExecutionContext& context, const StateTreePropertyRefType& type,
                      const PropertyCopyEnd& end, void* value) const noexcept;
    Result<void> Write(StateTreeExecutionContext& context, const StateTreePropertyRefType& type,
                       const PropertyCopyEnd& end, const void* value) const noexcept;
    void* Address(StateTreeExecutionContext& context,
                  const StateTreePropertyRefType& type) const noexcept;
};

} // namespace rocks
