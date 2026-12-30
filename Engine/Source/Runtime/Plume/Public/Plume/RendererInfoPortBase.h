#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 렌더러 정보 포트 둘(Sprite·Mesh)의 공통 기반이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.1절). 렌더러 참조 검사(공용 사본 함수·편집기 피드백 —
// 9.14.6·9.14.7절)가 하위 class를 몰라도 가리키는 렌더러를 읽게 한다. Abstract라 포트 서술을
// 등록하지 않는다.
//
// 사용 예(참조 검사 — 포트 class가 이 기반의 하위인지 먼저 본 뒤):
//   auto borrowed = registry.Resolve<RendererInfoPortBase>(access, port);
//   const ObjectHandle renderer = borrowed.Value().Get().Value()->RendererHandle();   // 빈 참조면
//   null
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(Abstract)
class ROCKS_PLUME_API RendererInfoPortBase : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit RendererInfoPortBase(Allocator& allocator) noexcept;

    // 가리키는 렌더러 속성 객체 handle이다(빈 참조면 null).
    virtual ObjectHandle RendererHandle() const noexcept = 0;
};

} // namespace rocks
