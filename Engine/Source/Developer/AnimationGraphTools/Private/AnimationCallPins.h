#pragma once

#include <AnimationGraph/AnimationCallSettings.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class NodePropertyReader;
class NodePropertyWriter;

} // namespace rocks::nodegraph

// 부르는 노드의 속성에 적힌 핀을 읽고 쓴다(Docs/Design/AnimationGraph 19.2절).
namespace rocks {

inline constexpr StringView AnimationCallInputsField = "inputs";
inline constexpr StringView AnimationCallParametersField = "parameters";

// 파라미터 핀을 적힌 순서로 out 끝에 더한다. 겹치는 것도 그대로 읽는다. 모르는 타입은
// AnimationValueTypeCount로 읽는다.
//
// 오류: 속성을 읽을 수 없음, 이름과 할당의 오류.
Result<void> ReadAnimationCallParameters(nodegraph::NodePropertyReader& reader, NamePool& names,
                                         Array<AnimationCallValue>& out) noexcept;

// 오류: 핀이 너무 많음 CapacityExceeded, 이름과 할당의 오류.
Result<void> WriteAnimationCallParameters(nodegraph::NodePropertyWriter& writer,
                                          const Array<AnimationCallValue>& parameters,
                                          NamePool& names) noexcept;

// 이름이 name인 첫 파라미터다. 없으면 nullptr이다.
const AnimationCallValue* FindAnimationCallParameter(Span<const AnimationCallValue> parameters,
                                                     Name name) noexcept;

} // namespace rocks
