#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct Guid;
class TerrainChangeSink;
class TerrainWorldSubsystem;
class World;
struct TerrainNewComponent;
struct TerrainSizing;

// 아직 등록하지 않은 새 지형 주인을 채우는 일이다. 새 지형(CreateTerrain)과 크기를 바꾼
// 지형(ResizeTerrain)이 TerrainSpawnPrepare 안에서 함께 쓴다(Docs/Design/Terrain 8.5절, 8.9.8절).

// component들과 충돌 짝을 더하고 채운다(편집 소스를 가져간다). 주인의 sectionBase는 (0, 0)이고,
// 크기는 sizing의 것이며 component 수는 보지 않는다. 충돌 데이터는 첫 병합이 채운다. 격자가 있는
// 지형이면 쓰지 않는다. component는 등록한 뒤 TerrainComponentPlacer가 region에 놓는다. 오류는
// TerrainAddProxyComponent의 오류다. 예:
//   auto added = TerrainAddOwnerComponents(world, actor, sizing, components.View());
Result<void> TerrainAddOwnerComponents(World& world, ObjectHandle actor,
                                       const TerrainSizing& sizing,
                                       Span<TerrainNewComponent> components) noexcept;

// type의 edit layer 객체를 만들어 주인 목록의 끝에 잇는다. 값은 부르는 쪽이 채운다. 오류는 형
// 찾기, 객체 생성, AddReference의 오류다.
Result<ObjectHandle> TerrainAddOwnerLayer(World& world, ObjectHandle actor, TypeId type) noexcept;

// 지형 색인이 주인과 모든 component, 충돌 짝을 받았는지 본다. 등록 hook은 실패를 Error 로그로만
// 남기고 FinishSpawning은 성공하기 때문이다. 받지 못했으면 원인 Error를 남기고, sink의 구조 함수로
// Actor를 없애고(기록 sink면 없앤 것도 기록된다) InvalidArgument다.
Result<void> TerrainCheckOwnerRegistered(World& world, const TerrainWorldSubsystem& subsystem,
                                         const Guid& terrainGuid, ObjectHandle terrain,
                                         usize componentCount, TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
