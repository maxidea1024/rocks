#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::plant {

// 잎으로 쓸 수 없는 메시인 까닭이다(Docs/Design/Foliage 19.3절).
enum class PlantLeafIssue : uint8 {
    None,
    // 메시가 없거나 읽을 수 없다.
    Unreadable,
    // 잎을 따라가면 지금 만들 메시가 나온다.
    ContainsTarget,
    NestedTooDeeply,
    // 조립 메시는 펼칠 수 없다.
    AssemblyCannotExpand,
    // 높이 그림으로 미는 메시는 펼칠 수 없다.
    DisplacedCannotExpand
};

// 영어 문구다. None이면 빈 글이다. 정적 data다.
ROCKS_PLANTGRAPHEXPORT_API StringView PlantLeafIssueMessage(PlantLeafIssue issue) noexcept;

} // namespace rocks::plant
