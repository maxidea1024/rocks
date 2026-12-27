#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <PoseRetarget/RetargetChainMap.h>
#include <PoseRetarget/RetargetCurveOutput.h>
#include <PoseRetarget/RetargetLodLimit.h>
#include <PoseRetarget/RetargetRig.h>
#include <PoseRetarget/RetargetSourceScale.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/RetargetStepDrivers.h>

namespace rocks {

// 리타깃의 실행 사본이다(Docs/Design/PoseRetarget 2.1절). 다 채운 뒤 SharedPtr<const
// RetargetTemplate>으로 넘기고, 그 뒤에는 바꾸지 않는다. 그래서 여러 메시와 스레드가 함께 쓴다.
struct RetargetTemplate {
    struct Step {
        // 메시의 LOD가 이 값보다 크면 쉰다. 음수면 늘 돈다.
        static constexpr int32 EveryLod = EveryRetargetLod;

        // 에셋의 step 목록에서의 번호다. 꺼진 step이 있으면 이 목록의 번호와 다르다.
        uint32 index = 0;
        int32 lodLimit = EveryLod;
        // 메시에 연결하지 않은 step이다. CloneUnbound로 복사해 쓴다.
        UniquePtr<const RetargetStep> step;
        // 매 프레임 바뀌는 칸이다. 없으면 비어 있다.
        SharedPtr<const RetargetStepDrivers> drivers = {};
    };

    explicit RetargetTemplate(Allocator& allocator) noexcept
        : name(allocator), source(allocator), target(allocator), chainMap(allocator),
          steps(allocator), curves(allocator), profiles(allocator) {
    }

    RetargetTemplate(const RetargetTemplate&) = delete;
    RetargetTemplate& operator=(const RetargetTemplate&) = delete;

    // 로그에 적을 이름이다.
    String name;
    RetargetRig source;
    RetargetRig target;
    // 대상 사슬마다 한 줄이다. 같은 대상 사슬을 두 번 적으면 앞의 것을 쓴다.
    Array<RetargetChainMap> chainMap;
    // 적은 차례대로 돈다.
    Array<Step> steps;
    // 모든 step보다 먼저 원본에 듣는다.
    RetargetSourceScale sourceScale;
    // 부르는 쪽이 MapRetargetCurves에 준다. pose를 옮기는 데는 쓰지 않는다.
    RetargetCurveOutput curves;
    // 켠 프로필의 이름이다. 켠 차례다. 디버그 표시가 보인다.
    Array<Name> profiles;
};

} // namespace rocks
