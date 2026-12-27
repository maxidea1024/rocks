#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>

namespace rocks {

class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 기록 없는 편집 구간(TransactionHistory::BeginUnrecorded)에서 지형 도구가 객체를 만들고 없애는
// sink다(Docs/Design/Terrain 8.13.6절). 되돌리기에 남지 않고 바뀐 패키지가 저장할 것이 된다. 다른
// 값에서 다시 구할 수 있는 것(spline 메시)에만 쓴다.
//
// 구조 함수만 받는다. 값 기록(높이, weight, layer 항목)은 되돌릴 수 없는 편집이 되므로
// Unsupported다.
//
// 사용 예:
//   auto scope = history.BeginUnrecorded();
//   if (!scope) { return; }
//   TerrainEditorUnrecordedSink sink(history, world);
//   auto updated = TerrainSplineMeshUpdate::Process(world, guid, boxes, sink, outcome);
//
// 오류: 구간이 열리지 않았거나 다른 World면 모든 구조 함수가 InvalidArgument다(Error 로그).
//
// 수명: history와 world를 빌린다. 게임 스레드 전용이다.
class TerrainEditorUnrecordedSink final : public TerrainChangeSink {
public:
    TerrainEditorUnrecordedSink(editor::TransactionHistory& history, World& world) noexcept
        : history_(history), world_(world) {
    }

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override;
    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override;
    Result<void> RecordWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept override;

    Result<ObjectHandle> CreateSubobject(World& world, ObjectHandle outer, TypeId type,
                                         StringView name) noexcept override;
    Result<void> DestroySubobjects(World& world,
                                   Span<const ObjectHandle> objects) noexcept override;
    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> spawned) noexcept override;
    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override;
    Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                               Span<ObjectHandle> added) noexcept override;
    Result<void> DestroyComponents(World& world,
                                   Span<const ObjectHandle> components) noexcept override;

private:
    // 구간이 열려 있고 이 World인지 본다.
    Result<void> Check(const World& world) const noexcept;

    editor::TransactionHistory& history_;
    World& world_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
