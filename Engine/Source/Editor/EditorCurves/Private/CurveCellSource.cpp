#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellSource.h"

namespace rocks::editor {

namespace {

// 고치지 못하는 곡선의 색을 흐리는 몫이다.
constexpr float FadedDesaturation = 0.35f;

} // namespace

CurveCellSource::CurveCellSource(Allocator& allocator, const LinearColor& color) noexcept
    : CurveCellCopy(allocator), TangentCurveSource(allocator, CurveCellCopy::curve, Text(), color) {
}

const Text& CurveCellSource::Name() const noexcept {
    return name;
}

LinearColor CurveCellSource::Color() const noexcept {
    const LinearColor color = TangentCurveSource::Color();
    return faded ? color.Desaturated(FadedDesaturation) : color;
}

uint64 CurveCellSource::Revision() noexcept {
    if (onPoll.IsBound()) {
        onPoll.Execute();
    }

    return TangentCurveSource::Revision();
}

void CurveCellSource::OnChanged(ui::EditChange) noexcept {
    if (onChanged.IsBound()) {
        onChanged.Execute();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
