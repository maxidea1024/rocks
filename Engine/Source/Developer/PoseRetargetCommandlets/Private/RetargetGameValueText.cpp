#include "RetargetGameValueText.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/NumberText.h>

namespace rocks::commandlet_host {

namespace RetargetGameValueText_cpp {

namespace {

bool ReadNumber(StringView text, double& out) noexcept {
    auto parsed = TryParseDouble(text);
    if (!parsed || !math::IsFinite(parsed.Value())) {
        return false;
    }

    out = parsed.Value();
    return true;
}

bool ReadBool(StringView text, bool& out) noexcept {
    const bool isTrue =
        EqualsIgnoringAsciiCase(text, "true") || EqualsIgnoringAsciiCase(text, "on");
    out = isTrue;
    return isTrue || EqualsIgnoringAsciiCase(text, "false") || EqualsIgnoringAsciiCase(text, "off");
}

// 쉼표로 나눈 숫자 셋이다.
bool ReadThree(StringView text, Vec3d& out) noexcept {
    StringView first;
    StringView rest;
    StringView second;
    StringView third;
    return text.Split(",", first, rest, StringComparison::CaseSensitive) &&
           rest.Split(",", second, third, StringComparison::CaseSensitive) &&
           ReadNumber(first, out.x) && ReadNumber(second, out.y) && ReadNumber(third, out.z);
}

} // namespace

} // namespace RetargetGameValueText_cpp

bool ReadGameValue(Name name, RetargetGameValueKind kind, StringView text,
                   RetargetGameValue& out) noexcept {
    using namespace RetargetGameValueText_cpp;
    double number = 0.0;
    bool isTrue = false;
    Vec3d three;
    switch (kind) {
    case RetargetGameValueKind::Number:
        if (!ReadNumber(text, number)) {
            return false;
        }

        out = RetargetGameValue::Number(name, number);
        return true;
    case RetargetGameValueKind::Bool:
        if (!ReadBool(text, isTrue)) {
            return false;
        }

        out = RetargetGameValue::Bool(name, isTrue);
        return true;
    case RetargetGameValueKind::Vector:
        if (!ReadThree(text, three)) {
            return false;
        }

        out = RetargetGameValue::Vector(name, three);
        return true;
    case RetargetGameValueKind::Rotation:
        if (!ReadThree(text, three)) {
            return false;
        }

        out = RetargetGameValue::Rotation(
            name, Rotator<double>(three.x, three.y, three.z).ToQuaternion());
        return true;
    }

    return false;
}

StringView GameValueForm(RetargetGameValueKind kind) noexcept {
    switch (kind) {
    case RetargetGameValueKind::Number:
        return "a number such as 0.5";
    case RetargetGameValueKind::Bool:
        return "true or false";
    case RetargetGameValueKind::Vector:
        return "x,y,z";
    case RetargetGameValueKind::Rotation:
        return "pitch,yaw,roll in degrees";
    }

    return "a value";
}

} // namespace rocks::commandlet_host
