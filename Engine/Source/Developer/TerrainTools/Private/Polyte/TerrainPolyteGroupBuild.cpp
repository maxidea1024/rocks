// 저장할 Polyte 메시 묶음(Docs/Design/Terrain 16.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>
#include <Terrain/Polyte/TerrainPolyteSystem.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Polyte/TerrainPolyteGroupBuild.h>
#include <TerrainTools/Polyte/TerrainPolyteMesh.h>
#include <World/World.h>

namespace rocks {

namespace {

const TerrainInfo* FindPolyteInfo(const TerrainWorldSubsystem& terrains,
                                  ObjectHandle proxy) noexcept {
    for (usize index = 0; index < terrains.InfoCount(); ++index) {
        const TerrainInfo& info = terrains.InfoAt(index);
        for (const ObjectHandle known : info.Proxies()) {
            if (known == proxy) {
                return &info;
            }
        }
    }

    return nullptr;
}

// 지형 색인에서 proxy의 component를 행 우선으로 모은다.
Result<void> CollectPolyteComponents(const TerrainInfo& info, ObjectHandle proxy,
                                     Array<ObjectHandle>& components,
                                     Array<IntVec2>& sectionBases) noexcept {
    Array<ObjectHandle> all(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(all); !listed) {
        return listed;
    }

    const int32 quads = info.ComponentSizeQuads();
    for (const ObjectHandle component : all) {
        const Optional<IntVec2> cell = info.ComponentKey(component);
        if (!cell.HasValue() || info.ComponentProxy(*cell) != proxy) {
            continue;
        }

        if (auto added = components.TryPushBack(component); !added) {
            return added;
        }

        if (auto added = sectionBases.TryPushBack(IntVec2(cell->x * quads, cell->y * quads));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 편집 소스는 World가 바뀔 때까지 살아 있다.
Result<TerrainPolyteSource> FindPolyteSource(World& world, ObjectHandle component,
                                             IntVec2 cell) noexcept {
    TerrainPolyteSource source;
    source.cell = cell;
    auto read = world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept { source.data = value.EditData(); });
    if (!read) {
        return Result<TerrainPolyteSource>::Failure(read.Error());
    }

    if (source.data == nullptr) {
        return Result<TerrainPolyteSource>::Failure(ErrorCode::CorruptData);
    }

    return source.data->merged.pending == TerrainMergeKind::None
               ? Result<TerrainPolyteSource>::Success(source)
               : Result<TerrainPolyteSource>::Failure(ErrorCode::NotReady);
}

// 재료의 구조가 어긋난 것은 저장된 데이터의 잘못이다.
ErrorCode PolyteSourceError(ErrorCode error) noexcept {
    return error == ErrorCode::InvalidArgument ? ErrorCode::CorruptData : error;
}

Result<void> AddPolyteGroup(const TerrainPolyteSettings& settings, AssetId level,
                            Span<const TerrainPolyteSource> sources,
                            Array<TerrainPolyteGroup>& out) noexcept {
    auto hash = TerrainPolyteContentHash(settings, sources);
    if (!hash) {
        return Result<void>::Failure(PolyteSourceError(hash.Error()));
    }

    auto surface = TerrainPolyteMesh::HasSurface(settings, sources);
    if (!surface) {
        return Result<void>::Failure(PolyteSourceError(surface.Error()));
    }

    TerrainPolyteGroup group(out.GetAllocator());
    if (auto assigned = group.level.TryAssign(level, StringView()); !assigned) {
        return assigned;
    }

    group.firstCell = sources[0].cell;
    group.settings = settings;
    group.contentHash = hash.Value();
    group.isEmpty = !surface.Value();
    return out.TryPushBack(Move(group));
}

Result<void> BuildGroups(World& world, TerrainWorldSubsystem& terrains, const TerrainInfo& info,
                         ObjectHandle proxy, AssetId level,
                         Array<TerrainPolyteGroup>& out) noexcept {
    auto settings = TerrainPolyteSystem::DecideSettings(world, terrains, proxy);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    Array<ObjectHandle> components(TerrainAllocator());
    Array<IntVec2> sectionBases(TerrainAllocator());
    if (auto collected = CollectPolyteComponents(info, proxy, components, sectionBases);
        !collected) {
        return collected;
    }

    const int32 quads = info.ComponentSizeQuads();
    auto groups = TerrainPolyteGroups::Create(quads, sectionBases.View());
    if (!groups) {
        return Result<void>::Failure(groups.Error());
    }

    Array<TerrainPolyteSource> sources(TerrainAllocator());
    for (usize group = 0; group < groups.Value().Count(); ++group) {
        sources.Clear();
        for (const int32 index : groups.Value().Components(group)) {
            const IntVec2 base = sectionBases[static_cast<usize>(index)];
            auto source = FindPolyteSource(world, components[static_cast<usize>(index)],
                                           IntVec2(base.x / quads, base.y / quads));
            if (!source) {
                return Result<void>::Failure(source.Error());
            }

            if (auto added = sources.TryPushBack(source.Value()); !added) {
                return added;
            }
        }

        if (auto added = AddPolyteGroup(settings.Value(), level, sources.View(), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildTerrainPolyteGroups(World& world, ObjectHandle proxy, AssetId level,
                                      Array<TerrainPolyteGroup>& out) noexcept {
    out.Clear();
    if (level.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = terrains != nullptr ? FindPolyteInfo(*terrains, proxy) : nullptr;
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (terrains->HasMergeRequests(info->TerrainGuid(),
                                   TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto built = BuildGroups(world, *terrains, *info, proxy, level, out);
    if (!built) {
        out.Clear();
    }

    return built;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
