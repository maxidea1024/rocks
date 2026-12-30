// 지형 Polyte 메시의 파생 에셋 생성기 시험이다(Docs/Design/Terrain 16.3·16.4절, 16.10절 TN15f2):
// 저장된 레벨의 편집 데이터만으로 묶음의 메시를 만들고, 레시피와 다르거나 낡은 데이터는 거부한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainPolyteLevelTestSupport.h"

#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetDatabase/DerivedGeneratorScope.h>
#include <Base/InitializerList.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_polyte_generator_tests_file {

using namespace rocks::test::terrain_polyte_level;

namespace {

// 가로 아홉 component라 묶음은 여덟과 하나다.
constexpr LevelTerrainShape WideShape{9, 1};
constexpr uint32 FullGroupComponents = 8;
constexpr uint32 ComponentTriangles = 2 * LevelQuads * LevelQuads;

// 열린 패키지 집합에 생성기를 건 프로젝트다.
struct GeneratorScene {
    explicit GeneratorScene(AssetEnv& env, const char* tag) noexcept
        : level(env, tag, WideShape), generators(env.allocator),
          added(generators.Add(level.generator).IsOk()), scope(level.project.set, generators) {
        ready = level.ready && added;
    }

    // recipe의 메시를 원본 source에서 만들어 연다.
    Result<ObjectHandle> Open(const TerrainPolyteRecipe& recipe, uint64 source = LevelId) noexcept {
        LevelCookProject& project = level.project;
        String value(project.env.allocator);
        if (auto written = recipe.Encode(project.env.allocator, value); !written) {
            return Result<ObjectHandle>::Failure(written.Error());
        }

        const DerivedAssetRecipeView view{TerrainPolyteGeneratorName, FixedId(source),
                                          value.View()};
        if (auto entered = AddDerivedAsset(project.index, generators, view); !entered) {
            return Result<ObjectHandle>::Failure(entered.Error());
        }

        return project.set.Open(level.MeshId(recipe, source));
    }

    // 저장된 레벨의 cell 행을 data로 바꾼다. 레벨 파일은 그대로다.
    bool ReplaceRow(IntVec2 cell, const TerrainComponentEditData& data,
                    const TerrainEditDataOwner& owner) noexcept {
        LevelCookProject& project = level.project;
        auto opened = project.set.Open(FixedId(LevelId));
        LevelAsset* asset = opened ? Pointer<LevelAsset>(project.set.Registry(),
                                                         RepresentativeOf(project.set, LevelId))
                                   : nullptr;
        if (asset == nullptr) {
            return false;
        }

        for (LevelComponentData& row : asset->componentData) {
            if (row.type != GeneratedType<TerrainComponent>::Id()) {
                continue;
            }

            auto now = TerrainEditDataFormat::TryReadHeader(row.head.View());
            if (!now || now.Value().owner.sectionBase != cell * LevelQuads) {
                continue;
            }

            Array<uint8> bytes(project.env.allocator);
            if (!TerrainEditDataFormat::TryWrite(data, bytes, TerrainMergeKind::None, owner)) {
                return false;
            }

            row.head.Clear();
            if (!row.head.TryAppend(bytes.View().Slice(0, LevelComponentData::MaxHeadBytes))) {
                return false;
            }

            auto staged = project.set.StageBulk(FixedId(LevelId), Move(bytes));
            if (!staged) {
                return false;
            }

            row.data = staged.Value();
            row.codec = WorldBodyCodec::None;
            row.rawBytes = 0;
            return true;
        }

        return false;
    }

