#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCompiledSystemData.h>
#include "PlumeMeshLodCookJob.h"

namespace rocks {

// 패키지 Mesh LOD 값 쿠킹이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2절
// PU7d1 — 이미터·시스템 처리기 공용). 패키지 안 이미터들의 모든 버전 Mesh 렌더러를 모으고, 쓰기
// 전에 원소마다 lodLevel·lodBias를 binding 값(시스템이 실행에 쓰는 판은 static int 기록)으로 바꾸고
// 쓴 뒤 편집 값으로 되돌린다.
//
// 사용 예(시스템 처리기 Cook — 실패하면 context.failure가 채워져 있다):
//   PlumeMeshLodCook lods(allocator);
//   if (auto collected = lods.CollectEmitter(context, emitter, slotName, activeVersion,
//   &compiled); !collected) { return collected; }
//   if (auto exchanged = lods.Exchange(context); !exchanged) { return exchanged; }
//   Result<void> cooked = WriteCookedPackage(context, 0);
//   if (auto restored = lods.Restore(context); !restored) { return restored; }
//
// 오류는 각 함수 설명과 같고, 실패하면 context.failure(있으면)를 채운다. 수명: allocator와
// CollectEmitter에 준 compiled는 이 객체보다 오래 산다. 스레드: 쿠킹 실행기 스레드 전용이다.
class PlumeMeshLodCook {
public:
    explicit PlumeMeshLodCook(Allocator& allocator) noexcept;

    // emitter의 모든 버전 Mesh 렌더러를 모은다(빈 렌더러 항목과 이미 모은 렌더러는 건너뜀).
    // 판 id가 activeVersion인 판의 렌더러만 compiled를 쓴다(빈 Guid거나 compiled가 null이면
    // 모든 판이 binding 기본값). emitterName은 binding의 Emitter. 이름을 푸는 이미터 이름이다.
    // 오류: Registry 조회 오류, 할당 실패.
    Result<void> CollectEmitter(const CookContext& context, ObjectHandle emitter,
                                StringView emitterName, Guid activeVersion,
                                const PlumeCompiledSystemData* compiled) noexcept;

    // 모은 렌더러의 LOD 값을 쿠킹 값으로 바꾸고, 풀리지 않은 binding마다 쿠킹 진단 경고
    // (PlumeMeshLodBindingUnresolved — setting = 원소 번호)와 Warning 로그를 낸다. 중간 실패면 바꾼
    // 만큼 되돌리고 실패한다. 오류: Registry 조회 오류, binding 값 byte가 int가 아님
    // (PlumeReadBindingInt 오류), binding 이름 풀이 오류, 할당 실패.
    Result<void> Exchange(const CookContext& context) noexcept;

    // Exchange를 되돌린다(편집 값을 돌려준다). 오류: Registry 조회 오류.
    Result<void> Restore(const CookContext& context) noexcept;

    // 모은 렌더러 수다(시험·진단용).
    usize Count() const noexcept {
        return jobs_.Size();
    }

private:
    bool Has(ObjectHandle renderer) const noexcept;
    Result<void> ExchangeJob(const CookContext& context, PlumeMeshLodCookJob& job) noexcept;
    Result<void> RestoreRange(const CookContext& context, usize count) noexcept;

    Allocator* allocator_;
    Array<PlumeMeshLodCookJob> jobs_;
};

} // namespace rocks
