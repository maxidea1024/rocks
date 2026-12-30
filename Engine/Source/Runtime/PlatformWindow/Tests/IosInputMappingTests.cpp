#include "../Private/Common/IosInputMapping.h"

#include <TestSupport/Test.h>

using namespace rocks;
namespace ios_input_mapping_tests_file {

using input::Key;
namespace ios = platform::ios;

// iOS 입력 변환은 UIKit 없이 도는 순수 함수라 모든 플랫폼에서 시험한다
// (Docs/Design/IosPlatform.ko.md 6.3·6.4절).

// HID usage 표: 문자·숫자 열(0이 9 뒤)·기능 키·편집·방향·숫자 패드·modifier. 표에 없는 usage는
// None이다.
TEST(IosInputMapping_HidUsagesFollowPhysicalLayout) {
    struct Case {
        uint32 usage;
        Key key;
    };

    const Case cases[] = {
        {0x04, Key::A},           {0x1D, Key::Z},         {0x1E, Key::Digit1},
        {0x26, Key::Digit9},      {0x27, Key::Digit0},    {0x28, Key::Enter},
        {0x29, Key::Escape},      {0x2A, Key::Backspace}, {0x2C, Key::Space},
        {0x35, Key::Grave},       {0x39, Key::CapsLock},  {0x3A, Key::F1},
        {0x45, Key::F12},         {0x48, Key::Pause},     {0x4C, Key::Delete},
        {0x4F, Key::Right},       {0x52, Key::Up},        {0x58, Key::NumpadEnter},
        {0x59, Key::Numpad1},     {0x62, Key::Numpad0},   {0x63, Key::NumpadDecimal},
        {0xE0, Key::LeftControl}, {0xE3, Key::LeftSuper}, {0xE6, Key::RightAlt},
        {0xE7, Key::RightSuper},  {0x00, Key::None},      {0x46, Key::None},
        {0x68, Key::None},        {0xE8, Key::None},
    };
    for (const Case& entry : cases) {
        CHECK(ios::KeyFromHidUsage(entry.usage) == entry.key);
    }
}

// UIKit view 좌표는 좌상단 원점이라 배율만 곱한다. 크기는 반올림한다.
TEST(IosInputMapping_PointsBecomePixels) {
    const ios::PixelPoint point = ios::ViewPointToPixels(10.5, 20.25, 3.0);
    CHECK(point.x == 31.5f && point.y == 60.75f);
    CHECK(ios::PointsToPixels(393.0, 3.0) == 1179u);
    CHECK(ios::PointsToPixels(0.4, 1.0) == 0u);
    CHECK(ios::PointsToPixels(-5.0, 2.0) == 0u);
}

// 압력은 force 지원 장치에서만 0–1로 자른 값이고, 아니면 압력 없음 표지다.
TEST(IosInputMapping_TouchPressureOnlyWhenForceIsAvailable) {
    bool hasForce = true;
    CHECK(ios::TouchPressure(1.0, 6.0, false, hasForce) == 0.0f && !hasForce);
    CHECK(ios::TouchPressure(1.0, 0.0, true, hasForce) == 0.0f && !hasForce);
    CHECK(ios::TouchPressure(3.0, 6.0, true, hasForce) == 0.5f && hasForce);
    CHECK(ios::TouchPressure(9.0, 6.0, true, hasForce) == 1.0f && hasForce);
    CHECK(ios::TouchPressure(-1.0, 6.0, true, hasForce) == 0.0f && hasForce);
}

// 제어 문자·DEL·함수 키 사적 영역은 Text가 아니다.
TEST(IosInputMapping_TextCodePointsSkipControlAndFunctionKeys) {
    CHECK(ios::IsTextCodePoint('a'));
    CHECK(ios::IsTextCodePoint(0xAC00));
    CHECK(!ios::IsTextCodePoint('\r'));
    CHECK(!ios::IsTextCodePoint(0x7F));
    CHECK(!ios::IsTextCodePoint(0xF700));
    CHECK(!ios::IsTextCodePoint(0xF8FF));
    CHECK(ios::IsTextCodePoint(0xF900));
}

} // namespace ios_input_mapping_tests_file
