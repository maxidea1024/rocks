#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetGameValue.h>

namespace rocks {

// 한 프레임의 입력이다(Docs/Design/PoseRetarget 2.1절).
struct RetargetInput {
    // 원본 메시의 본마다의 component 변환이다. 길이는 원본의 본 수와 같아야 한다.
    Span<const Transform3f> source;
    // source에 값이 있는 본의 번호다(오름차순). 비어 있으면 모든 본에 있다. 값이 없는 본은 리타깃
    // pose의 모양으로 부모에 잇는다.
    Span<const uint16> sourceEvaluated = {};
    // 앞 프레임에서 지난 시간이다(초). 0이면 발 고정 같은 기억을 바꾸지 않는다. 음수이거나 유한하지
    // 않으면 0으로 보고 알린다.
    double deltaSeconds = 0.0;
    // 원본의 커브다. 발 고정과, 프로필이 커브에 이은 칸이 쓴다. 같은 이름이 둘이면 앞의 것이다.
    Span<const RetargetCurve> curves = {};
    // 프로필이 게임 값에 이은 칸이 쓴다. 이름과 종류는 에셋의 PoseRetarget::gameValues의 것이다.
    // 같은 이름이 둘이면 앞의 것이다.
    Span<const RetargetGameValue> gameValues = {};
    // 앞 프레임의 component 공간에 적은 자리를 이번 공간으로 옮기는 변환이다(2.8절). 고정한 발을
    // 땅에 붙여 두는 데 쓴다. 회전과 이동만 본다. 메시가 세계에서 움직였으면
    // `previousMesh.RelativeToDiscardShear(currentMesh)`다. 움직이지 않았거나 공중에 있으면
    // 기본값이다. 앞 프레임은 deltaSeconds가 0보다 컸던 마지막 Run이다. 0인 프레임에서는 보지
    // 않으므로 그동안 움직인 것을 다음 프레임에 더한다.
    Transform3d componentMotion = Transform3d::Identity();
    // 대상 메시의 LOD다.
    uint32 lod = 0;
    // 거짓이면 IK step이 풀지 않는다. 멀리 있는 캐릭터에서 끈다. 사슬과 골반은 옮긴다.
    bool isIkEnabled = true;
};

} // namespace rocks
