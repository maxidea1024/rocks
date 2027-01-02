#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// 곡선 하나에 넣을 키와, 넣은 뒤 지울 옛 키다(CurveView::ReplaceKeys).
struct CurveKeyReplacement {
    explicit CurveKeyReplacement(Allocator& allocator) noexcept
        : add(allocator), remove(allocator), added(allocator) {
    }

    CurveId curve = CurveId::None;
    CurveSource* source = nullptr;
    Array<CurveKeyView> add;
    Array<CurveKeyHandle> remove;
    // 넣은 키의 핸들이다(add와 같은 순서). ReplaceKeys가 채운다.
    Array<CurveKeyHandle> added;
};

} // namespace rocks::ui
