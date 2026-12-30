#pragma once

#include <Base/Types.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Curves/CurveTypes.h>
#include <Curves/TangentCurve.h>

namespace rocks::rig_nodes {

// 노드의 속성에 담은 곡선이다(Docs/Design/ControlRig 10.8절). 키는 프로그램의 메모리에 있다.
// 설정에는 소멸자가 없어 TangentCurve를 둘 수 없다.
struct RigCurveSettings {
    // 손상된 파일이 메모리를 모두 차지하지 않게 한다.
    static constexpr usize MaxKeys = 65536;

    // 유한한 value에서의 높이다. 키의 값이 아주 크면 유한하지 않을 수 있다.
    double Evaluate(double value) const noexcept;

    Span<const TangentCurveKey> keys;
    Optional<float> defaultValue;
    CurveExtrapolation preExtrapolation = CurveExtrapolation::Constant;
    CurveExtrapolation postExtrapolation = CurveExtrapolation::Constant;
};

// field의 TangentCurve를 읽는다. 적지 않았으면 (0, 0)에서 (1, 1)까지의 직선이다. 유한하지 않은
// 수, 차례가 틀린 키, 모르는 열거형 값은 InvalidArgument다.
Result<void> ReadRigCurve(RigSettingsReader& reader, StringView field,
                          RigCurveSettings& out) noexcept;

} // namespace rocks::rig_nodes
