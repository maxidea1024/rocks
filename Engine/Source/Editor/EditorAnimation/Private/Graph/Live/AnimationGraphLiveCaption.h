#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 도는 노드 하나의 글이 말할 것이다(Docs/Design/AnimationGraph 26.3절). 수는 보이는 자리까지
// 반올림한 정수이므로, 둘이 같으면 글도 같다. 글은 화면에 보일 노드의 것만 만든다.
//
// 사용 예:
//   const AnimationGraphLiveCaption caption{.kind = AnimationGraphLiveCaption::Kind::Weight,
//                                           .percent = 45};
//   Text text = MakeAnimationGraphLiveCaption(caption, {}, {}, allocator);   // "45%"
struct AnimationGraphLiveCaption {
    enum class Kind : uint8 {
        // 글이 없다.
        None,
        // 비율만이다.
        Weight,
        // 비율과 클립의 시간이다. time과 length는 1/100초다.
        Clip,
        // 비율과 블렌드의 재생 위치다. time은 퍼센트다.
        Blend,
        // 비율과 가장 큰 입력이다. input은 그 번호, time은 그 몫의 퍼센트다.
        TopInput,
        // 상태의 비율과 머문 시간이다. time은 1/10초다.
        CurrentState,
        // 머문 시간만이다. time은 1/10초다.
        Junction
    };

    Kind kind = Kind::None;
    int64 percent = 0;
    int64 time = 0;
    int64 length = 0;
    uint32 input = 0;
    // 동기 그룹의 번호에 1을 더한 것이다(AnimationGraphLiveNames). 0이면 없다.
    uint32 group = 0;
    bool leadsSync = false;

    friend bool operator==(const AnimationGraphLiveCaption&,
                           const AnimationGraphLiveCaption&) noexcept = default;
};

// value를 1/scale 단위의 정수로 반올림한다. 음수와 비유한 값은 0이다.
int64 RoundAnimationGraphLiveNumber(double value, double scale) noexcept;

// caption의 글이다. 여러 줄일 수 있다. inputName은 TopInput, groupName은 group이 있을 때만 쓴다.
// 계약: kind가 None이 아니다.
Text MakeAnimationGraphLiveCaption(const AnimationGraphLiveCaption& caption, StringView inputName,
                                   StringView groupName, Allocator& allocator) noexcept;

} // namespace rocks::editor
