#pragma once

#include <Base/Types.h>
#include <Localization/Loc.h>

namespace rocks::ui {

// 변환 입력의 행이다(Docs/Design/UiToolkit 34.3절 — UE 디테일 패널 Transform 행 Location·Rotation·
// Scale). 성분 번호는 위치·배율이 X·Y·Z(0–2), 회전이 Roll·Pitch·Yaw(0–2 — RotatorInputBox 순서)다.
enum class TransformRow : uint8 {
    Location,
    Rotation,
    Scale,
    // 끝 표지다(행 수).
    Count
};

inline constexpr uint32 TransformRowCount = static_cast<uint32>(TransformRow::Count);
inline constexpr uint32 TransformComponentCount = 3;

// 행 이름이다(UE 디테일 패널 이름 칸 "Location"·"Rotation"·"Scale" — 로그는 Source()).
inline constexpr TextLiteral TransformRowNames[TransformRowCount] = {
    Loc("ToolElements.TransformInput.Location", "Location"),
    Loc("ToolElements.TransformInput.Rotation", "Rotation"),
    Loc("ToolElements.TransformInput.Scale", "Scale")};

} // namespace rocks::ui
