#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Actors/TerrainRegionSync.h>
#include <Terrain/Actors/TerrainSharedProperty.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditObjects.h>
#endif

namespace rocks {

class Terrain;
class TerrainProxy;
class TerrainRegion;
class World;

// 지형 공유 속성 규칙이다(Docs/Design/Terrain 2.2절 TN2b2a — UE ALandscapeProxy의
// LandscapeInherited·LandscapeOverridable meta, SynchronizeSharedProperties).
// 주인 Terrain과 region(TerrainRegion)은 같은 지형의 공유 값을 갖는다. 상속 값은 region이 늘 주인
// 값을 따르고, 덮어쓰기 가능 값은 region이 바꿀 수 있다. 리플렉션에 자유 meta가 생기기 전(TNR6)에는
// 이 모듈의 테이블이 규칙이다.
//
// 스레드: 테이블은 어느 스레드에서나 읽는다. 복사·맞춤은 World 게임 스레드 전용이고 에디터 데이터
// 빌드에만 있다(UE WITH_EDITOR — 게임은 저장된 값과 transform을 그대로 쓴다).

// 공유 속성 테이블이다(2.5절 테이블 중 TN2b가 들인 필드 — 정적 수명). 순서는 TerrainProxy 선언
// 순서다. maxPaintedLayersPerComponent, bakeMaterialPositionOffsetIntoCollision과 Polyte 메시의
// 모양(enablePolyte가 아닌 polyte 값)은 에디터 데이터 빌드에만 있다(UE WITH_EDITORONLY_DATA). 예:
// usize count = TerrainSharedProperties().Size();
ROCKS_TERRAIN_API Span<const TerrainSharedProperty> TerrainSharedProperties() noexcept;

// 이름으로 테이블 항목을 찾는다(ASCII 대소문자 무시 — 덮어쓰기 마커의 Name 비교와 같다, 없으면
// nullptr — 공유 속성이 아닌 필드). 예: const TerrainSharedProperty* found =
// FindTerrainSharedProperty("castShadow");
ROCKS_TERRAIN_API const TerrainSharedProperty* FindTerrainSharedProperty(StringView name) noexcept;

// 최상위 필드 id로 테이블 항목을 찾는다(Docs/Design/Terrain 2.2절 TN2b2b2 —
// TerrainRegion::CanEdit가 EditQuery::memberField로 쓴다). TerrainProxy 생성 스키마에서 그 id의
// 필드 이름을 찾아 테이블에서 고른다. 없으면 nullptr이다(공유 속성이 아닌 필드·TerrainProxy 밖
// 필드·빈 id). 예:
//   const TerrainSharedProperty* found = FindTerrainSharedPropertyByField(query.memberField);
//   if (found && found->kind == TerrainSharedPropertyKind::Inherited) { /* region은 잠근다 */ }
ROCKS_TERRAIN_API const TerrainSharedProperty*
FindTerrainSharedPropertyByField(Guid field) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// source의 공유 값 모두를 target에 깊은 복사로 쓴다(UE ALandscapeProxy::CopySharedProperties). 지형
// GUID와 component 크기도 공유 값이라 함께 바뀐다. 다른 지형으로 만들려면 부른 뒤 그 값을 다시
// 넣는다. 편집 통지와 Transaction 밖의 직접 쓰기이고 component에 렌더 값을 다시 넣지 않으므로,
// 아직 등록하지 않은 target에 쓴다(크기를 바꾼 지형 만들기 — Docs/Design/Terrain 8.9.8절).
// 오류: 할당 실패 OutOfMemory(앞 필드는 쓰인 채다). 예:
//   auto assigned = AssignTerrainSharedProperties(world, oldTerrain, newTerrain);
//   newTerrain.terrainGuid = guid;
ROCKS_TERRAIN_API Result<void> AssignTerrainSharedProperties(World& world,
                                                             const TerrainProxy& source,
                                                             TerrainProxy& target) noexcept;

// 주인 terrain의 공유 값을 regions에 쓴다(UE SynchronizeSharedProperties — 모든 값을 같은 값
// 검사 없이 쓰는 CopySharedProperties와 다르다). region마다 상속 필드 모두와, 덮어쓰기 가능 필드 중
// overriddenSharedProperties에 이름이 없는 것을 주인 값으로 쓴다(상속 필드는 이름이 있어도 쓴다).
// 이름은 Name 비교다(ASCII 대소문자 무시 — UE FName과 같다). EditObjects 한 번(origin
// Propagation, 항목은 어느 region에든 쓸 필드만)이라 열린 Transaction 하나에 남고, 모든 값이 이미
// 같은 region은 빠진다(실수는 비트 비교). 쓰인 region은 자기 AfterEdit로 component 렌더 값을 한 번
// 다시 넣는다. undo·redo에서는 다시 복사하지 않는다(TerrainEditor의 병합 처리기가 주인 편집 뒤에
// 부른다 — 2.7절 TN2d6). UE Synchronize의 root scale 맞춤은 AlignTerrainRegionTransform이 맡으므로
// 함께 부른다.
//
// 인자: terrain은 Terrain Actor, regions는 TerrainRegion Actor들(비면 주인 형만 확인하고 빈
// 결과다). 지형 GUID도 상속 필드라 복사되므로 region이 그 지형의 것인지는 호출자(지형 색인)가
// 정한다. 오류: terrain·region이 그 형이 아니면 그 조회 오류(TypeMismatch·StaleHandle 등 —
// 아무것도 쓰지 않는다), 덮어쓰기 마커 이름을 이름 pool에서 찾지 못함(NotFound 밖 — 그 오류와 Error
// 로그), 할당 실패 OutOfMemory, EditObjects 오류(Busy 등). 일부 region만 실패하면 Success이고
// EditOutcome이 알린다. 예:
//   auto copied = CopyTerrainSharedProperties(world, terrain, regions);
//   if (copied && copied.Value().failed != 0) { /* 일부 region이 거부했다 */ }
ROCKS_TERRAIN_API Result<EditOutcome>
CopyTerrainSharedProperties(World& world, ObjectHandle terrain,
                            Span<const ObjectHandle> regions) noexcept;

// regions의 공유 속성 덮어쓰기 마커를 붙이거나 뗀다(Docs/Design/Terrain 2.2절 TN2b2b1 — UE
// ALandscapeStreamingProxy::SetSharedPropertyOverride, Landscape.cpp:5429–5456, Details 체크 칸은
// 고른 proxy 모두를 트랜잭션 하나에서 바꾼다). 붙인 필드는 복사(CopyTerrainSharedProperties·
// SyncTerrainRegionWithOwner)가 건너뛰어 region 값이 남는다. 떼면 마커와 관계없이 주인 값을 그
// 필드에 깊은 복사로 쓴 뒤 이름을 뺀다(같은 Name이 여럿이면 모두 — 대소문자만 다른 이름도 같은
// 이름이다). 붙이기는 EditObjects 한 번이다. 떼기는 마커 있는 region의 마커·값 필드 편집(받은
// origin)과 마커 없는 region의 값 필드 편집(origin Propagation — UE CopyProperty처럼
// TerrainRegion::CanEdit 잠금을 거치지 않는다) 둘이고 빈 쪽은 부르지 않는다. 모두 열린
// Transaction 하나에 남고 undo가 마커와 값을 함께 되돌린다. outcome은 두 편집의 region 수를
// 더한다(firstError는 앞 편집 먼저). 바뀔 것이 없는 region은 빠진다(outcome unchanged — 붙이기는
// 이미 표시됨, 떼기는 마커가 없고 값이 주인과 같음). 쓰인 region은 자기 AfterEdit로 component 렌더
// 값을 다시 넣는다. 붙이는 이름은 공유 속성 테이블 순서 자리에 넣는다(테이블 순서·중복 없음 —
// 테이블에 없는 이름은 맨 뒤로 본다).
//
// 인자: terrain은 Terrain Actor, regions는 그 지형의 TerrainRegion Actor들(지형 GUID가 같아야 한다
// — 비면 검사만 하고 빈 결과), name은 테이블의 덮어쓰기 가능 필드 이름(ASCII 대소문자 무시 —
// 마커에는 테이블의 이름을 쓴다), overridden은 붙일지(참)·뗄지(거짓), origin은 User(Inspector 체크
// 칸)· Tool(명령). 오류: 테이블의 덮어쓰기 가능 필드가 아님·origin이 User·Tool이 아님·지형 GUID가
// 다른 region은 InvalidArgument(Error 로그), terrain·region이 그 형이 아니면 그 조회 오류(아무것도
// 쓰지 않는다), 이름 pool이 없거나 이름을 넣거나 찾지 못함(Error 로그 — 떼기의 NotFound는 표시한
// region이 없다는 뜻이라 오류가 아니다), 할당 실패 OutOfMemory, EditObjects 오류(Busy 등). region
// 쓰기 실패(주인 값 복사·마커 넣기)는 그 region을 쓰지 않은 채 Success이고
// outcome.failed·firstError가 알린다. 떼기의 뒤 편집(마커 없는 region)이 오류로 끝나면 앞
// 편집이 있었을 때는 Success이고 마커 없는 region 모두를 failed로 세며 firstError에 그 오류를
// 두고 Error 로그를 남긴다(Failure는 늘 아무것도 쓰지 않음이다). 예:
//   const ObjectHandle selected[] = {region};
//   auto marked = SetTerrainSharedPropertyOverride(world, terrain, selected, "castShadow", true,
//                                                  EditOrigin::User);
//   if (marked && marked.Value().written == 1) { /* region이 castShadow를 덮어쓴다 */ }
ROCKS_TERRAIN_API Result<EditOutcome>
SetTerrainSharedPropertyOverride(World& world, ObjectHandle terrain,
                                 Span<const ObjectHandle> regions, StringView name, bool overridden,
                                 EditOrigin origin) noexcept;

// region Actor의 transform을 주인에 맞춘다(UE ULandscapeInfo::FixupProxiesTransform —
// Landscape.cpp:6168–6185, WITH_EDITOR). 주인 root transform M, region sectionBase s, 주인
// sectionBase s₀이면 맞는 값은 회전·scale이 M과 같고 위치가 M.TransformPoint(s − s₀, 0)이다.
// 위치·회전·scale을 각각 정확히 비교하고(같은 계산이면 같은 double — UE는 허용 오차 비교) 다르면
// region root의 상대 transform을 고치고 Info 로그(지형·region 이름과 handle slot, 옛·새 위치)를
// 남긴다. 고쳤으면 참이다. 편집 시스템 밖의 직접 쓰기다(Transaction·dirty에 남지 않는다) —
// 로드·등록 때 맞춤용이고, 주인 transform 편집 뒤의 맞춤은 EditTerrainRegionTransforms다(TN2d6).
//
// 오류: terrain·region이 그 형이 아니면 그 조회 오류, 어느 root가 다른 component에 붙어 있으면
// InvalidArgument(Error 로그 — 지형 Actor의 root는 부모가 없어야 한다), transform 쓰기 오류.
// 예: auto moved = AlignTerrainRegionTransform(world, terrain, region);
ROCKS_TERRAIN_API Result<bool> AlignTerrainRegionTransform(World& world, ObjectHandle terrain,
                                                           ObjectHandle region) noexcept;

// regions의 root transform을 주인에 맞추는 편집이다(Docs/Design/Terrain 2.7절 TN2d6 — UE
// ULandscapeInfo::FixupProxiesTransform(true), 주인을 옮긴 뒤 proxy마다 Modify). 맞는 값은
// AlignTerrainRegionTransform과 같다. EditObjects 한 번(origin Propagation, 대상은 region root
// component)이라 열린 Transaction에 남아 undo가 되돌리고, 이미 맞은 region은 빠진다(outcome
// unchanged). 다른 transform 편집처럼 월드 transform 전파는 미룬 편집 효과다(다음 프레임이나
// World::FlushDeferredEditEffects).
//
// 인자: terrain은 Terrain Actor, regions는 그 지형의 TerrainRegion Actor들(비면 주인 형만 확인하고
// 빈 결과). 오류: terrain·region이 그 형이 아니면 그 조회 오류, 할당 실패 OutOfMemory, EditObjects
// 오류(Busy 등) — 모두 아무것도 쓰지 않는다. 어느 root가 다른 component에 붙어 있는 region은
// Error 로그와 함께 빼고 나머지를 맞춘다(outcome failed·firstError — InvalidArgument). 예:
//   auto moved = EditTerrainRegionTransforms(world, terrain, regions);
//   if (moved && moved.Value().failed != 0) { /* 일부 region이 제자리에 없다 */ }
ROCKS_TERRAIN_API Result<EditOutcome>
EditTerrainRegionTransforms(World& world, ObjectHandle terrain,
                            Span<const ObjectHandle> regions) noexcept;

// 등록 때 region을 주인에 맞춘다(Docs/Design/Terrain 2.7절 TN2c1 — UE FixupSharedData·
// FixupProxiesTransform). 공유 속성은 CopyTerrainSharedProperties와 같은 규칙으로 쓰고(값이 다른
// 필드만), transform은 AlignTerrainRegionTransform과 같은 규칙으로 고친다. 둘 다 Transaction·편집
// 통지 밖의 직접 쓰기다(불러오기·등록 때 맞춤 — 편집 중 전파는 CopyTerrainSharedProperties). 값을
// 하나라도 쓰면 region의 component에 렌더 값을 한 번 다시 넣는다(실패는 Error 로그).
//
// 인자: 객체를 참조로 받으므로 어느 한쪽을 이미 빌린 채(TerrainWorldSubsystem 등록 hook 안) 부를 수
// 있다. 오류: 덮어쓰기 마커 이름을 찾지 못함(NotFound 밖), 값 쓰기 실패(앞 필드는 쓰인 채 — 다음
// 맞춤이 다시 쓴다), transform 오류(AlignTerrainRegionTransform과 같다). 예:
//   auto synced = SyncTerrainRegionWithOwner(world, owner, region);
//   if (synced && synced.Value().copiedFields != 0) { /* 저장이 필요하다 */ }
ROCKS_TERRAIN_API Result<TerrainRegionSync>
SyncTerrainRegionWithOwner(World& world, const Terrain& owner, TerrainRegion& region) noexcept;
#endif

} // namespace rocks
