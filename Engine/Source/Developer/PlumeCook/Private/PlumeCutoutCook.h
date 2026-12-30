#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include "PlumeCutoutCookJob.h"

namespace rocks {

// 패키지 cutout 쿠킹이다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.4절 —
// 이미터·시스템 처리기 공용, PUD212). 패키지 안 이미터들의 모든 버전 Sprite 렌더러를 모아 굽고,
// 쓰기 전에 cutoutVertices를 쿠킹 값으로 바꾸고 쓴 뒤 되돌린다.
//
// 사용 예(처리기 Cook — 실패하면 context.failure가 채워져 있다):
//   PlumeCutoutCook cutouts(allocator);
//   if (auto collected = cutouts.CollectEmitter(context, emitter); !collected) { return collected;
//   } if (auto baked = cutouts.Bake(context); !baked) { return baked; } if (auto exchanged =
//   cutouts.Exchange(context); !exchanged) { return exchanged; } Result<void> cooked =
//   WriteCookedPackage(context, 0); if (auto restored = cutouts.Restore(context); !restored) {
//   return restored; }
//
// 오류는 각 함수 설명과 같고, 실패하면 context.failure(있으면)를 채운다. 수명: allocator는 이
// 객체보다 오래 산다. 스레드: 쿠킹 실행기 스레드 전용이다.
class PlumeCutoutCook {
public:
    explicit PlumeCutoutCook(Allocator& allocator) noexcept;

    // emitter의 모든 버전 Sprite 렌더러를 모은다(빈 렌더러 항목과 이미 모은 렌더러는 건너뜀 —
    // 같은 렌더러를 두 번 굽거나 교환하지 않는다). 오류: Registry 조회
    // 오류, SubUV 수 규칙(비유한·int32 범위 밖·프레임 수 상한 — InvalidArgument), 할당 실패.
    Result<void> CollectEmitter(const CookContext& context, ObjectHandle emitter) noexcept;

    // 텍스처가 있는 렌더러마다 굽는다(너겟 조회·저장, 처리기 경고). 오류: 텍스처 패키지를 열 수
    // 없음·텍스처가 아님 MissingDependency, 원본 slice·layer 1이 아님 InvalidSource
    // (InvalidArgument), bulk 크기 불일치 InvalidSource(CorruptData), bulk 읽기·굽기 오류, verify
    // 불일치 NuggetMismatch, required 너겟 실패.
    Result<void> Bake(CookContext& context) noexcept;

    // 모은 렌더러의 cutoutVertices를 쿠킹 값으로 바꾼다(중간 실패면 바꾼 만큼 되돌리고 실패).
    Result<void> Exchange(const CookContext& context) noexcept;

    // Exchange를 되돌린다(편집 값을 돌려준다).
    Result<void> Restore(const CookContext& context) noexcept;

    // 모은 렌더러 수다(시험·진단용).
    usize Count() const noexcept {
        return jobs_.Size();
    }

private:
    bool Has(ObjectHandle renderer) const noexcept;
    Result<void> BakeJob(CookContext& context, PlumeCutoutCookJob& job) noexcept;
    Result<void> SwapRange(const CookContext& context, usize count, usize& swapped) noexcept;

    Allocator* allocator_;
    Array<PlumeCutoutCookJob> jobs_;
};

} // namespace rocks