    // 저장된 레벨의 cell 행이다(없으면 null). 돌려준 행을 고쳐도 레벨 파일은 그대로다.
    LevelComponentData* RowAt(IntVec2 cell) noexcept {
        LevelCookProject& project = level.project;
        auto opened = project.set.Open(FixedId(LevelId));
        LevelAsset* asset = opened ? Pointer<LevelAsset>(project.set.Registry(),
                                                         RepresentativeOf(project.set, LevelId))
                                   : nullptr;
        if (asset == nullptr) {
            return nullptr;
        }

        for (LevelComponentData& row : asset->componentData) {
            auto header = TerrainEditDataFormat::TryReadHeader(row.head.View());
            if (row.type == GeneratedType<TerrainComponent>::Id() && header &&
                header.Value().owner.sectionBase == cell * LevelQuads) {
                return &row;
            }
        }

        return nullptr;
    }

    TerrainEditDataOwner OwnerOf(IntVec2 cell) const noexcept {
        return {level.project.terrainGuid, cell * LevelQuads};
    }

    PolyteLevelProject level;
    DerivedAssetGeneratorTable generators;
    bool added = false;
    DerivedGeneratorScope scope;
    bool ready = false;
};

TerrainPolyteRecipe SomeRecipe() noexcept {
    TerrainPolyteRecipe recipe;
    recipe.terrainGuid = Guid{1, 2};
    recipe.contentHash = LevelHashOf("content");
    return recipe;
}

} // namespace

// 레시피만으로 StaticMesh 항목을 낸다. 의존과 태그는 없다. 정규형이 아닌 글은 거부한다.
TEST(TerrainPolyte_GeneratorDescribes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const TerrainPolyteGenerator generator;
    CHECK(generator.Name() == TerrainPolyteGeneratorName);
    String value(env.allocator);
    REQUIRE(SomeRecipe().Encode(env.allocator, value));
    DerivedAssetDescription description(env.allocator);
    REQUIRE(generator.Describe({generator.Name(), FixedId(LevelId), value.View()}, description));
    CHECK(description.type == GeneratedType<StaticMesh>::Id());
    CHECK(description.exportTypes.IsEmpty() && description.dependencies.IsEmpty() &&
          description.tags.IsEmpty());

    for (const StringView bad : {StringView(), StringView("7"),
                                 StringView(value.View().Data(), value.View().ByteCount() - 1)}) {
        DerivedAssetDescription refused(env.allocator);
        CHECK(generator.Describe({generator.Name(), FixedId(LevelId), bad}, refused).Error() ==
              ErrorCode::InvalidArgument);
    }

    TargetProfile profile(env.allocator);
    CHECK(!TerrainPolyteGenerator::IsCookedFor(profile));
    profile.polyte = true;
    CHECK(!TerrainPolyteGenerator::IsCookedFor(profile));
    String backend(env.allocator);
    REQUIRE(backend.TryAssign("Vulkan") && profile.graphicsBackends.TryPushBack(Move(backend)));
    CHECK(TerrainPolyteGenerator::IsCookedFor(profile));
    profile.polyte = false;
    CHECK(!TerrainPolyteGenerator::IsCookedFor(profile));
}

