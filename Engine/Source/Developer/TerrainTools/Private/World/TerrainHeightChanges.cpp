// 병합이 바꾼 바닥 모으기(Docs/Design/Terrain 6.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainHeightChanges.h>

namespace rocks {

namespace {

TerrainHeightsArea HeightChangesUnion(const TerrainHeightsArea& left,
                                      const TerrainHeightsArea& right) noexcept {
    return TerrainHeightsArea{
        IntVec2(math::Min(left.min.x, right.min.x), math::Min(left.min.y, right.min.y)),
        IntVec2(math::Max(left.max.x, right.max.x), math::Max(left.max.y, right.max.y))};
}

} // namespace

Result<TerrainHeightChanges::ComponentChange*>
TerrainHeightChanges::FindOrAdd(const Guid& terrainGuid, IntVec2 componentKey) noexcept {
    using Found = Result<ComponentChange*>;
    usize terrain = 0;
    while (terrain < terrains_.Size() && terrains_[terrain].guid != terrainGuid) {
        ++terrain;
    }

    if (terrain == terrains_.Size()) {
        TerrainChange added;
        added.guid = terrainGuid;
        if (auto pushed = terrains_.TryPushBack(Move(added)); !pushed) {
            return Found::Failure(pushed.Error());
        }
    }

    TerrainChange& change = terrains_[terrain];
    const uint64 key = TerrainComponentKeys::Pack(componentKey);
    if (const usize* index = change.indices.Find(key); index != nullptr) {
        return Found::Success(&change.components[*index]);
    }

    const usize next = change.components.Size();
    if (auto pushed = change.components.TryPushBack(ComponentChange{}); !pushed) {
        return Found::Failure(pushed.Error());
    }

    if (auto inserted = change.indices.Insert(key, next); !inserted) {
        // 적은 것이 없는 자리는 AppendAreas가 건너뛴다.
        return Found::Failure(inserted.Error());
    }

    return Found::Success(&change.components[next]);
}

Result<void> TerrainHeightChanges::Add(const Guid& terrainGuid, IntVec2 componentKey, Part part,
                                       const TerrainHeightsArea& area, const ContentHash& before,
                                       const ContentHash& after) noexcept {
    auto found = FindOrAdd(terrainGuid, componentKey);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    PartChange& change = found.Value()->parts[static_cast<usize>(part)];
    if (change.isNoted) {
        change.area = HeightChangesUnion(change.area, area);
    } else {
        change.isNoted = true;
        change.area = area;
        change.original = before;
    }

    change.current = after;
    return Result<void>::Success();
}

Result<void> TerrainHeightChanges::AddComponent(const Guid& terrainGuid, IntVec2 componentKey,
                                                int32 componentSizeQuads) noexcept {
    auto found = FindOrAdd(terrainGuid, componentKey);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const IntVec2 base(componentKey.x * componentSizeQuads, componentKey.y * componentSizeQuads);
    found.Value()->isWhole = true;
    found.Value()->whole =
        TerrainHeightsArea{base, IntVec2(base.x + componentSizeQuads, base.y + componentSizeQuads)};
    return Result<void>::Success();
}

Result<void> TerrainHeightChanges::AppendAreas(usize index,
                                               Array<TerrainHeightsArea>& out) const noexcept {
    for (const ComponentChange& component : terrains_[index].components) {
        bool isChanged = component.isWhole;
        TerrainHeightsArea area = component.whole;
        for (const PartChange& part : component.parts) {
            if (component.isWhole || !part.isNoted || part.original == part.current) {
                continue;
            }

            area = isChanged ? HeightChangesUnion(area, part.area) : part.area;
            isChanged = true;
        }

        if (!isChanged) {
            continue;
        }

        if (auto pushed = out.TryPushBack(area); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
