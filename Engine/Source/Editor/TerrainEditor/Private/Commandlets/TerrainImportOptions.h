#pragma once

#include "TerrainCommandPair.h"
#include "TerrainCommandUsage.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

// terrain-import의 인자다(Docs/Design/Terrain 8.9.8절 명령줄). 문자열은 받은 인자를 빌린다.
struct TerrainImportOptions {
    static constexpr StringView Usage =
        "usage: --run=terrain-import --level=</Game/...> --file=<heightmap> "
        "[--weight=<paint layer>=<file>]... [--terrain=<label>] [--layer=<name>] "
        "[--type=original|expand|resample|subregion] [--position=X,Y] [--flip-y]\n";

    // args를 out에 읽는다. 틀렸으면 까닭을 돌려주고 out은 쓰지 않는다. 오류: 할당 실패 OutOfMemory.
    static Result<Optional<TerrainCommandUsage>> Read(Span<const StringView> args,
                                                      TerrainImportOptions& out) noexcept;

    StringView level;
    // 높이 파일이다. weights가 있으면 비어 있을 수 있다.
    StringView file;
    // 칠 layer의 이름과 그 weight 파일이다. 준 차례다.
    Array<TerrainCommandPair> weights{TerrainAllocator()};
    // 비어 있으면 레벨의 하나뿐인 지형이다.
    StringView terrain;
    // 비어 있으면 맨 아래 layer다.
    StringView layer;
    TerrainImportPlacement placement;
    // 타일의 세로 순서를 뒤집는다.
    bool flipY = false;
};

} // namespace rocks
