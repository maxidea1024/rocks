#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// object의 바깥 끝 Package의 asset id다(바깥 끝이 Package가 아니면 Null id — writer의 import
// 판정과 같다). 쿠킹 Build 의존 hook과 쿠킹 처리기가 참조 대상 패키지를 찾을 때 쓴다(텍스처 합성
// 참조 — AssetSystem 12.18 TP4, 정적 메시 complex 충돌 메시 — PhysicsModule 7.1.30절 PH6e5a).
//
// 사용 예:
//   auto id = OutermostPackageId(registry, access, mesh.complexCollisionMesh.Handle());
//   if (id && !id.Value().IsNull() && id.Value() != self) { sink.Add(id.Value()); }
//
// 오류: Registry 조회 오류(바깥 끝·타입·Package 빌림). 스레드: Registry 소유 스레드.
ROCKS_ASSETRUNTIME_API Result<AssetId> OutermostPackageId(ObjectRegistry& registry,
                                                          const ObjectAccessContext& access,
                                                          ObjectHandle object) noexcept;

} // namespace rocks
