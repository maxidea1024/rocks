#pragma once

#include "TerrainCommandUsage.h"

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// terrain-grass의 인자다(Docs/Design/Terrain 6.8.2절 "명령 terrain-grass"). 문자열은 받은 인자를
// 빌린다.
struct TerrainGrassOptions {
    static constexpr StringView Usage =
        "usage: --run=terrain-grass --level=</Game/...> [--rebuild]\n";

    // args를 out에 읽는다. 틀렸으면 까닭을 돌려주고 out은 쓰지 않는다. 오류: 할당 실패 OutOfMemory.
    static Result<Optional<TerrainCommandUsage>> Read(Span<const StringView> args,
                                                      TerrainGrassOptions& out) noexcept;

    StringView level;
    // 낡지 않은 grass map도 다시 만든다.
    bool isRebuild = false;
};

} // namespace rocks
