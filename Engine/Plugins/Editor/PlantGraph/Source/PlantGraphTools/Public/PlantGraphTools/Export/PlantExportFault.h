#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::plant {

// 나무를 메시로 만들 수 없는 까닭이다(Docs/Design/Foliage 19.3절).
enum class PlantExportFault : uint8 {
    None,
    // 줄기에 삼각형이 없다.
    EmptyTrunk,
    TooManyAttachments,
    TooManyVertices,
    TooManyBones,
    TooManySlots,
    TooManyBodies,
    // 펼칠 잎 메시에 삼각형이 없다.
    EmptyLeafMesh
};

// 영어 문구다. None이면 빈 글이다. 정적 data다.
ROCKS_PLANTGRAPHTOOLS_API StringView PlantExportFaultMessage(PlantExportFault fault) noexcept;

} // namespace rocks::plant
