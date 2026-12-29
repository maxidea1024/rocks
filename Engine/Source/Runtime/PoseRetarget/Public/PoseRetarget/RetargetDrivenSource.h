#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetGameValueKind.h>

namespace rocks {

// 이어진 참·거짓 칸이 커브나 게임 값의 수를 읽는 법이다.
inline bool IsRetargetDrivenTrue(double value) noexcept {
    return value > 0.5;
}

// 설정의 숫자나 참·거짓 하나가 매 프레임 값을 읽는 곳이다(Docs/Design/PoseRetarget 5.2절). 커브를
// 먼저 보고, 없으면 게임 값을 본다. 둘 다 비어 있으면 이어지지 않은 것이다.
struct ROCKS_POSERETARGET_API RetargetDrivenSource {
    Name curve;
    Name gameValue;
    // 게임 값의 종류와, 그 값에서 읽을 성분이다.
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
    uint32 component = 0;

    bool IsDriven() const noexcept {
        return curve != Name{} || gameValue != Name{};
    }

    // 이번 프레임의 값이다. 참·거짓은 IsRetargetDrivenTrue로 읽는다. 쓸 수 있는 값이 없으면 비어
    // 있다. 찾은 게임 값이 없고 missingGameValue가 비어 있으면 그 이름을 적는다.
    Optional<double> Read(Span<const RetargetCurve> curves,
                          Span<const RetargetGameValue> gameValues,
                          Name& missingGameValue) const noexcept;
};

} // namespace rocks
