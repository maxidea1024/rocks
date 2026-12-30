#pragma once

#include <Base/Compiler.h>
#include <Core/Text/StringView.h>

// C++ 형식의 이름이다(Docs/Design/ChangeNotification.ko.md CN-D32 "모듈 사이의 같은 형식"). Modular
// 타깃에서 NativeTypeKey<T>()와 형식별 연산 표의 주소는 그것을 인스턴스화한 모듈마다 다르다(생성
// 키·export 키가 있는 형식의 키만 하나다). 서로 다른 모듈이 만든 표가 같은 형식의 것인지는 이
// 이름으로 가린다. 실행 중 비교에만 쓰고 저장하지 않는다(컴파일러가 만드는 글자다).
//
// 사용 예:
//   made.typeName = detail::NativeTypeName<T>();
//   const bool same = !left.typeName.IsEmpty() && left.typeName == right.typeName;
namespace rocks::detail {

// T의 이름을 담은 글자다(정적 수명). namespace나 클래스 안에 선언한 형식은 T가 다르면 글자도
// 다르다. 이름 없는 namespace의 형식을 담은 형식은 빈 view다: 번역 단위마다 다른 형식이 같은 이름을
// 가진다. 함수 안에 선언한 형식은 쓰지 않는다: 글자에 그 함수가 들어가지 않아 서로 다른 형식이 같은
// 이름을 가질 수 있다(리플렉션 필드의 형식은 함수 안에 둘 수 없다).
template <class T>
constexpr StringView NativeTypeText() noexcept {
    constexpr StringView Unnamed = "anonymous";
    const StringView text = __PRETTY_FUNCTION__;
    for (usize begin = 0; begin + Unnamed.ByteCount() <= text.ByteCount(); ++begin) {
        if (StringView(text.Data() + begin, Unnamed.ByteCount()) == Unnamed) {
            return {};
        }
    }

    return text;
}

// 연산 표에 담을 T의 이름이다. Monolithic 타깃은 형식마다 표와 키가 하나라 이름이 필요 없다(빈
// view — 실행 파일에 글자를 남기지 않는다).
template <class T>
constexpr StringView NativeTypeName() noexcept {
#if ROCKS_MONOLITHIC
    return {};
#else
    return NativeTypeText<T>();
#endif
}

} // namespace rocks::detail
