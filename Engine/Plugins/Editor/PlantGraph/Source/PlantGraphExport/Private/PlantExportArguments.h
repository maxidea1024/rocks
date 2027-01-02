#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::plant {

// plant-export의 인수다. 글은 명령행을 빌린다.
struct PlantExportArguments {
    explicit PlantExportArguments(Allocator& allocator) noexcept : sources(allocator) {
    }

    // 그래프의 논리 경로나 AssetId, 폴더다. 적은 차례다.
    Array<StringView> sources;
    StringView project;
    StringView wait;
    bool isForced = false;
    bool isCheck = false;
    bool isHelp = false;
};

// 사용법에 맞지 않으면 거짓이다. 오류: 할당 실패.
Result<bool> ParsePlantExportArguments(Span<const StringView> args,
                                       PlantExportArguments& out) noexcept;

} // namespace rocks::plant
