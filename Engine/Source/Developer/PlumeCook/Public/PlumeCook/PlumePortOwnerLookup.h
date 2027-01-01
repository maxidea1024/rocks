#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 포트 객체 사본(PlumeMakePortObjects)이 Object 근원 origin의 그래프 주인을 찾는 길이다
// (Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6절). 쿠킹 처리기는 시스템·slot
// 이미터 사본·해석기가 푼 스크립트 판 handle로, 에디터 실행(PU8d·PU16)은 열린 자산으로 구현한다.
//
// 사용 예(쿠킹):
//   struct CookOwners final : PlumePortOwnerLookup {
//       Result<ObjectHandle> FindSystem() const noexcept override { return Success(system); }
//       ...
//   };
//
// 오류(구현마다 같은 뜻): 찾지 못하면 NotFound다. 돌려준 handle의 class는 부르는 쪽이 빌릴 때
// 본다(TypeMismatch).
// 수명: PlumeMakePortObjects 호출 동안 살아 있으면 된다. 스레드: registry 소유 스레드다.
class PlumePortOwnerLookup {
public:
    virtual ~PlumePortOwnerLookup() noexcept = default;

    // 시스템(PlumeSystem) handle이다.
    virtual Result<ObjectHandle> FindSystem() const noexcept = 0;

    // 이미터 slot(시스템 emitters 차례)의 실행에 쓰는 판(PlumeEmitterVersion) handle이다. 활성
    // slot과 Object 근원 origin이 가리킨 slot(비활성 slot의 처리기 스크립트 포함)을 묻는다.
    virtual Result<ObjectHandle> FindEmitter(int32 slot) const noexcept = 0;

    // 스크립트 script의 판 version(컴파일이 푼 판 — 빈 Guid가 아니다, PlumeScriptVersion)
    // handle이다.
    virtual Result<ObjectHandle> FindScript(AssetId script, Guid version) const noexcept = 0;

    // 매개변수 컬렉션 포트 매개변수 name(전체 이름 NPC.<namespace>.<이름>)의 실제 객체다
    // (Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.6절 —
    // 기본 인스턴스 override가 있으면 그 객체, 없으면 컬렉션 parameterObjects의 자리). 객체가
    // 비었으면 null handle이다(부르는 쪽이 검사한다). 기본 구현은 컬렉션을 모르는 구현(컬렉션
    // 근원이 없는 시험·편집기 실행)이라 NotFound다.
    virtual Result<ObjectHandle> FindCollectionPortObject(StringView name) const noexcept {
        (void)name;
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }
};

} // namespace rocks
