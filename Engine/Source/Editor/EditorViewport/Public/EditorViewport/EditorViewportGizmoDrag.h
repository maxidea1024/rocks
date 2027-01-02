#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportSnap.h>

namespace rocks::editor {

// gizmo 끌기 결과다(시작 대비 — 걸음마다 누적하지 않는다). 쓰는 쪽이 시작 값에 적용한다.
struct EditorViewportGizmoDelta {
    // world 이동(cm)이다.
    Vec3d translation{};
    // world 회전(틀 원점 둘레)이다.
    Quatd rotation = Quatd::Identity();
    // 틀 축(X·Y·Z)별 크기 비다(잡지 않은 축은 1, 원점을 지나 끌면 음수).
    Vec3d scale{1.0, 1.0, 1.0};
};

// 끌기 가이드가 쓰는 끌기 상태다(Docs/Design/RocksStrata 42.8절 8). 끌기가 없으면 part가 None이다.
struct EditorViewportGizmoDragInfo {
    EditorViewportGizmoPart part = EditorViewportGizmoPart::None;
    // 시작 틀 원점(cm)과 세 축(단위)이다.
    Vec3d origin{};
    Vec3d axes[3]{};
    // 마지막 걸음의 커서 자리(물리 픽셀)다.
    Vec2d pixel{};
    // 마지막 걸음의 이동(cm)이다.
    Vec3d translation{};
    // 회전 부채꼴이다: 잡은 방향(arcStart, 단위)을 arcAxis 둘레로 angle(라디안)만큼 돌린 것이 지금
    // 방향이다. 고리 끌기가 아니면 축과 방향이 0이다(arcball은 angle에 돈 각만 준다).
    Vec3d arcAxis{};
    Vec3d arcStart{};
    double angle = 0.0;
    // 잡은 고리 점이 커서를 따라가는가다(거짓이면 화면 접선 끌기 — 커서 점선이 없다).
    bool followsCursor = false;
    // 마지막 걸음의 축(X·Y·Z)별 크기 비다.
    Vec3d scale{1.0, 1.0, 1.0};
    // 축(X·Y·Z)마다 크기 끌기로 끈 물리 픽셀이다.
    Vec3d scalePixels{};
};

// gizmo 끌기 수학이다(Docs/Design/RocksStrata 42.8절 4 — UE TRS gizmo: 이동은 상호작용 평면,
// 회전은 ScreenArc·고리 면이 옆으로 서면 화면 접선, arcball, 크기는 UE FromStart·Directional —
// 누른 자리에서 화면 축 방향으로 끈 거리 / 고정 길이). 시작 때
// 틀·투영을 고정하고 Update마다 시작 픽셀과 지금 픽셀로 다시 셈한다.
//
// 사용 예:
//   EditorViewportGizmoDrag drag;
//   if (drag.Begin(*projection, state, part, cursor)) {
//       const EditorViewportGizmoDelta delta = drag.Update(cursorNow);
//       // 시작 위치 + delta.translation ...
//   }
class ROCKS_EDITORVIEWPORT_API EditorViewportGizmoDrag {
public:
    // part 끌기를 pixel에서 시작한다. part가 None이거나, state 틀을 이 투영에서 볼 수 없거나, 시작
    // 광선이 상호작용 평면을 못 맞히거나, 끌 화면 방향을 정할 수 없으면(축이 눈과 나란함 등)
    // 거짓이다(끌기 없음).
    bool Begin(const EditorViewportProjection& projection, const EditorViewportGizmoState& state,
               EditorViewportGizmoPart part, const Vec2d& pixel) noexcept;

    // 지금 pixel의 변화다. 끌기가 없으면 변화 없음이다. 광선이 상호작용 평면과 거의 나란한 걸음은
    // 앞 걸음 값을 둔다.
    //
    // snap의 격자에 맞춘다(42.11절 5): 이동과 회전은 이미 움직인 데서 남은 양을 맞춰 더하므로 끄는
    // 중에 격자를 바꿔도 지금 자리에서 이어진다. 걸음마다 다른 값을 주어도 된다.
    EditorViewportGizmoDelta Update(const Vec2d& pixel,
                                    const EditorViewportSnap& snap = {}) noexcept;

    // 쓰는 쪽이 장면에 맞춰 바꾼 이번 걸음의 이동(cm — 표면·Actor 스냅)이다. Info의 값만 바뀐다.
    // 다음 Update는 이것을 잊는다.
    void ShowTranslation(const Vec3d& translation) noexcept {
        shownTranslation_ = translation;
    }

    // 끌기를 끝낸다(상태를 지운다).
    void End() noexcept;

    bool IsActive() const noexcept {
        return part_ != EditorViewportGizmoPart::None;
    }

    EditorViewportGizmoPart Part() const noexcept {
        return part_;
    }

    // 지금 끌기 상태다(가이드 — 끌기가 없으면 part가 None).
    EditorViewportGizmoDragInfo Info() const noexcept;

private:
    // 원점을 지나는 normal 평면에 pixel 광선을 맞힌 점이다(거의 나란하면 빈 값).
    Optional<Vec3d> HitPlane(const Vec2d& pixel, const Vec3d& normal) const noexcept;
    // 화면 픽셀 차이를 화면 평면 world 방향(오른쪽·위)으로 바꾼다(픽셀 단위 길이).
    Vec3d ScreenVector(const Vec2d& offset) const noexcept;

    EditorViewportGizmoDelta Translate(const Vec2d& pixel, double grid) noexcept;
    EditorViewportGizmoDelta Rotate(const Vec2d& pixel, double grid) noexcept;
    EditorViewportGizmoDelta Scale(const Vec2d& pixel, double grid) const noexcept;

    Optional<EditorViewportProjection> projection_;
    EditorViewportGizmoPart part_ = EditorViewportGizmoPart::None;
    Vec3d origin_{};
    Vec3d axes_[3]{};
    Vec3d viewDirection_{};
    Vec2d originPixel_{};
    Vec2d startPixel_{};
    // 마지막 걸음의 커서 자리다(가이드).
    Vec2d pixel_{};
    double unitPixels_ = 0.0;
    // 잡을 때의 고리 반지름(요소 단위)과 크기 끌기 나눗수(픽셀)다.
    double ringRadius_ = 0.0;
    double scaleDivisor_ = 1.0;
    // 이동·회전 상호작용 평면 법선과 시작 맞힘점이다.
    Vec3d planeNormal_{};
    Vec3d startHit_{};
    // 회전: 화면 접선 끌기를 쓰는가, 화면 접선 방향(단위), 지금까지 각(라디안)·앞 걸음 원시 각이다.
    bool tangentPull_ = false;
    Vec2d screenTangent_{};
    // 회전: 원점에서 본 잡은 방향(단위)이다.
    Vec3d arcStart_{};
    double angle_ = 0.0;
    double lastRawAngle_ = 0.0;
    // 스냅으로 이미 움직인 양이다: 이동은 틀 축별 성분(cm), 회전은 각(라디안 — 스냅이 꺼졌으면
    // angle_와 같다). 앞 걸음이 스냅을 썼는가도 기억한다.
    Vec3d applied_{};
    double appliedAngle_ = 0.0;
    bool wasSnapped_ = false;
    // 크기: 끌 화면 방향(단위, 화면 y 아래)이다.
    Vec2d scaleDirection_{};
    // ShowTranslation이 준 값이다.
    Optional<Vec3d> shownTranslation_;
    // 앞 걸음 결과다(맞힘 실패 걸음이 둔다).
    EditorViewportGizmoDelta last_{};
};

} // namespace rocks::editor
