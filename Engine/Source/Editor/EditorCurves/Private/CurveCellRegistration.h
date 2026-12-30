#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class InspectorValueEditors;

// 곡선 칸의 등록 주인 이름이다.
inline constexpr StringView CurveCellOwner = "EditorCurves";

// 커브 원천 셋(FloatCurveSource, VectorCurveSource, ColorCurveSource)의 곡선 칸과 그 External Curve
// 행의 칸을 올린다(Docs/Design/RocksStrata 29.8절 ST6d23). 내릴 때는
// UnregisterOwner(CurveCellOwner)다. 실패하면 올린 것이 없다. 오류는
// InspectorValueEditors::RegisterStruct와 같다.
//
// 사용 예:
//   if (auto made = RegisterCurveCells(inspector->ValueEditors()); !made) { return made; }
Result<void> RegisterCurveCells(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
