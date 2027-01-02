#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>

// 변환 gizmo의 끌기 가이드 계산이다(Docs/Design/RocksStrata 42.8절 8 — UE 5.8 TRS gizmo의 점선·
// 회전 부채꼴·값 글). 화면 도형만 만든다: 그리기는 EditorViewportGizmoGuideView(UI 층 — STD286)다.
namespace rocks::editor {

class EditorViewportProjection;

// 점선 하나다. 자리와 길이는 모두 viewport 물리 픽셀이다.
struct EditorViewportGizmoGuideLine {
    Vec2d start{};
    Vec2d end{};
    LinearColor color{};
    double thickness = 0.0;
    // 점과 틈의 길이다.
    double dash = 0.0;
    // 점 무늬의 시작 자리다(화면 밖 앞부분을 잘라도 무늬가 흐르지 않는다).
    double dashOffset = 0.0;

    bool operator==(const EditorViewportGizmoGuideLine&) const noexcept = default;
};

// 값 글의 종류다(이동 거리 cm · 회전 각 도 · 크기 비).
enum class EditorViewportGizmoGuideValue : uint8 {
    None,
    Distance,
    // 축마다의 이동 거리(cm)다(평면·가운데 이동).
    AxisDistances,
    Angle,
    Ratio
};

// 값 글과 그 상자 자리(물리 픽셀)다. kind가 None이면 글이 없다.
struct EditorViewportGizmoGuideLabel {
    EditorViewportGizmoGuideValue kind = EditorViewportGizmoGuideValue::None;
    double value = 0.0;
    // AxisDistances의 값이다: 보일 축의 비트(X 1, Y 2, Z 4)와 그 축으로 간 거리(cm)다.
    uint8 axes = 0;
    double distances[3]{};
    // 상자 가운데다.
    Vec2d center{};
    // 상자가 화면을 벗어날 때 당겨 갈 자리(gizmo 원점)다.
    Vec2d origin{};

    bool operator==(const EditorViewportGizmoGuideLabel&) const noexcept = default;
};

// 가이드 하나의 화면 도형이다.
struct EditorViewportGizmoGuide {
    static constexpr uint32 MaxLines = 3;
    // 부채꼴 한 바퀴의 조각 수다(UE 고리 NumSegments).
    static constexpr uint32 FanSegments = 64;
    // 가운데 점 + 호의 점이다.
    static constexpr uint32 MaxFanPoints = FanSegments + 2;

    EditorViewportGizmoGuideLine lines[MaxLines]{};
    uint32 lineCount = 0;
    // 부채꼴이다: 첫 점이 가운데, 나머지가 호를 따라간 점이다. 점이 둘이면 넓이가 없다(잡은 방향
    // 선만 보인다).
    Vec2d fan[MaxFanPoints]{};
    uint32 fanCount = 0;
    LinearColor fanFill{};
    LinearColor fanOutline{};
    // 0이면 테두리가 없다(arcball 채움).
    double fanOutlineThickness = 0.0;
    // 시작 자리의 원 표시다.
    Optional<Vec2d> originMark{};
    EditorViewportGizmoGuideLabel label{};

    bool operator==(const EditorViewportGizmoGuide&) const noexcept = default;
};

// state 틀·모드와 끌기 drag(EditorViewportGizmoDrag::Info)의 가이드다. 끌기가 없으면 arcball
// hover 채움만 낸다. 그릴 것이 없거나 틀이 이 투영에 보이지 않으면 빈 값이다.
//
// 사용 예:
//   view->SetGuide(MakeEditorViewportGizmoGuide(*projection, state, drag.Info()), dpiScale);
ROCKS_EDITORVIEWPORT_API Optional<EditorViewportGizmoGuide>
MakeEditorViewportGizmoGuide(const EditorViewportProjection& projection,
                             const EditorViewportGizmoState& state,
                             const EditorViewportGizmoDragInfo& drag) noexcept;

// label 값의 글을 out에 붙인다(42.8절 8): 거리는 절댓값이 1 이상인 가장 큰 단위(µm·mm·cm 소수
// 첫째, m·km 둘째 자리), 축마다의 거리는 "X 120.0 cm   Y -30.0 cm",
// 각은 "+45.0°", 비는 "+1.25x"다. kind가 None이면 붙이지 않는다. 오류: 할당
// 실패.
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportGizmoGuideText(const EditorViewportGizmoGuideLabel& label,
                                   StringBuilderBase& out) noexcept;

// 크기 size인 상자를 크기 view인 화면 안(가장자리에서 padding)에 둘 때의 가운데다. center가 안이면
// 그대로, 벗어나면 origin 쪽으로 당긴 가장 가까운 자리, 그 선 위에 자리가 없으면 축마다 자른
// 자리다. 화면이 상자보다 작은 축은 화면 가운데다. 네 값은 같은 단위다.
ROCKS_EDITORVIEWPORT_API Vec2d PlaceEditorViewportGizmoGuideLabel(const Vec2d& center,
                                                                  const Vec2d& origin,
                                                                  const Vec2d& size,
                                                                  const Vec2d& view,
                                                                  double padding) noexcept;

} // namespace rocks::editor
