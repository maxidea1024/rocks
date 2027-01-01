#pragma once

#include "TextFontShared.h"
#include "TextRenderGeometry.h"

#include <Object/AssetId.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks::detail {

// 그리는 글꼴 페이지 하나의 머티리얼이다. TextRenderSubsystem에서 사용자 하나로 쥔다.
struct TextRenderPageUse {
    uint32 page = 0;
    // 쥘 때의 슬롯 0 머티리얼과 페이지 텍스처다. 놓을 때 그대로 준다.
    SceneMaterialRef parent;
    AssetId texture;
    RuntimeMaterialId material;
};

// TextRenderComponent가 장면에 넣은 메시와, 그것을 만든 값이다. 지금 값과 견줘 정점만 고칠지
// 새로 만들지 정한다.
struct TextRenderDrawnMesh {
    explicit TextRenderDrawnMesh(Allocator& allocator) noexcept
        : runs(allocator), pages(allocator) {
    }

    // 그릴 칸이 없으면 null이다.
    SharedPtr<SceneMesh> mesh;
    SharedPtr<const TextFontShared> font;
    Array<TextRenderRun> runs;
    // runs에 나오는 페이지마다 하나다. render state가 있는 동안만 쥔다.
    Array<TextRenderPageUse> pages;
    // 메시가 담은 TextRenderContent의 판이다. 크기 함수가 글을 먼저 새로 놓아도 메시가 낡은 것을
    // 안다.
    uint64 contentRevision = 0;
    // 삼각형이 도는 방향이 뒤집혔다(한 축만 뒤집은 글).
    bool isMirrored = false;
};

} // namespace rocks::detail
