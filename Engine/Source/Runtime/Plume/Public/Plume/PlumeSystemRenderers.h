#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeSystemRendererEntry.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// system의 켜진 slot 가운데 이미터가 시스템 패키지 안 사본인 것마다, 고른 판
// (PlumeSlotEmitterVersionId)의 렌더러를 slot·렌더러 순으로 out 끝에 더한다(Docs/Design/Plume/
// 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3·10.19.4절 — 시스템 쿠킹 처리기가 쓰는
// 범위). 저장 태그 hook이 쓰고, 렌더러 쿠킹 제외(PU6d2)도 이 범위로 판정한다. 시스템 처리기의
// cutout·LOD 굽기는 꺼진 slot의 사본까지 보므로 이 범위보다 넓다.
// - 빈 slot 이미터, 다른 패키지의 slot 이미터, 고른 판이 없는 이미터, 열 수 없는 판 칸, 빈 렌더러
//   칸은 건너뛴다(고른 판이 없으면 컴파일이 NotFound로 알린다 — 시스템 처리기의 이미터 검사와
//   같다).
// - 시스템 Borrow는 slot을 모으는 동안만 쥐고, 이미터·판은 그 뒤에 하나씩 연다.
// - 렌더러의 enabled는 보지 않는다(호출자가 판정한다).
//
// 사용 예:
//   Array<PlumeSystemRendererEntry> renderers(allocator);
//   if (auto collected = CollectPlumeSystemRenderers(registry, access, system, renderers);
//       !collected) { return collected; }
//
// 오류: system null InvalidArgument, system이 PlumeSystem이 아님 TypeMismatch, 빌리기 오류
// (StaleHandle·Destroyed·WrongContext 등), 할당 실패. 실패하면 out 끝에 일부가 더해져 있을 수 있다.
// 스레드: registry 소유 스레드다.
ROCKS_PLUME_API Result<void>
CollectPlumeSystemRenderers(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle system, Array<PlumeSystemRendererEntry>& out) noexcept;

} // namespace rocks
