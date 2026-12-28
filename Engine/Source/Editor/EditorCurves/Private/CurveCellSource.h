#pragma once

#include "CurveCellCopy.h"

#include <Core/Delegate.h>
#include <ToolElements/Curves/TangentCurveSource.h>

namespace rocks::editor {

// 곡선 칸이 화면에 올리는 곡선 하나다. 값의 작업 사본(curve)을 쥔다. 바뀌면 onChanged를, 화면이
// 프레임마다 새 값을 물으면 그 전에 onPoll을 부른다.
//
// 사용 예:
//   auto source = UniquePtr<CurveCellSource>::TryMake(allocator, allocator, color);
//   source.Value()->onChanged = Delegate<void()>::CreateLambda([this]() noexcept { Write(0); });
class CurveCellSource final : private CurveCellCopy, public ui::TangentCurveSource {
public:
    CurveCellSource(Allocator& allocator, const LinearColor& color) noexcept;

    using CurveCellCopy::curve;

    const Text& Name() const noexcept override;
    // 다른 에셋의 곡선이면 흐리다.
    LinearColor Color() const noexcept override;
    uint64 Revision() noexcept override;

    Text name;
    bool faded = false;
    Delegate<void()> onChanged;
    Delegate<void()> onPoll;

protected:
    void OnChanged(ui::EditChange change) noexcept override;
};

} // namespace rocks::editor