// 저장된 레벨에서 만든 메시는 component마다 슬롯과 섹션 하나이고, 충돌과 거리장이 없다.
TEST(TerrainPolyte_GeneratorBuildsGroups) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    GeneratorScene scene(env, "terrain-polyte-generator");
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.level.project.set;
    const ObjectHandle terrain = scene.level.project.terrain;
    for (usize group = 0; group < 2; ++group) {
        auto recipe = scene.level.RecipeOf(terrain, group);
        REQUIRE(recipe);
        const uint32 components = group == 0 ? FullGroupComponents : 1;
        CHECK(recipe.Value().firstCell == IntVec2(static_cast<int32>(group) * 8, 0));
        auto opened = scene.Open(recipe.Value());
        REQUIRE(opened);
        const AssetId id = scene.level.MeshId(recipe.Value());
        auto asset = set.Registry().FindChild(set.Access(), opened.Value(), StringView());
        REQUIRE(asset);
        const StaticMesh* mesh = Pointer<StaticMesh>(set.Registry(), asset.Value());
        REQUIRE(mesh != nullptr);
        REQUIRE(mesh->materialSlots.Size() == components &&
                mesh->sectionInfo.Size() == components && mesh->sourceLods.Size() == 1);
        for (uint32 index = 0; index < components; ++index) {
            const MeshSectionInfoEntry& entry = mesh->sectionInfo[index];
            CHECK(entry.lod == 0 && entry.section == static_cast<int32>(index) &&
                  entry.info.materialIndex == static_cast<int32>(index));
            CHECK(!entry.info.enableCollision && !entry.info.affectDistanceFieldLighting &&
                  entry.info.castShadow);
            const MeshMaterialSlot& slot = mesh->materialSlots[index];
            CHECK(slot.slotName == slot.importedSlotName && slot.material.Handle().IsNull());
        }

        const VirtualGeometrySettings& geometry = mesh->virtualGeometry;
        CHECK(geometry.enabled && geometry.lerpUvs &&
              geometry.positionPrecision == recipe.Value().settings.positionPrecision &&
              geometry.maxEdgeLengthFactor == recipe.Value().settings.maxEdgeLengthFactor);
        const StaticMeshSourceLod& lod = mesh->sourceLods[0];
        CHECK(lod.hasSource && !lod.build.recomputeNormals && !lod.build.recomputeTangents &&
              !lod.build.generateLightmapUVs && lod.build.useFullPrecisionUVs);
        MeshSource source(env.allocator);
        REQUIRE(set.Find(id) != nullptr && set.Find(id)->store != nullptr);
        REQUIRE(source.Load(lod.source, *set.Find(id)->store, env.names));
        CHECK(source.Count(MeshElement::Triangle) == components * ComponentTriangles);
        CHECK(source.Count(MeshElement::PolygonGroup) == components);
    }

    CHECK(scene.level.generator.builds == 2);
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// 레시피가 가리키는 것이 저장된 레벨에 없거나 다르면 CorruptData다.
TEST(TerrainPolyte_GeneratorRefusesOtherContent) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    GeneratorScene scene(env, "terrain-polyte-refuses");
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.level.project.set;
    auto good = scene.level.RecipeOf(scene.level.project.terrain, 0);
    REQUIRE(good);
    const auto check = [&](const TerrainPolyteRecipe& recipe, ErrorCode error) noexcept {
        const uint32 errors = logs.ToolErrors();
        const usize count = set.Count();
        CHECK(scene.Open(recipe).Error() == error);
        CHECK(set.Find(scene.level.MeshId(recipe)) == nullptr && set.Count() == count);
        CHECK(logs.ToolErrors() == errors + 1);
    };

    TerrainPolyteRecipe recipe = good.Value();
    recipe.contentHash = LevelHashOf("other content");
    check(recipe, ErrorCode::CorruptData);

    // 묶음의 첫 칸이 아닌 칸, 없는 칸, int32를 넘는 자리다.
    for (const int32 cell : {1, 9, NumericLimits<int32>::Max()}) {
        recipe = good.Value();
        recipe.firstCell.x = cell;
        check(recipe, ErrorCode::CorruptData);
    }

    recipe = good.Value();
    recipe.terrainGuid = Guid{1, 2};
    check(recipe, ErrorCode::CorruptData);

    // 설정이 다르면 해시도 다르다.
    recipe = good.Value();
    ++recipe.settings.positionPrecision;
    check(recipe, ErrorCode::CorruptData);
    CHECK(scene.Open(good.Value()));
}

