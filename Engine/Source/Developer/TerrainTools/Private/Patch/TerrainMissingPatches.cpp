// 로드되지 않은 레벨의 패치 행 지우기(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainAppliedPatch.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Patch/TerrainMissingPatches.h>
#include <World/World.h>

namespace rocks {

namespace {

usize RemoveMissingRows(Array<TerrainAppliedPatch>& rows) noexcept {
    usize removed = 0;
    for (usize index = rows.Size(); index > 0; --index) {
        if (rows[index - 1].missing && rows.TryRemoveAt(index - 1, 1)) {
            ++removed;
        }
    }

    return removed;
}

} // namespace

Result<usize> ForgetMissingTerrainPatches(World& world, const Guid& terrainGuid) noexcept {
    using ForgetResult = Result<usize>;
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return ForgetResult::Failure(ErrorCode::NotFound);
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return ForgetResult::Failure(listed.Error());
    }

    usize total = 0;
    for (const ObjectHandle component : components) {
        usize removed = 0;
        if (auto read = world.With<TerrainComponent>(
                component,
                [&](TerrainComponent& value) noexcept {
                    if (TerrainComponentEditData* const data = value.EditData()) {
                        removed = RemoveMissingRows(data->merged.patches);
                    }
                });
            !read) {
            return ForgetResult::Failure(read.Error());
        }

        total += removed;
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (removed == 0 || !key) {
            continue;
        }

        if (auto noted = subsystem->NoteProxyModified(terrainGuid, info->ComponentProxy(*key));
            !noted) {
            return ForgetResult::Failure(noted.Error());
        }
    }

    return ForgetResult::Success(total);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
