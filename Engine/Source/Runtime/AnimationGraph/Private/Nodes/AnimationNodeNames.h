#pragma once

#include <AnimationGraph/AnimationSettingsReader.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::animation_nodes {

// 이름 배열인 속성 field의 원문을 texts에 읽는다. 글자는 properties가 가리키는 자료의 것이다.
// limit보다 많으면 InvalidArgument다.
Result<void> ReadNameTexts(nodegraph::NodePropertyReader& properties, StringView field, usize limit,
                           Array<StringView>& texts) noexcept;

// 이름 배열을 설정이 가리킬 수 있게 읽는다. 비었거나 겹친 이름이 있으면 InvalidArgument다.
Result<void> ReadUniqueNames(AnimationSettingsReader& reader, StringView field, usize limit,
                             Span<const Name>& out) noexcept;

} // namespace rocks::animation_nodes
