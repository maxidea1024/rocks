#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 열린 편집 문서의 프로세스 안 번호다(EditDocuments가 등록 때 준다 — 저장하지 않는다). 0은
// 없음이다.
struct DocumentId {
    uint64 value = 0;

    bool IsValid() const noexcept {
        return value != 0;
    }

    bool operator==(const DocumentId&) const noexcept = default;
};

// 명령 머리의 "revision을 검사하지 않음"이다(Docs/Design/RocksStrata/18-SelectionAndCommands.ko.md
// 18.3절). 문서 revision은 FirstRevision부터 오른다.
inline constexpr uint64 AnyRevision = 0;
inline constexpr uint64 FirstRevision = 1;

} // namespace rocks::editor
