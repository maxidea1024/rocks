#pragma once

#include "TextFontShared.h"
#include "TextRenderGeometry.h"

namespace rocks::detail {

// TextRenderComponent가 장면에 넣은 메시와, 그것을 만든 값이다. 지금 값과 견줘 정점만 고칠지
// 새로 만들지 정한다.
struct TextRenderDrawnMesh {
    explicit TextRenderDrawnMesh(Allocator& allocator) noexcept : runs(allocator) {
    }

    // 그릴 칸이 없으면 null이다.
    SharedPtr<SceneMesh> mesh;
    SharedPtr<const TextFontShared> font;
    Array<TextRenderRun> runs;
    // 메시가 담은 TextRenderContent의 판이다. 크기 함수가 글을 먼저 새로 놓아도 메시가 낡은 것을
    // 안다.
    uint64 contentRevision = 0;
    // 삼각형이 도는 방향이 뒤집혔다(한 축만 뒤집은 글).
    bool isMirrored = false;
};

} // namespace rocks::detail
