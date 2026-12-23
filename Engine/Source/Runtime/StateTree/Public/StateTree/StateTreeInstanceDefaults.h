#pragma once

#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 노드 instance data나 실행 runtime data의 형식과 기본값이다(Docs/Design/StateTree 3.6·10.8절 —
// SRD17). 노드 클래스가 그 struct를 자기 필드로 가지고 InstanceDefaults·ExecutionRuntimeDefaults가
// Of(field)를 돌려준다. 컴파일이
// 형식의 복사 op로 template 기본값 표에 복사한다(복사 op가 없는 형식은 컴파일 Error). 값은 노드
// 객체 안을 가리키므로 컴파일 동안만 쓴다(보관하지 않는다).
//
// 사용 예(노드 .cpp — instance struct의 생성 헤더를 include한 번역 단위):
//   StateTreeInstanceDefaults MyTask::InstanceDefaults() const noexcept {
//       return StateTreeInstanceDefaults::Of(instance);
//   }
struct StateTreeInstanceDefaults {
    // data struct 형식이다(비면 그 data가 없다).
    TypeId type;
    const void* value = nullptr;

    bool IsEmpty() const noexcept {
        return value == nullptr;
    }

    // 리플렉션 struct 값 field의 형식과 주소다. T의 생성 헤더가 보이는 번역 단위에서 부른다.
    template <class T>
    static StateTreeInstanceDefaults Of(const T& field) noexcept {
        return StateTreeInstanceDefaults{GeneratedType<T>::Id(), &field};
    }
};

} // namespace rocks
