#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/RendererInfoPortBase.h>

namespace rocks {

// 같은 시스템 이미터의 sprite 렌더러 설정을 읽는 포트다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.1–9.14.3절, UE UNiagaraDataInterfaceSpriteRendererInfo).
// 함수 다섯(판 0): IsValid, GetSourceMode, GetAlignment, GetFacingMode, GetSubUVDetails. 멤버 핀은
// "SpriteRendererInfo"다. User 선언과 System 이름공간을 받지 않는다(서술 classFlags — 9.14.4절).
// 값은 실행 객체를 만들 때 렌더러에서 복사한다(PUD299 — 렌더러를 고친 값은 실행 설정을 다시 만들 때
// 반영된다).
//
// 사용 예(모듈 입력 포트 기본값이 같은 이미터 판의 sprite 렌더러를 가리킴):
//   registry.SetReference(access, port, port.spriteRenderer, spriteRenderer);
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다. 실행 객체의 VM 함수는 worker가 동시에
// 부른다(읽기만).
ROCKS_CLASS()
class ROCKS_PLUME_API SpriteRendererInfoPort final : public RendererInfoPortBase {
    ROCKS_GENERATED_BODY()

public:
    explicit SpriteRendererInfoPort(Allocator& allocator) noexcept;

    // 참조가 같은 handle인가(UE Equals — 포인터 비교, 둘 다 비면 같다).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 참조를 옮긴다(UE CopyToInternal). 오류: 비지 않은 참조인데 target.sourceRegistry null
    // InvalidArgument, 다른 Registry 사이에서 비지 않은 참조 Unsupported, SetReference 오류.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 렌더러 값을 복사한 실행 객체다(빈 참조면 렌더러 기본값). 오류: 참조가 있는데 문맥 없음
    // InvalidArgument, 빌리기 오류(NotFound·StaleHandle·Destroyed), class 다름 TypeMismatch, 할당
    // 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
    ObjectHandle RendererHandle() const noexcept override;

    // 읽을 sprite 렌더러다(UE SpriteRenderer, 기본 빈 참조).
    ROCKS_PROPERTY() ObjectRef<PlumeSpriteRendererProperties> spriteRenderer;
};

} // namespace rocks
