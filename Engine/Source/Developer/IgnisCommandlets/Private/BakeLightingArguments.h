#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Ignis/LightBakeSettingOverrides.h>
#include <Progress/CommandProgress.h>

namespace rocks::commandlet_host {

// bake-lighting의 인자다. 글자는 명령줄을 가리킨다.
struct BakeLightingArguments {
    explicit BakeLightingArguments(Allocator& allocator) noexcept
        : levels(allocator), onlyLevels(allocator) {
    }

    StringView project;
    StringView wait;
    // World에 여는 레벨과, 그 가운데 굽는 것이다. onlyLevels가 비면 모두 굽는다.
    Array<StringView> levels;
    Array<StringView> onlyLevels;
    // 비어 있지 않으면 게시하지 않고 이 폴더에 쓴다.
    StringView outputDirectory;
    LightBakeSettingOverrides overrides;
    uint32 threads = 0;
    bool isOnlyIfStale = false;
    bool isKeepingIntermediate = false;
    bool isHelp = false;
    CommandProgressOptions progress;
};

// 명령줄을 읽는다. 잘못된 것이 있으면 거짓이고 problem이 까닭(영어)이거나 잘못된 인자다.
// 오류: OutOfMemory.
ROCKS_IGNISCOMMANDLETS_API Result<bool> ParseBakeLightingArguments(Span<const StringView> args,
                                                                   BakeLightingArguments& out,
                                                                   StringView& problem) noexcept;

} // namespace rocks::commandlet_host
