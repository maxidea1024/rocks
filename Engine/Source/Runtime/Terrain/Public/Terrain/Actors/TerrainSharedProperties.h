#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Actors/TerrainSharedProperty.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditObjects.h>
#endif

namespace rocks {

class World;

// 지형 공유 속성 규칙이다(Docs/Design/Terrain 2.2절 TN2b2a — UE ALandscapeProxy의
// LandscapeInherited·LandscapeOverridable meta, CopySharedProperties·SynchronizeSharedProperties).
// 주인 Terrain과 region(TerrainRegion)은 같은 지형의 공유 값을 갖는다. 상속 값은 region이 늘 주인
// 값을 따르고, 덮어쓰기 가능 값은 region이 바꿀 수 있다. 리플렉션에 자유 meta가 생기기 전(TNR6)에는
// 이 모듈의 표가 규칙이다.
//
// 스레드: 표는 어느 스레드에서나 읽는다. 복사·맞춤은 World 게임 스레드 전용이다.

// 공유 속성 표다(2.5절 표 중 TN2b가 들인 필드 — 정적 수명). 순서는 TerrainProxy 선언 순서다.
// maxPaintedLayersPerComponent는 에디터 데이터 빌드에만 있다(UE WITH_EDITORONLY_DATA).
// 예: usize count = TerrainSharedProperties().Size();
ROCKS_TERRAIN_API Span<const TerrainSharedProperty> TerrainSharedProperties() noexcept;

// 이름으로 표 항목을 찾는다(없으면 nullptr — 공유 속성이 아닌 필드).
// 예: const TerrainSharedProperty* found = FindTerrainSharedProperty("castShadow");
ROCKS_TERRAIN_API const TerrainSharedProperty* FindTerrainSharedProperty(StringView name) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 주인 terrain의 공유 값을 regions에 쓴다(UE CopySharedProperties). region마다 상속 필드 모두와,
// 덮어쓰기 가능 필드 중 overriddenSharedProperties에 이름이 없는 것을 주인 값으로 쓴다. EditObjects
// 한 번(origin Propagation)이라 열린 Transaction 하나에 남고, 모든 값이 이미 같은 region은 빠진다.
// 쓰인 region은 자기 AfterEdit로 component 렌더 값을 다시 넣는다. undo·redo에서는 다시 복사하지
// 않는다(호출자가 주인 편집 뒤에 부른다 — TerrainInfo가 TN2c에서 건다).
//
// 인자: terrain은 Terrain Actor, regions는 TerrainRegion Actor들(비면 아무것도 하지 않고 빈
// 결과다). 오류: terrain·region이 그 형이 아니면 그 조회 오류(TypeMismatch·StaleHandle 등), 할당
// 실패 OutOfMemory, EditObjects 오류(Busy 등). 일부 region만 실패하면 Success이고 EditOutcome이
// 알린다.
// 예:
//   auto copied = CopyTerrainSharedProperties(world, terrain, regions);
//   if (copied && copied.Value().failed != 0) { /* 일부 region이 거부했다 */ }
ROCKS_TERRAIN_API Result<EditOutcome>
CopyTerrainSharedProperties(World& world, ObjectHandle terrain,
                            Span<const ObjectHandle> regions) noexcept;
#endif

// region Actor의 transform을 주인에 맞춘다(UE ULandscapeInfo::FixupProxiesTransform —
// Landscape.cpp:6168–6185). 주인 root transform M, region sectionBase s, 주인 sectionBase s₀이면
// 맞는 값은 회전·scale이 M과 같고 위치가 M.TransformPoint(s − s₀, 0)이다. 위치·회전·scale을 각각
// 정확히 비교하고(같은 계산이면 같은 double — UE는 허용 오차 비교) 다르면 region root의 상대
// transform을 고치고 Info 로그(지형·region 이름, 옛·새 위치)를 남긴다. 고쳤으면 참이다.
//
// 오류: terrain·region이 그 형이 아니면 그 조회 오류, 어느 root가 다른 component에 붙어 있으면
// InvalidArgument(Error 로그 — 지형 Actor의 root는 부모가 없어야 한다), transform 쓰기 오류.
// 예: auto moved = AlignTerrainRegionTransform(world, terrain, region);
ROCKS_TERRAIN_API Result<bool> AlignTerrainRegionTransform(World& world, ObjectHandle terrain,
                                                           ObjectHandle region) noexcept;

} // namespace rocks
