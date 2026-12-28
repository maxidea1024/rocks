#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetCurve.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <PoseRetarget/RetargetPelvisMotion.h>

namespace rocks {

// step 하나가 한 프레임에서 보고 고치는 것이다(Docs/Design/PoseRetarget 2.4절).
struct RetargetFrame {
    // 원본의 본마다의 component 변환이다. 모든 본이 있고 크기는 1이다.
    Span<const Transform3d> source;
    // 대상의 pose다. 앞 step들의 결과다.
    IkPose& target;
    RetargetPelvisMotion pelvis = {};
    // 앞 프레임에서 지난 시간이다(초). 0이면 기억을 바꾸지도 지우지도 않는다. 자세를 물어보기만
    // 하는 때일 수 있다.
    double deltaSeconds = 0.0;
    // RetargetInput의 것이다. componentMotion은 유한하고 크기가 1이다.
    Span<const RetargetCurve> curves = {};
    Transform3d componentMotion = Transform3d::Identity();
    // 매 프레임 바뀌는 칸에 쓴다. 이미 step의 설정에 들어 있다.
    Span<const RetargetGameValue> gameValues = {};
    // 대상 메시의 LOD다. 안에 든 step의 lodLimit에 쓴다.
    uint32 lod = 0;
    // 거짓이면 IK를 풀지 않는다(4.1절).
    bool isIkEnabled = true;
    // step이 찾았으나 curves에 없는 첫 커브다. 결과에 적는다.
    Name missingCurve = {};
    // 이어진 칸이 찾았으나 gameValues에 없는 첫 게임 값이다. 결과에 적는다.
    Name missingGameValue = {};
};

} // namespace rocks
