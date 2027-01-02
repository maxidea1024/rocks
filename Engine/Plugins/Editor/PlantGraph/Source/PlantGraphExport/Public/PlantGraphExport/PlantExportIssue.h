#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::plant {

// 정한 자리에 내보낼 수 없는 까닭이다(Docs/Design/Foliage 19.4절).
enum class PlantExportIssue : uint8 {
    None,
    InvalidPath,
    // 다른 종류의 에셋이 있다.
    WrongType,
    // 옮긴 에셋의 옛 이름이거나, 같은 경로의 파일이 둘이다.
    PathTaken,
    Imported,
    UnsavedEdits,
    // 이 그래프가 만들지 않은 스켈레톤이나 물리 에셋이다.
    NotOurs,
    // 다른 식물 그래프나 인스턴스가 만든 메시다.
    UsedByAnother,
    NotWritable,
    // 번호를 붙여도 빈 이름이 없다.
    NoFreeName
};

// 영어 문구다. None이면 빈 글이다. 정적 data다.
ROCKS_PLANTGRAPHEXPORT_API StringView PlantExportIssueMessage(PlantExportIssue issue) noexcept;

} // namespace rocks::plant
