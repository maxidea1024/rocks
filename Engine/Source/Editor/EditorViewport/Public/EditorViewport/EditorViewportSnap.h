#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// 편집 viewport 스냅의 계산이다(Docs/Design/RocksStrata 42.11절 5). 값만 다룬다: 설정은
// EditorViewportSnapping이 읽고, 끌기에는 EditorViewportGizmoDrag가 적용한다.
namespace rocks::editor {

// 지금 적용할 격자다. 0이면 그 맞춤이 꺼져 있다.
struct EditorViewportSnap {
    // 이동 격자(cm)다.
    double location = 0.0;
    // 회전 격자(라디안)다.
    double rotation = 0.0;
    // 크기 격자(비)다.
    double scale = 0.0;
    // 크기를 바꿀 때 축 사이의 비를 지킨다. 거짓이면 축마다 결과를 격자에 맞춘다.
    bool preserveNonUniformScale = true;
};

// value를 increment의 가장 가까운 배수로 맞춘다(UE GizmoMath::SnapToIncrement). 정확히 가운데면
// 0에 가까운 쪽이다. 0에 대해 대칭이다. increment가 양수가 아니면 value 그대로고, value가 유한하지
// 않으면 0이다.
//
// 사용 예:
//   SnapToIncrement(14.0, 10.0);    // 10
//   SnapToIncrement(-15.0, 10.0);   // -10
ROCKS_EDITORVIEWPORT_API double SnapToIncrement(double value, double increment) noexcept;
// 성분마다 맞춘다.
ROCKS_EDITORVIEWPORT_API Vec3d SnapToIncrement(const Vec3d& value, double increment) noexcept;

// value를 grid의 격자점에 맞춘다(UE FMath::GridSnap). 정확히 가운데면 큰 쪽이다. 배치한 자리처럼
// world 격자에 놓을 때 쓴다. grid가 양수가 아니거나 value가 유한하지 않으면 value 그대로다.
ROCKS_EDITORVIEWPORT_API double SnapToGrid(double value, double grid) noexcept;
ROCKS_EDITORVIEWPORT_API Vec3d SnapToGrid(const Vec3d& value, double grid) noexcept;

// 크기 끌기의 변화(비 − 1)를 맞춘 값이다. 격자가 1보다 크면 결과가 격자의 배수가 되게 한다(격자
// 10에서 시작 크기의 10배, 20배 — UE UEditorTRSGizmo::SnapScaleDelta).
ROCKS_EDITORVIEWPORT_API double SnapScaleChange(double change, double grid) noexcept;

} // namespace rocks::editor
