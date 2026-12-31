#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Optional.h>

// 셸 self-test가 부르는 창 검사(SelfCheck)가 캐릭터의 자세를 읽는 것이다. 시간이나 실행 표시만 보면
// 자세가 캐릭터에 닿지 않아도 통과한다. 클립은 MakeSelfCheckTurnClip(SelfCheckAssets.h)으로 만든다.
namespace rocks::editor {

class AnimationPreview;

// 숙이는 클립의 각도(도)다.
inline constexpr float SelfCheckBendDegrees = 60.0f;
// 숙였다고 볼 각도(도)다.
inline constexpr float SelfCheckBentDegrees = 45.0f;

// 캐릭터의 마지막 본이 지금 향하는 쪽이다. 장면이 없거나 아직 자세가 없으면 비어 있다.
//
// 사용 예:
//   const Optional<Quat> rest = ReadSelfCheckLastBone(preview);
//   // 숙이는 클립을 재생한 뒤:
//   const bool isBent = SelfCheckTurnDegrees(preview, *rest) >= SelfCheckBentDegrees;
Optional<Quat> ReadSelfCheckLastBone(const AnimationPreview& preview) noexcept;

// 마지막 본이 rest에서 돌아간 각도(도)다. 자세가 없으면 0이다.
float SelfCheckTurnDegrees(const AnimationPreview& preview, const Quat& rest) noexcept;

} // namespace rocks::editor
