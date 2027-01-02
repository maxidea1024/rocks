#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <LevelAssets/HlodActorRecord.h>
#include <LevelAssets/HlodCellRecord.h>
#include <LevelAssets/HlodGridRecord.h>
#include <LevelAssets/LevelBody.h>
#include <Object/AssetId.h>

namespace rocks {

// Tryout을 시작할 때 읽어 둔, 레벨의 구운 HLOD다(Docs/Design/Hlod 7.8절). 값만 가지므로 패키지를
// 닫은 뒤에도 셀을 다시 나눌 수 있다. EncodeLevelStreamingForTryout이 채운다.
struct TryoutLevelHlod {
    explicit TryoutLevelHlod(Allocator& allocator) noexcept
        : grids(allocator), gridNames(allocator), cells(allocator), actors(allocator),
          body(allocator), types(allocator), subobjects(allocator) {
    }

    void Clear() noexcept {
        looked = false;
        baked = false;
        data = AssetId{};
        level = AssetId{};
        grids.Clear();
        gridNames.Clear();
        cells.Clear();
        actors.Clear();
        body.Clear();
        types.Clear();
        subobjects.Clear();
    }

    // 굽기 결과를 찾아 보았는지다. 거짓이면 HLOD 없이 나눈다.
    bool looked = false;
    // 확정한 굽기 결과가 있는지다.
    bool baked = false;
    // LevelHlodData와 HLOD 레벨이다.
    AssetId data;
    AssetId level;
    // LevelHlodData의 표다. 격자의 이름은 gridNames에 글자로 둔다. 편집기와 Tryout World의
    // NamePool이 다를 수 있다.
    Array<HlodGridRecord> grids;
    // 격자마다 그 이름과 소스 격자의 이름이다(원소 두 개씩).
    Array<String> gridNames;
    Array<HlodCellRecord> cells;
    Array<HlodActorRecord> actors;
    // HLOD 레벨의 편집 구성 본문이다. 비면 나눌 것이 없다.
    Array<uint8> body;
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
};

} // namespace rocks
