#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Reference Viewer 마디 종류다(Docs/Design/RocksStrata 33.14절 3).
enum class ReferenceViewerNodeKind : uint8 {
    // 고른 에셋(트리 뿌리 — 이음 종류 없음).
    Root,
    // 색인에 있는 에셋(펼치면 다음 단계를 읽는다).
    Asset,
    // 색인에 없는 의존 대상이다(자식 없음 — "Missing: <id>").
    Missing,
    // 폭을 넘어 남은 이음 수 행이다("{Count} more" — 누르면 폭을 늘린다).
    More,
};

} // namespace rocks::editor
