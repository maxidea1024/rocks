// 지형 Polyte 메시의 파생 에셋 생성기(Docs/Design/Terrain 16.3·16.4절).
#include <TerrainTools/Polyte/TerrainPolyteGenerator.h>

#include <Base/Compiler.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <Terrain/TerrainAllocator.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../TerrainToolsLog.h"
#include "TerrainPolyteRows.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <TerrainTools/Polyte/TerrainPolyteMesh.h>
#endif

namespace rocks {

namespace {

// 메시를 만드는 식이나 메시의 설정을 고치면 올린다.
constexpr uint32 PolyteGeneratorVersion = 1;

#if ROCKS_WITH_EDITOR_DATA

// 대체 메시에 남길 삼각형의 비율이다. 그리지 않지만 정적 메시에는 LOD 0이 있어야 한다.
constexpr float PolyteFallbackTriangles = 0.01f;

// 레시피의 설정으로 읽은 데이터를 쓰지 못했다. 할당 실패는 부르는 쪽이 알린다.
Result<void> FailPolyteData(const DerivedAssetBuildContext& context,
                            const TerrainPolyteRecipe& recipe, ErrorCode error) noexcept {
    if (error != ErrorCode::OutOfMemory) {
        Log::Error(LogTerrainTools,
                   "The Polyte mesh of the terrain component group at cell ({X}, {Y}) in level "
                   "{Level} cannot be made: its recorded settings do not fit the terrain data of "
                   "the level ({Error}); open the level and save it again",
                   recipe.firstCell.x, recipe.firstCell.y, context.recipe.source,
                   ErrorCodeName(error));
    }

    return Result<void>::Failure(error);
}

// 원본 레벨에서 묶음을 읽고 레시피와 같은 내용인지 본다.
Result<void> LoadPolyteRows(const DerivedAssetBuildContext& context,
                            const TerrainPolyteRecipe& recipe, TerrainPolyteRows& rows) noexcept {
    const EditorPackageInfo* info = context.packages.Find(context.recipe.source);
    if (info == nullptr || info->store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto borrow =
        context.packages.Registry().Resolve<LevelAsset>(context.packages.Access(), context.source);
    auto level = borrow ? borrow.Value().Get() : Result<LevelAsset*>::Failure(borrow.Error());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    if (auto read = rows.Load(*info->store, level.Value()->componentData.View(),
                              context.recipe.source, recipe);
        !read) {
        return read;
    }

    auto hash = TerrainPolyteContentHash(recipe.settings, rows.Sources());
    if (!hash) {
        return FailPolyteData(context, recipe, hash.Error());
    }

    if (hash.Value() != recipe.contentHash) {
        Log::Error(LogTerrainTools,
                   "The Polyte mesh of the terrain component group at cell ({X}, {Y}) in level "
                   "{Level} was recorded for other terrain data than the level holds; open the "
                   "level and save it again",
                   recipe.firstCell.x, recipe.firstCell.y, context.recipe.source);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

// 원본 LOD의 빌드 설정이다. 법선과 tangent는 채운 값을 그대로 쓰고, layer 좌표는 half에 담기지
// 않는다.
MeshBuildSettings PolyteBuildSettings() noexcept {
    MeshBuildSettings build;
    build.recomputeNormals = false;
    build.recomputeTangents = false;
    build.useFullPrecisionUVs = true;
    build.generateLightmapUVs = false;
    return build;
}

VirtualGeometrySettings PolyteGeometrySettings(const TerrainPolyteSettings& settings) noexcept {
    VirtualGeometrySettings geometry;
    geometry.enabled = true;
    geometry.lerpUvs = true;
    geometry.positionPrecision = settings.positionPrecision;
    geometry.maxEdgeLengthFactor = settings.maxEdgeLengthFactor;
    geometry.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
    geometry.fallbackPercentTriangles = PolyteFallbackTriangles;
    return geometry;
}

// component마다 빈 머티리얼 슬롯 하나다. 머티리얼은 그리는 component가 준다(16.5절).
Result<void> SetPolyteSlots(const DerivedAssetBuildContext& context, NamePool& names,
                            Span<const TerrainPolyteSource> sources, StaticMesh& mesh) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    const ObjectAccessContext access = context.packages.Access();
    if (auto cleared = registry.ClearElements(access, context.asset, mesh.materialSlots);
        !cleared) {
        return cleared;
    }

    String text(context.allocator);
    for (const TerrainPolyteSource& source : sources) {
        if (auto written = TerrainPolyteMesh::SlotName(source.cell, text); !written) {
            return written;
        }

        auto name = names.TryIntern(text.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto added = registry.AddElement(access, context.asset, mesh.materialSlots);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        MeshMaterialSlot& slot = mesh.materialSlots[added.Value()];
        slot.slotName = name.Value();
        slot.importedSlotName = name.Value();
    }

    return Result<void>::Success();
}

// 섹션 번호는 슬롯 번호와 같다. 지형의 충돌, 거리장, 간접광은 heightmap 경로가 맡는다.
Result<void> MakePolyteSections(usize count, Array<MeshSectionInfoEntry>& out) noexcept {
    for (usize index = 0; index < count; ++index) {
        MeshSectionInfoEntry entry;
        entry.section = static_cast<int32>(index);
        entry.info.materialIndex = static_cast<int32>(index);
        entry.info.enableCollision = false;
        entry.info.affectDistanceFieldLighting = false;
        if (auto pushed = out.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> FillPolyteMesh(const DerivedAssetBuildContext& context,
                            const TerrainPolyteSettings& settings,
                            Span<const TerrainPolyteSource> sources,
                            const MeshSource& source) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto id = DerivedAssetId(context.recipe);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    auto borrow = registry.Resolve<StaticMesh>(context.packages.Access(), context.asset);
    auto pointer = borrow ? borrow.Value().Get() : Result<StaticMesh*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    StaticMesh& mesh = *pointer.Value();
    if (auto set = SetPolyteSlots(context, *names, sources, mesh); !set) {
        return set;
    }

    Array<MeshSectionInfoEntry> sections(mesh.sectionInfo.GetAllocator());
    if (auto made = MakePolyteSections(sources.Size(), sections); !made) {
        return made;
    }

    Array<StaticMeshSourceLod> lods(mesh.sourceLods.GetAllocator());
    if (auto added = lods.TryEmplaceBack(lods.GetAllocator()); !added) {
        return Result<void>::Failure(added.Error());
    }

    lods[0].hasSource = true;
    lods[0].build = PolyteBuildSettings();
    // 실패할 수 있는 마지막 일이다: 뒤에서 실패하면 둔 bulk를 떼야 한다.
    if (auto staged = StageMeshSource(context.packages, id.Value(), source, *names, lods[0].source);
        !staged) {
        return staged;
    }

    mesh.sourceLods = Move(lods);
    mesh.sectionInfo = Move(sections);
    mesh.virtualGeometry = PolyteGeometrySettings(settings);
    return Result<void>::Success();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace

StringView TerrainPolyteGenerator::Name() const noexcept {
    return TerrainPolyteGeneratorName;
}

uint32 TerrainPolyteGenerator::Version() const noexcept {
    return PolyteGeneratorVersion;
}

Result<void> TerrainPolyteGenerator::Describe(const DerivedAssetRecipeView& recipe,
                                              DerivedAssetDescription& out) const noexcept {
    if (auto parsed = TerrainPolyteRecipe::Parse(TerrainAllocator(), recipe.value); !parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    out.type = GeneratedType<StaticMesh>::Id();
    return Result<void>::Success();
}

Result<void> TerrainPolyteGenerator::Build(const DerivedAssetBuildContext& context) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto recipe = TerrainPolyteRecipe::Parse(TerrainAllocator(), context.recipe.value);
    if (!recipe) {
        return Result<void>::Failure(recipe.Error());
    }

    TerrainPolyteRows rows;
    if (auto loaded = LoadPolyteRows(context, recipe.Value(), rows); !loaded) {
        return loaded;
    }

    MeshSource source(TerrainAllocator());
    const TerrainPolyteSettings& settings = recipe.Value().settings;
    if (auto built = TerrainPolyteMesh::Build(settings, rows.Sources(), source); !built) {
        return FailPolyteData(context, recipe.Value(), built.Error());
    }

    return FillPolyteMesh(context, settings, rows.Sources(), source);
#else
    // 편집 데이터를 읽는 도구 빌드에서만 만든다.
    (void)context;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

bool TerrainPolyteGenerator::IsCookedFor(const TargetProfile& profile) noexcept {
    return profile.polyte && !profile.graphicsBackends.IsEmpty();
}

} // namespace rocks