// 병합이 남은 데이터와 주인을 적지 않은 옛 데이터는 다시 저장하라고 한다.
TEST(TerrainPolyte_GeneratorRefusesUnfinishedData) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    GeneratorScene scene(env, "terrain-polyte-unfinished");
    REQUIRE(scene.ready);
    auto left = scene.level.RecipeOf(scene.level.project.terrain, 0);
    auto right = scene.level.RecipeOf(scene.level.project.terrain, 1);
    REQUIRE(left && right);
    const IntVec2 pendingCell(3, 0);
    auto pending = scene.level.DataAt(pendingCell)->TryClone();
    REQUIRE(pending);
    pending.Value().merged.pending = TerrainMergeKind::Heightmap;
    REQUIRE(scene.ReplaceRow(pendingCell, pending.Value(), scene.OwnerOf(pendingCell)));
    CHECK(scene.Open(left.Value()).Error() == ErrorCode::NotReady && logs.ToolErrors() == 1);

    // 다른 묶음의 행은 보지 않는다.
    CHECK(scene.Open(right.Value()));
    CHECK(logs.ToolErrors() == 1);

    // 다시 저장한 데이터로 바뀌면 같은 메시를 만든다.
    REQUIRE(scene.ReplaceRow(pendingCell, *scene.level.DataAt(pendingCell),
                             scene.OwnerOf(pendingCell)));
    CHECK(scene.Open(left.Value()));
    REQUIRE(scene.level.project.set.CloseOpened({}));

    // 첫 칸의 주인을 모르면 옛 데이터다.
    const IntVec2 first(8, 0);
    REQUIRE(scene.ReplaceRow(first, *scene.level.DataAt(first), {}));
    CHECK(scene.Open(right.Value()).Error() == ErrorCode::NotReady && logs.ToolErrors() == 2);

    // 같은 자리가 둘이면 손상이다.
    REQUIRE(scene.ReplaceRow(IntVec2(5, 0), *scene.level.DataAt(IntVec2(5, 0)),
                             scene.OwnerOf(IntVec2(4, 0))));
    CHECK(scene.Open(left.Value()).Error() == ErrorCode::CorruptData && logs.ToolErrors() == 3);
}

// 저장한 행에는 앞 byte의 사본이 있고, 주인은 bulk를 읽지 않고 그것으로 고른다.
TEST(TerrainPolyte_GeneratorPicksRowsByHead) {
    AssetEnv env;
    REQUIRE(PolyteRegisterTypes(env));
    TerrainTestLogs logs;
    GeneratorScene scene(env, "terrain-polyte-head");
    REQUIRE(scene.ready);
    auto left = scene.level.RecipeOf(scene.level.project.terrain, 0);
    auto right = scene.level.RecipeOf(scene.level.project.terrain, 1);
    REQUIRE(left && right);
    EditorPackageSet& set = scene.level.project.set;

    // 다른 묶음의 행은 bulk를 읽을 수 없어도 상관없다.
    constexpr uint32 NoBulk = 0x7777;
    LevelComponentData* other = scene.RowAt(IntVec2(2, 0));
    REQUIRE(other != nullptr && other->head.Size() == LevelComponentData::MaxHeadBytes);
    const BulkDataRef kept = other->data;
    other->data.bulkId = NoBulk;
    CHECK(scene.Open(right.Value()));
    CHECK(logs.ToolErrors() == 0);

    // 자기 묶음의 행이면 만들지 못한다.
    CHECK(!scene.Open(left.Value()) && logs.ToolErrors() == 1);
    other->data = kept;
    CHECK(scene.Open(left.Value()));
    REQUIRE(set.CloseOpened({}));

    // 사본이 없는 행만 남으면 옛 레벨이고, 읽을 수 없는 새 판이면 그 오류다.
    LevelComponentData* row = scene.RowAt(IntVec2(8, 0));
    REQUIRE(row != nullptr);
    Array<uint8> head = Move(row->head);
    row->head = Array<uint8>(env.allocator);
    CHECK(scene.Open(right.Value()).Error() == ErrorCode::NotReady && logs.ToolErrors() == 2);
    constexpr usize VersionByte = 4;
    ++head[VersionByte];
    row->head = Move(head);
    CHECK(scene.Open(right.Value()).Error() == ErrorCode::Unsupported && logs.ToolErrors() == 3);

    // 다른 묶음은 그 행과 무관하다.
    CHECK(scene.Open(left.Value()) && logs.ToolErrors() == 3);
}

} // namespace rocks::test::terrain_polyte_generator_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
