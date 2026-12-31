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
// 범위). 저장 태그 hook과 쿠킹 처리기가 같은 범위를 보도록 함께 쓴다.
// - 빈 slot 이미터, 다른 패키지의 slot 이미터, 고른 판이 없는 이미터, 빈 렌더러 칸은 건너뛴다(고른
//   판이 없으면 컴파일이 NotFound로 알린다).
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
