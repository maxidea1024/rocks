#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class TerrainToolDocument;

// 새 layer info를 두는 폴더의 사용자 설정이다(Docs/Design/Terrain 8.10.4절 — UE
// TargetLayerAssetFilePath). isUsed가 거짓이거나 path가 비면 레벨 옆의 공유 에셋 폴더를 쓴다.
struct TerrainLayerInfoFolder {
    explicit TerrainLayerInfoFolder(Allocator& allocator) noexcept : path(allocator) {
    }

    // document의 지금 설정이다. 오류: 문서를 읽지 못한 오류(Error 로그), 할당 실패.
    static Result<TerrainLayerInfoFolder> Read(const TerrainToolDocument& document,
                                               Allocator& allocator) noexcept;

    bool isUsed = false;
    // 에셋 폴더의 논리 경로다("/Game/Terrain/Layers").
    String path;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
