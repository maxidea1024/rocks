#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 원근 카메라의 전역 near clip(cm)이다(UE GNearClippingPlane — Docs/Design/EngineRuntime 37.14절).
// CVar world.camera.near_clip_plane의 값이고 기본은 10, 가장 작은 값은 1이다. 손에 든 무기처럼 아주
// 가까운 물체가 잘리면 줄인다. 프로젝트의 기본값은 Config에, 실행 중의 값은 콘솔에 쓴다.
//
// 이 스레드에 묶인 설정 문맥의 값을 읽는다. 문맥이 없으면(도구, 시험) 기본값이다.
ROCKS_WORLD_API double GlobalPerspectiveNearClipPlane() noexcept;

// 카메라의 near clip을 실제로 쓸 거리(cm)로 바꾼다(UE
// FMinimalViewInfo::GetFinalPerspectiveNearClipPlane). 0보다 크면 그 값이고, 0 이하면 전역 값이다.
//
// 사용 예(카메라로 view를 채울 때):
//   view.nearPlane = ResolvePerspectiveNearClipPlane(camera.perspectiveNearClipPlane);
ROCKS_WORLD_API double ResolvePerspectiveNearClipPlane(double nearClipPlane) noexcept;

// 위 CVar를 등록한다(World 모듈의 RegisterSettings가 부른다). 오류: 등록 오류 그대로.
ROCKS_WORLD_API Result<void> RegisterCameraSettings(config::ConfigContext& context) noexcept;

} // namespace rocks
