#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 스켈레톤 커브와 그 커브를 연결한 메시 본 하나다(SkeletonCurveInfo::linkedBones, UE
// FCurveMetaData::LinkedBones). 본을 여럿 연결한 커브는 본마다 하나씩 있다. 슬롯
// 레이어(Docs/Design/AnimationComposition 7.2절)와 애니메이션 그래프의 본별
// 섞기(Docs/Design/AnimationGraph 14.8절)가 커브가 가지에 속하는지 보는 데 쓴다.
struct AnimationBoneCurve {
    Name curve;
    // 메시 본 번호다.
    uint16 bone = 0;
};

} // namespace rocks
