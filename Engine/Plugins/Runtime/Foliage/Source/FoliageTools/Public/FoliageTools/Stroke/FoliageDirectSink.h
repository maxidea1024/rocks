#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <FoliageTools/Stroke/FoliageChangeSink.h>

namespace rocks {

// 기록하지 않는 sink다. 되돌리기가 없는 명령과 시험이 쓴다. 모든 레벨을 고칠 수 있다고 답한다.
//
// 사용 예:
//   FoliageDirectSink sink;
//   auto stroke = FoliageStroke::Begin(world, sink, search, Move(settings), seed);
class ROCKS_FOLIAGETOOLS_API FoliageDirectSink : public FoliageChangeSink {
public:
    Result<void> CheckRecording() noexcept override;
    bool CanEdit(World& world, ObjectHandle level) noexcept override;
    Result<ObjectHandle> SpawnCell(World& world, const FoliageCellKey& key) noexcept override;
    void Discard(World& world, Span<const ObjectHandle> actors) noexcept override;
    Result<void> Prepare(World& world, Array<FoliageBlockChange>&& changes,
                         Array<FoliageBaseChange>&& bases) noexcept override;
    Result<void> SpawnActors(World& world, Span<const FoliageActorSpawn> spawns) noexcept override;
    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override;
    void Record(World& world) noexcept override;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
