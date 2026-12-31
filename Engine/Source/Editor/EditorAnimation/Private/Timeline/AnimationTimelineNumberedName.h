#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 항목의 타이밍 번호를 찾는다. number는 그 항목의 번호(NumberOfTrackItem)다. 없으면 비어 있다.
using AnimationTimelineTimingNumber = Delegate<Optional<uint32>(uint32 number)>;

// 타이밍 번호를 앞에 붙인 항목의 이름이다(예: "3. Impact"). 번호가 없으면 이름 그대로다.
Text AnimationTimelineNumberedName(Text&& name, const Optional<uint32>& number) noexcept;

} // namespace rocks::editor
