#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <World/SceneComponent.h>

namespace rocks {

// 한 플레이어의 화면에 그린 장면의 시점이다(UE ULocalPlayer::GetProjectionData —
// Docs/Design/TouchInput.ko.md 5.5절). 호스트가 장면을 그린 값과 같게 준다(흔들기(jitter)는 뺀다).
// 화면 자리와 World 자리를 서로 바꾼다.
//
// 사용 예(호스트, 장면을 그린 뒤):
//   PlayerSceneView view;
//   view.viewProjection = camera.viewProjection;
//   view.origin = camera.location;
//   view.rectSize = {1920, 1080};
//   (void)instance.SetLocalPlayerView(instance.LocalPlayerAt(0), view);
struct ROCKS_GAMEPLAY_API PlayerSceneView {
    Mat4d viewProjection = Mat4d::Identity();
    // 카메라의 월드 위치다.
    Vec3d origin{};
    // 이 플레이어 장면이 차지하는 자리다(게임 viewport 지역 픽셀).
    Vec2 rectMin{};
    Vec2 rectSize{};
    // 마우스 커서가 이 장면 위에 보이고 화면 UI가 가리지 않는다. 마우스의 들어옴·나감은 이때만
    // 판정한다(누름과 놓음은 UI가 처리하지 않은 것만 게임에 오므로 보지 않는다).
    bool cursorOverWorld = false;

    // 값이 유한하고 자리의 크기가 0보다 크다.
    bool IsValid() const noexcept;
    // pixel이 이 장면의 자리 안인지다(왼쪽·위 변은 안, 오른쪽·아래 변은 밖).
    bool Contains(Vec2 pixel) const noexcept;
    // 상자의 일부라도 화면 네 변 안쪽일 수 있는지다. 확실히 밖일 때만 거짓이다(앞뒤 깊이 면은 보지
    // 않고, 상자 전체가 카메라 뒤면 거짓).
    bool MightSee(const ComponentBounds& bounds) const noexcept;
    // 화면의 pixel을 지나는 광선이다(UE DeprojectScreenToWorld — 가까운 면에서 시작하고 방향의
    // 길이는 1). 깊이는 reverse-Z(가까운 면 1)로 읽는다. 행렬을 되돌릴 수 없으면 거짓이고 두 값은
    // 그대로다.
    bool RayThrough(Vec2 pixel, Vec3d& start, Vec3d& direction) const noexcept;
    // World 자리가 화면의 어디인지다(UE ProjectWorldToScreen). 자리 밖의 pixel도 준다. 원근 시점의
    // 카메라 뒤이거나 값이 유한하지 않으면 거짓이고 pixel은 그대로다. 직교 시점은 카메라 뒤도 준다.
    bool Project(const Vec3d& world, Vec2& pixel) const noexcept;
};

} // namespace rocks
