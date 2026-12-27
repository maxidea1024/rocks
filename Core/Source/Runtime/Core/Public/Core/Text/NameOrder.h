#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 사용자가 지은 이름(에셋·폴더·Actor)을 숫자를 값으로 보고 견주는 두 함수다(Docs/Design/
// Localization 5.11절 "이름 순서" — UE UE::ComparisonUtility). 언어와 무관하고 ASCII 대소문자만
// 접는다. 할당하지 않고 어느 스레드에서나 부를 수 있다.
//
// 언제 쓰지 않나: 화면 언어로 번역되는 문구의 목록은 SortByShownText(Localization/TextSort.h),
// 식별자·경로·파일에 적는 순서와 해시 입력은 StringView::CompareBytes다.
//
// 두 함수는 서로 다른 이름에 0을 줄 수 있다(Cube1과 Cube01, a와 A). 정렬에는 2차 키를 함께 쓴다.

namespace detail {

constexpr bool IsNameDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

// 숫자 글자 묶음 둘을 값으로 견준다(앞자리 0은 무시 — 빈 묶음은 0과 같다). 자릿수 한도가 없다.
constexpr int CompareNameNumbers(StringView left, StringView right) noexcept {
    const auto withoutZeros = [](StringView digits) noexcept {
        usize zeros = 0;
        while (zeros < digits.ByteCount() && digits.Data()[zeros] == '0') {
            ++zeros;
        }

        return StringView(digits.Data() + zeros, digits.ByteCount() - zeros);
    };
    const StringView a = withoutZeros(left);
    const StringView b = withoutZeros(right);
    if (a.ByteCount() != b.ByteCount()) {
        return a.ByteCount() < b.ByteCount() ? -1 : 1;
    }

    for (usize index = 0; index < a.ByteCount(); ++index) {
        if (a.Data()[index] != b.Data()[index]) {
            return a.Data()[index] < b.Data()[index] ? -1 : 1;
        }
    }

    return 0;
}

// name의 at부터 이어지는 숫자 글자다.
constexpr StringView NameNumberAt(StringView name, usize at) noexcept {
    usize end = at;
    while (end < name.ByteCount() && IsNameDigit(name.Data()[end])) {
        ++end;
    }

    return StringView(name.Data() + at, end - at);
}

// name 끝의 숫자 글자 수다.
constexpr usize NameSuffixDigits(StringView name) noexcept {
    usize digits = 0;
    while (digits < name.ByteCount() && IsNameDigit(name.Data()[name.ByteCount() - digits - 1])) {
        ++digits;
    }

    return digits;
}

} // namespace detail

// 끝의 숫자만 값으로 본 순서다(음수: left가 앞, 0: 같음, 양수: left가 뒤 — UE
// CompareWithNumericSuffix). 숫자 앞부분을 CompareIgnoringAsciiCase로 견주고, 같으면 숫자가 없는
// 이름, 작은 숫자가 앞이다. 에셋·폴더 이름과 경로에 쓴다.
//
// 사용 예:
//   static_assert(CompareNamesByNumberSuffix("Cube2", "cube10") < 0);
//   static_assert(CompareNamesByNumberSuffix("Cube", "Cube0") < 0);
constexpr int CompareNamesByNumberSuffix(StringView left, StringView right) noexcept {
    const usize leftDigits = detail::NameSuffixDigits(left);
    const usize rightDigits = detail::NameSuffixDigits(right);
    const StringView leftName(left.Data(), left.ByteCount() - leftDigits);
    const StringView rightName(right.Data(), right.ByteCount() - rightDigits);
    if (const int compared = CompareIgnoringAsciiCase(leftName, rightName); compared != 0) {
        return compared;
    }

    if (leftDigits == 0 && rightDigits == 0) {
        return 0;
    }

    if (leftDigits == 0 || rightDigits == 0) {
        return leftDigits == 0 ? -1 : 1;
    }

    return detail::CompareNameNumbers(
        StringView(left.Data() + leftName.ByteCount(), leftDigits),
        StringView(right.Data() + rightName.ByteCount(), rightDigits));
}

// 이름 속 숫자 묶음을 모두 값으로 본 순서다(UE CompareNaturalOrder — 반환 뜻은 위와 같다). '_'는
// 건너뛰고, 여기까지 같으면 짧은 이름이 앞이다. Actor 이름처럼 숫자가 가운데 오는 이름에 쓴다.
//
// 사용 예:
//   static_assert(CompareNamesNaturally("Wall2_Left", "Wall10_Left") < 0);
//   static_assert(CompareNamesNaturally("Wall_2", "Wall3") < 0);
constexpr int CompareNamesNaturally(StringView left, StringView right) noexcept {
    usize a = 0;
    usize b = 0;
    for (;;) {
        while (a < left.ByteCount() && left.Data()[a] == '_') {
            ++a;
        }

        while (b < right.ByteCount() && right.Data()[b] == '_') {
            ++b;
        }

        if (a == left.ByteCount() || b == right.ByteCount()) {
            break;
        }

        if (detail::IsNameDigit(left.Data()[a]) && detail::IsNameDigit(right.Data()[b])) {
            const StringView leftNumber = detail::NameNumberAt(left, a);
            const StringView rightNumber = detail::NameNumberAt(right, b);
            if (const int compared = detail::CompareNameNumbers(leftNumber, rightNumber);
                compared != 0) {
                return compared;
            }

            a += leftNumber.ByteCount();
            b += rightNumber.ByteCount();
            continue;
        }

        if (const int compared = CompareIgnoringAsciiCase(StringView(left.Data() + a, 1),
                                                          StringView(right.Data() + b, 1));
            compared != 0) {
            return compared;
        }

        ++a;
        ++b;
    }

    // 한쪽이 남았으면 끝난 쪽이 앞이다.
    if (a != left.ByteCount() || b != right.ByteCount()) {
        return a == left.ByteCount() ? -1 : 1;
    }

    if (left.ByteCount() == right.ByteCount()) {
        return 0;
    }

    return left.ByteCount() < right.ByteCount() ? -1 : 1;
}

} // namespace rocks
