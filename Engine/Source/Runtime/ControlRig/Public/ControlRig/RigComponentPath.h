#pragma once

#include <ControlRig/RigValueComponent.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 값의 성분 하나와 그 이름이다. 문서에서 성분을 따로 잇는 핀의 이름은 "핀.path"다.
// 예: "Transform.Translation.X"
struct RigComponentPath {
    RigValueComponent component = RigValueComponent::Whole;
    StringView path;
    // 화면에 보이는 이름이다. path의 마지막 부분이다.
    StringView displayName;
};

// type이 갖는 성분들이다. 화면에 보이는 차례이고 성분의 성분은 바로 뒤에 온다. 없으면 비어 있다.
ROCKS_CONTROLRIG_API Span<const RigComponentPath> RigComponentPaths(RigValueType type) noexcept;

} // namespace rocks
