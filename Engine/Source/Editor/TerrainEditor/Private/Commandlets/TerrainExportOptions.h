#pragma once

#include "TerrainCommandUsage.h"

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>

namespace rocks {

// terrain-export의 인자다(Docs/Design/Terrain 8.9.8절 명령줄). 문자열은 받은 인자를 빌린다.
struct TerrainExportOptions {
    static constexpr StringView Usage =
        "usage: --run=terrain-export --level=</Game/...> --file=<heightmap> [--terrain=<label>] "
        "[--layer=<name>|--merged]\n";

    // args를 out에 읽는다. 틀렸으면 까닭을 돌려주고 out은 쓰지 않는다.
    static Optional<TerrainCommandUsage> Read(Span<const StringView> args,
                                              TerrainExportOptions& out) noexcept;

    StringView level;
    StringView file;
    // 비어 있으면 레벨의 하나뿐인 지형이다.
    StringView terrain;
    // 비어 있으면 맨 아래 layer다.
    StringView layer;
    // 모든 layer를 병합한 높이를 쓴다.
    bool isMerged = false;
};

} // namespace rocks
