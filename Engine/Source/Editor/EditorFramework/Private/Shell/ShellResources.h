#pragma once

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <UiCore/StyleRegistry.h>

namespace rocks::editor {

// 셸 부품이 읽는 스타일이다(Docs/Design/RocksStrata 16.13절). 모두 셸 화면보다 오래 산다.
struct ShellResources {
    const ui::StyleRegistry& styles;
    // StrataStyle 집합이다(styles에 등록된 것).
    const ui::StyleSet& strata;
};

// StrataStyle 값을 찾는다(부모 EditorStyle까지). 없으면 계약 위반이라 Error와 NotFound다.
template <typename T>
Result<T> FindShellStyle(const ShellResources& resources, StringView key) noexcept {
    const T* found = resources.styles.FindStyle<T>(resources.strata, key);
    if (!found) {
        Log::Error(LogEditorFramework, "Shell style '{Key}' is missing from {Set}", key,
                   StrataStyleName);
        return Result<T>::Failure(ErrorCode::NotFound);
    }

    return Result<T>::Success(*found);
}

} // namespace rocks::editor
