#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMeshRenderInfo.h>
#include <Plume/PlumeMeshRenderInfoStatus.h>

namespace rocks {

// 메시 목록 풀이가 정적 메시 그리기 정보와 머티리얼 여부를 얻는 자리다(Docs/Design/Plume/
// 10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절). 런타임은 EnginePlume
// PlumeRegistryMeshRenderInfoLookup(Registry를 잠깐 빌림), 편집기 미리보기(PU17)는 그리는 데이터로
// 구현한다.
//
// 사용 예:
//   class MyLookup final : public PlumeMeshRenderInfoLookup { ... };
//
// 스레드: 풀이를 부르는 스레드(게임 스레드 — 자산 Registry 소유 스레드)에서 부른다.
class PlumeMeshRenderInfoLookup {
public:
    virtual ~PlumeMeshRenderInfoLookup() noexcept = default;

    // mesh의 정보를 out에 채운다(먼저 out.Clear()로 되돌린다). Found가 아니면
    // out은 그 빈 상태다. 빈 handle은 NotFound다.
    // 오류: NotFound·StaleHandle·Destroyed·TypeMismatch 밖의 열기 오류(OutOfMemory·Busy·
    // WrongThread 등), slots·lodScreenSizes 할당 실패.
    virtual Result<PlumeMeshRenderInfoStatus> Find(ObjectHandle mesh,
                                                   PlumeMeshRenderInfo& out) const noexcept = 0;

    // object가 살아 있는 MaterialBase 파생 객체인가(빈 handle은 거짓).
    virtual bool IsMaterial(ObjectHandle object) const noexcept = 0;

    // mesh가 살아 있는 정적 메시 객체인가(빈 handle은 거짓). 장면이 앞 풀이의 메시가 사라졌는지
    // 볼 때 쓴다(다시 저장한 메시는 옛 handle이 죽는다
    // — 10.21-Pu7eRenderConnection.ko.md 10.21.5절).
    virtual bool IsLiveMesh(ObjectHandle mesh) const noexcept = 0;
};

} // namespace rocks
