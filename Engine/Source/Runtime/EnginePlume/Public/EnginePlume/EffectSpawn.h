#pragma once

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectAttachLocation.h>
#include <EnginePlume/EffectSpawnOptions.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class PlumeSystem;
class World;

// 효과 하나를 transform(월드 변환)에 만든다(Docs/Design/Plume/08-Simulation/
// 08.24-Pu5h4SpawnFunctions.ko.md 8.24.2절 — UE UNiagaraFunctionLibrary::SpawnSystemAtLocation).
// 효과 Actor(EffectActor)를 만들어 효과 컴포넌트를 root로 두고 system·autoDestroy를 넣은 뒤
// options.autoActivate면 활성한다. 돌려주는 값은 효과 컴포넌트 handle이다. World에
// PlumeWorldSubsystem이 없거나(전용 서버 — 그릴 수 없는 환경) 정리됐으면 아무것도 만들지 않고 null
// handle을 성공으로 돌려준다. 자동 파괴 효과는 완료하면 Actor와 함께 없어지므로 handle을 오래
// 들고 있지 않는다(World::With가 StaleHandle이다).
//
// 사용 예(폭발 한 번):
//   auto spawned = SpawnEffectAt(world, explosion, Transform(Quatd::Identity(), hit,
//                                                             Vec3d::One()));
//   if (!spawned) { /* 오류 */ }
//
// 오류: ManualRelease 풀 방식 Unsupported(아무것도 만들지 않는다 — AutoRelease는 None으로 돌고
// 경고를 프로세스에 한 번 낸다), 무효 transform InvalidArgument, Actor·컴포넌트 만들기·활성
// 오류(만든 Actor는 없앤다). 빈 system 참조는 받는다(활성은 시스템 없음 경고로 끝난다).
ROCKS_ENGINEPLUME_API Result<ObjectHandle>
SpawnEffectAt(World& world, const SoftObjectRef<PlumeSystem>& system, const Transform& transform,
              const EffectSpawnOptions& options = {}) noexcept;

// 효과 하나를 attachTo(SceneComponent)의 socket에 붙여 만든다(8.24.2절 — UE
// SpawnSystemAttached). 컴포넌트는 attachTo의 소유 Actor에 더하고, transform을 locationType대로
// 다룬다(EffectAttachLocation). 나머지는 SpawnEffectAt과 같다(subsystem이 없으면 인자를 보기
// 전에 null handle). 없는 socket 이름은 SceneComponent::AttachTo처럼 받아 두고 attachTo 자신을
// 쓴다.
//
// 사용 예(무기 총구 불꽃 — 총구 socket 기준 상대 변환):
//   auto spawned = SpawnEffectAttached(world, flash, weaponMesh, "Muzzle", Transform(),
//                                      EffectAttachLocation::SnapToTarget);
//
// 오류: SpawnEffectAt의 오류, attachTo가 이 World의 살아 있는 SceneComponent가 아니거나 소유
// Actor가 없음 InvalidArgument, 부착 오류(KeepWorld로 표현할 수 없는 변환 — 부모 크기 0 등 —
// InvalidArgument, Mobility 위반). 실패하면 더한 컴포넌트를 없앤다.
ROCKS_ENGINEPLUME_API Result<ObjectHandle>
SpawnEffectAttached(World& world, const SoftObjectRef<PlumeSystem>& system, ObjectHandle attachTo,
                    StringView socket, const Transform& transform,
                    EffectAttachLocation locationType,
                    const EffectSpawnOptions& options = {}) noexcept;

} // namespace rocks
