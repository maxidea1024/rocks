#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class Skeleton;
struct ClipEvent;

// 프로세스 전역 규칙 표의 상한이다.
inline constexpr usize MaxClipEventSettingsRules = 64;

// 이벤트에 실은 설정이 쓸 수 있는 값인지 보는 함수다(Docs/Design/AnimationComposition 8.8절).
// event.settings는 등록한 타입이거나 그 파생이다. skeleton은 이벤트가 든 에셋의 스켈레톤이고, 아직
// 모르면 null이다. 이때 스켈레톤이 필요한 규칙은 보지 않는다.
//
// 결과: 어긴 규칙을 말하는 정적 수명의 영어 문장이다(예: "the target name is empty"). 어긴 것이
// 없으면 null이다. 여러 스레드가 함께 부를 수 있고, 안에서 규칙을 등록하거나 빼지 않는다.
using ClipEventSettingsRule = const char* (*)(const ClipEvent& event,
                                              const Skeleton* skeleton) noexcept;

// type과 그 파생 설정의 규칙을 프로세스 전역 표에 넣는다. 설정의 타입을 가진 모듈이 시작할 때
// 한 번 부르고, 끝날 때 뺀다. 클립과 컴포지션의 검증이 이 표를 쓰므로 쿠킹은 잘못된 설정을
// 거부하고 편집기는 문제 목록에 보여 줄 수 있다. 규칙을 바꾸면 클립과 컴포지션 쿠킹 처리기의 버전
// (AnimationTools)도 올린다. 올리지 않으면 앞서 쿠킹한 결과를 그대로 쓴다.
//
// 사용 예:
//   auto added = RegisterClipEventSettingsRule(TypeIdOf<MotionWarpEventSettings>(), &CheckWarp);
//
// 오류: 빈 id나 null 함수 InvalidArgument, 이미 있음 AlreadyExists, 표가 가득 참
// CapacityExceeded. 어느 스레드에서도 부를 수 있다.
ROCKS_ANIMATION_API Result<void> RegisterClipEventSettingsRule(TypeId type,
                                                               ClipEventSettingsRule rule) noexcept;

// type의 규칙을 뺀다. 돌아온 뒤에는 그 함수가 불리지 않는다. 오류: 없음 NotFound.
ROCKS_ANIMATION_API Result<void> UnregisterClipEventSettingsRule(TypeId type) noexcept;

// event의 설정이 어긴 첫 규칙이다. 설정이 없거나 모두 지키면 null이다. 어느 스레드에서도 부를 수
// 있다.
ROCKS_ANIMATION_API const char* FindClipEventSettingsIssue(const ClipEvent& event,
                                                           const Skeleton* skeleton) noexcept;

} // namespace rocks
