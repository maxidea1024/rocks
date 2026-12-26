#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 사용자 출력 번호 하나의 입력이다(Docs/Design/MaterialSystem 6.11절 MS2d3 "출력 테이블").
namespace rocks::material {

// 사용자 출력 입력의 최대 성분 수다.
inline constexpr uint8 MaxMaterialCustomOutputWidth = 4;

// 출력 하나(번호 하나)의 입력이다. 번호는 MaterialCustomOutputKind::inputs의 순서다. 값은 아래
// 함수로 만든다.
//
// 사용 예:
//   constexpr MaterialCustomOutputInput GlowInputs[] = {
//       MaterialRequiredOutputInput("Color", 3), // 연결이 없으면 오류
//       MaterialOutputInput("Strength", 1, 1.0f)}; // 연결이 없으면 1
struct MaterialCustomOutputInput {
    // 노드의 정적 입력 핀 키다.
    StringView key;
    // 입력 값의 성분 수(1–4)다. 생성 함수는 뒤를 0으로 채운 float4를 돌려준다.
    uint8 width = 1;
    // 연결도 핀 값도 없으면 fallback을 쓰는가다. 거짓이면 함수를 만들지 않는다.
    bool hasDefault = true;
    float fallback[MaxMaterialCustomOutputWidth] = {0.0f, 0.0f, 0.0f, 0.0f};
    // 연결도 핀 값도 없으면 "Input missing" 오류인가다. hasDefault와 함께 쓰지 않는다.
    bool required = false;
};

// 기본값이 (x, y, z, w)인 입력이다. width 뒤의 성분은 쓰지 않는다.
constexpr MaterialCustomOutputInput MaterialOutputInput(StringView key, uint8 width, float x,
                                                        float y, float z, float w) noexcept {
    MaterialCustomOutputInput input;
    input.key = key;
    input.width = width;
    input.fallback[0] = x;
    input.fallback[1] = y;
    input.fallback[2] = z;
    input.fallback[3] = w;
    return input;
}

// 기본값의 모든 성분이 value인 입력이다.
constexpr MaterialCustomOutputInput MaterialOutputInput(StringView key, uint8 width,
                                                        float value) noexcept {
    return MaterialOutputInput(key, width, value, value, value, value);
}

// 연결이 없으면 함수를 만들지 않는 입력이다.
constexpr MaterialCustomOutputInput MaterialOptionalOutputInput(StringView key,
                                                                uint8 width) noexcept {
    MaterialCustomOutputInput input = MaterialOutputInput(key, width, 0.0f);
    input.hasDefault = false;
    return input;
}

// 연결이 없으면 오류인 입력이다.
constexpr MaterialCustomOutputInput MaterialRequiredOutputInput(StringView key,
                                                                uint8 width) noexcept {
    MaterialCustomOutputInput input = MaterialOptionalOutputInput(key, width);
    input.required = true;
    return input;
}

} // namespace rocks::material
