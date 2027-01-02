#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetargetTools/RetargetAlignSide.h>

namespace rocks {

class NamePool;

// captured의 자세로 서는 리타깃 pose를 만들어 더하고 고른다(Docs/Design/PoseRetarget 7.3절 — UE
// Import from Animation Sequence). captured는 클립의 한 프레임처럼 본마다의 local 변환이고, 수는
// reference.referenceLocal과 같다. reference의 pose는 쓰지 않는다. 지은 이름을 준다.
//   - 골반은 메시 공간의 자리와 회전이 captured와 같아진다. 골반 위의 본은 적지 않으므로, 루트가
//     움직인 만큼도 골반이 담는다.
//   - 그 밖의 본은 부모에서 본 회전이 같아진다. 0.05도보다 적게 돈 본은 적지 않는다.
//   - 본의 길이는 옮기지 않는다. 가상 본은 적지 않는다.
// 오류: InvalidArgument(수가 다름, 유한하지 않은 변환, 빈 이름), names의 오류, OutOfMemory. 오류면
// 에셋은 바뀌지 않는다.
//
//   auto made = CaptureRetargetPose(*retarget, RetargetSide::Source, "Walk Frame 3", side, frame,
//                                   names);
ROCKS_POSERETARGETTOOLS_API Result<Name> CaptureRetargetPose(PoseRetarget& retarget,
                                                             RetargetSide side, StringView name,
                                                             const RetargetAlignSide& reference,
                                                             Span<const Transform3f> captured,
                                                             NamePool& names) noexcept;

} // namespace rocks
