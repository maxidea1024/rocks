#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 끝난 동작의 결과다(Docs/Design/RocksStrata 22.5절 ST8a5b 1·7). 화면은 changed면 모델을 다시
// 만들고 select 경로들을 고른다. renameFirst면 첫 경로의 이름 편집을 시작한다(복제 하나).
struct AssetBrowserActionResult {
    explicit AssetBrowserActionResult(Allocator& allocator) noexcept : select(allocator) {
    }

    Array<String> select;
    bool changed = false;
    bool renameFirst = false;
};

} // namespace rocks::editor
