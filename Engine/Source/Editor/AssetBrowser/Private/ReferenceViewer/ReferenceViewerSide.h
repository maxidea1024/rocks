#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Reference Viewer 트리의 쪽이다(Docs/Design/RocksStrata 33.14절 3 — UE 그래프의 왼쪽 참조자·오른쪽
// 의존). 두 쪽이 같은 뿌리를 가진다.
enum class ReferenceViewerSide : uint8 {
    // 뿌리를 참조하는 에셋들이다.
    Referencers,
    // 뿌리가 참조하는 에셋들이다.
    Dependencies,
};

inline constexpr usize ReferenceViewerSideCount = 2;

} // namespace rocks::editor
