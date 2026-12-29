#pragma once

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::animation_nodes {

// 수가 변하는 입력의 상한이다.
inline constexpr uint32 MaxIndexedPins = AnimationMaxIndexedInputs;

// "Pose0", "Pose1"처럼 번호를 붙인 핀 이름의 표다. 핀은 글자를 복사하지 않으므로 정적 자료로 둔다.
//
// 사용 예:
//   inline constexpr IndexedPinNames PoseKeys("Pose");
//   pins.Add(AnimationInputPin(PoseKeys[index], AnimationPinType::Pose));
class IndexedPinNames {
public:
    // 계약: prefix는 MaxPrefix byte 이하다.
    constexpr explicit IndexedPinNames(StringView prefix) noexcept : text_(), sizes_() {
        for (uint32 index = 0; index < MaxIndexedPins; ++index) {
            uint8 size = 0;
            for (const char letter : prefix) {
                text_[index][size++] = letter;
            }

            if (index >= 10) {
                text_[index][size++] = static_cast<char>('0' + index / 10);
            }

            text_[index][size++] = static_cast<char>('0' + index % 10);
            sizes_[index] = size;
        }
    }

    constexpr StringView operator[](uint32 index) const noexcept {
        return StringView(text_[index], sizes_[index]);
    }

private:
    static constexpr uint32 MaxPrefix = 14;
    static constexpr uint32 MaxDigits = 2;

    char text_[MaxIndexedPins][MaxPrefix + MaxDigits];
    uint8 sizes_[MaxIndexedPins];
};

} // namespace rocks::animation_nodes
