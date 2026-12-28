#pragma once

#include "TerrainCommandPair.h"
#include "TerrainCommandUsage.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// terrain-export의 인자다(Docs/Design/Terrain 8.9.8절 명령줄). 문자열은 받은 인자를 빌린다.
struct TerrainExportOptions {
    static constexpr StringView Usage =
        "usage: --run=terrain-export --level=</Game/...> --file=<heightmap> "
        "[--weight=<paint layer>=<file>]... [--terrain=<label>] [--layer=<name>|--merged] "
        "[--per-region [--flip-y]]\n";

    // args를 out에 읽는다. 틀렸으면 까닭을 돌려주고 out은 쓰지 않는다. 오류: 할당 실패 OutOfMemory.
    static Result<Optional<TerrainCommandUsage>> Read(Span<const StringView> args,
                                                      TerrainExportOptions& out) noexcept;

    StringView level;
    // 높이 파일이다. weights가 있으면 비어 있을 수 있다.
    StringView file;
    // 칠 layer의 이름과 그 weight 파일이다. 준 차례다.
    Array<TerrainCommandPair> weights{TerrainAllocator()};
    // 비어 있으면 레벨의 하나뿐인 지형이다.
    StringView terrain;
    // 비어 있으면 맨 아래 layer다.
    StringView layer;
    // 모든 layer를 병합한 값을 쓴다.
    bool isMerged = false;
    // 지형의 region마다 파일 하나로 나눈다(9.8.6절).
    bool isPerRegion = false;
    // 나눈 파일의 세로 번호를 아래에서부터 센다. isPerRegion일 때만 준다.
    bool flipY = false;
};

} // namespace rocks
