#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/RendererInfoPortBase.h>

namespace rocks {

// 같은 시스템 이미터의 mesh 렌더러 메시 수·경계를 읽는 포트다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.1–9.14.3절, UE UNiagaraDataInterfaceMeshRendererInfo).
// 함수 셋(판 1): GetNumMeshes, GetMeshLocalBounds(MeshIndex → 최소·최대·크기), GetSubUVDetails.
// 멤버 핀은 "MeshRendererInfo"다. User 선언을 받지 않는다(서술 classFlags — 9.14.4절). 메시 경계는
// 실행 객체를 만들 때 메시 경계 찾기(PlumePortRuntimeSource::meshBounds)로 얻고 원소 scale을
// 곱한다(UE 확장 경계 × Scale).
//
// 사용 예(모듈 입력 포트 기본값이 같은 이미터 판의 mesh 렌더러를 가리킴):
//   registry.SetReference(access, port, port.meshRenderer, meshRenderer);
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다. 실행 객체의 VM 함수는 worker가 동시에
// 부른다(읽기만).
ROCKS_CLASS()
class ROCKS_PLUME_API MeshRendererInfoPort final : public RendererInfoPortBase {
    ROCKS_GENERATED_BODY()

public:
    explicit MeshRendererInfoPort(Allocator& allocator) noexcept;

    // 참조가 같은 handle인가(UE Equals — 포인터 비교, 둘 다 비면 같다).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 참조를 옮긴다(UE CopyToInternal). 오류: 비지 않은 참조인데 target.sourceRegistry null
    // InvalidArgument, 다른 Registry 사이에서 비지 않은 참조 Unsupported, SetReference 오류.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 렌더러 SubUV 값과 메시 원소마다 경계를 복사한 실행 객체다(빈 참조면 메시 0개·렌더러 기본값).
    // 경계를 얻지 못한 메시(NotFound·NoRenderData)는 0 상자와 Warning이다(source.warnedMeshes가
    // 있으면 메시마다 한 번). 오류: 참조가 있는데 문맥 없음 InvalidArgument, 메시 참조가 있는
    // 원소가 있는데 찾기 없음 InvalidArgument(원소가 모두 빈 참조면 찾기가 없어도 된다), 빌리기
    // 오류, class 다름 TypeMismatch, 찾기 Failed의 오류, 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
    ObjectHandle RendererHandle() const noexcept override;

    // 읽을 mesh 렌더러다(UE MeshRenderer, 기본 빈 참조).
    ROCKS_PROPERTY() ObjectRef<PlumeMeshRendererProperties> meshRenderer;
};

} // namespace rocks
