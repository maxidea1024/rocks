#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <World/SceneComponent.h>

namespace rocks::ui {

// 한 플레이어의 이번 프레임 시점이다(Docs/Design/UiToolkit 53.11.4절 1항). 호스트가 그 플레이어의
// 장면을 그린 값과 같게 준다(흔들기(jitter)는 뺀다).
//
// 사용 예:
//   WorldWidgetPlayerView view;
//   view.viewProjection = camera.viewProjection;
//   view.origin = camera.location;
//   view.rectSize = {1920, 1080};
//   (void)world.GetSubsystem<WorldWidgetSubsystem>()->SetPlayerView(0, view);
struct ROCKS_UIWORLD_API WorldWidgetPlayerView {
    Mat4d viewProjection = Mat4d::Identity();
    // 카메라의 월드 위치다(화면 위젯의 앞뒤 순서).
    Vec3d origin{};
    // 이 플레이어 장면이 차지하는 자리다(게임 viewport 지역 픽셀).
    Vec2 rectMin{};
    Vec2 rectSize{};
    // 이 플레이어의 마우스 자리다(rectMin과 같은 좌표). 마우스가 없거나 화면 밖이면 hasPointer가
    // 거짓이다.
    Vec2 pointer{};
    bool hasPointer = false;

    // 자리가 유한하고 크기가 0보다 크다.
    bool IsValid() const noexcept;
    // 상자의 일부라도 화면 네 변 안쪽일 수 있는지다. 확실히 밖일 때만 거짓이다(앞뒤 깊이 면은 보지
    // 않고, 상자 전체가 카메라 뒤면 거짓).
    bool MightSee(const ComponentBounds& bounds) const noexcept;
    // 화면의 pixel을 지나는 광선이다(UE DeprojectScreenToWorld — 가까운 면에서 시작하고 방향의
    // 길이는 1). 깊이는 reverse-Z(가까운 면 1)로 읽는다. 행렬을 되돌릴 수 없으면 거짓이다.
    bool RayThrough(Vec2 pixel, Vec3d& start, Vec3d& direction) const noexcept;
};

} // namespace rocks::ui
