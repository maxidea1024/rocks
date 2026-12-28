#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>

namespace rocks::editor {

// value가 float 범위의 유한한 수면 out에 쓴다. 없는 키(무효 값)나 수가 아닌 값이면 거짓이고 out은
// 그대로다. JsonWriter::Float로 쓴 값을 비트까지 같게 읽는다.
inline bool ReadJsonFloat(const JsonValue& value, float& out) noexcept {
    if (!value.IsNumber()) {
        return false;
    }

    const auto number = TryParseFloat(value.RawNumber());
    if (!number || !math::IsFinite(number.Value())) {
        return false;
    }

    out = number.Value();
    return true;
}

} // namespace rocks::editor
