#pragma once

#include <Core/Guid.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 임포트 계획 한 줄이다(Docs/Design/RocksStrata 23장 23.4절 세부 2). source는 원본 OS 경로,
// target은 정리한 이름의 대상 논리 경로(정규화한 텍스트), key는 그 비교 키(같은 일괄 예약 키),
// importerId는 세션이 고른 임포터다(충돌의 Overwrite 갈래 판정).
struct AssetBrowserImportItem {
    explicit AssetBrowserImportItem(Allocator& allocator) noexcept
        : source(allocator), target(allocator), key(allocator) {
    }

    AssetBrowserImportItem(AssetBrowserImportItem&&) noexcept = default;
    AssetBrowserImportItem& operator=(AssetBrowserImportItem&&) noexcept = default;

    String source;
    String target;
    String key;
    Guid importerId{};
};

} // namespace rocks::editor
