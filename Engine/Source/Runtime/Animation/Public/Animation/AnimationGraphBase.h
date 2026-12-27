#pragma once

#include <AssetRuntime/Package.h>

namespace rocks {

// 애니메이션 그래프 에셋의 추상 기반이다(Docs/Design/AnimationGraph 19.9절). 그래프의 내용을 모르는
// 아래 모듈이 그래프를 가리킬 때 쓴다. AnimationGraph만 잇는다.
//
// 사용 예(메시의 필드):
//   ROCKS_PROPERTY(Edit, Category = "Animation") ObjectRef<AnimationGraphBase> postProcessGraph;
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_ANIMATION_API AnimationGraphBase : public Asset {
    ROCKS_GENERATED_BODY()
};

} // namespace rocks
