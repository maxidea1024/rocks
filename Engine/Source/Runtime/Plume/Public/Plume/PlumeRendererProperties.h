#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 이미터 렌더러 설정의 추상 기반이다(Docs/Design/Plume/10-Renderers.ko.md, UE
// UNiagaraRendererProperties). 이미터 버전의 하위 객체로 산다. 구체 렌더러(sprite·ribbon·mesh·light
// 등)와 공통 필드(정렬 힌트·motion vector·platforms)는 PU6·PU7·PU12·PU15에서 더한다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_PLUME_API PlumeRendererProperties : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeRendererProperties(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 끈 렌더러는 장면 표현을 만들지 않는다(UE bIsEnabled).
    ROCKS_PROPERTY() bool enabled = true;
};

} // namespace rocks
