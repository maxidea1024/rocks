#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "TerrainLevelCookTestSupport.h"

#include <AssetRuntime/DerivedAsset.h>
#include <Mesh/MeshBuildSettings.h>
#include <MeshTools/StaticMeshCook.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <TerrainTools/Polyte/TerrainPolyteGenerator.h>
#include <TerrainTools/World/TerrainLevelTags.h>

// Polyte 지형의 레벨을 저장하고 쿠킹하는 시험 도구다(TerrainPolyteGeneratorTests,
// TerrainLevelPolyteCookTests).
namespace rocks::test::terrain_polyte_level {

using namespace rocks::test::terrain_level_cook;

inline constexpr Vec3d PolyteTestScale(100.0, 100.0, 100.0);

// 만든 횟수를 세는 제품 생성기다.
class CountingPolyteGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return generator_.Name();
    }

    uint32 Version() const noexcept override {
        return generator_.Version();
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override {
        return generator_.Describe(recipe, out);
    }

    Result<void> Build(const DerivedAssetBuildContext& context) const noexcept override {
        ++builds;
        return generator_.Build(context);
    }

    mutable uint32 builds = 0;

private:
    TerrainPolyteGenerator generator_;
};

class PolyteCookExtension final : public LevelCookExtension {
public:
    Result<void> Register(LevelCookProcessor&, CookProcessorTable& processors) noexcept override {
        return RegisterStaticMeshCookProcessors(&mesh_, processors);
    }

private:
    StaticMeshCookProcessor mesh_;
};

// Polyte를 켠 지형을 저장한 프로젝트다. 묶음은 이 시험이 만들어 넣는다.
struct PolyteLevelProject {
    PolyteLevelProject(AssetEnv& env, const char* tag, const LevelTerrainShape& shape) noexcept
        : project(env, tag, shape) {
        project.generator = &generator;
        project.generatorFilter = &TerrainPolyteGenerator::IsCookedFor;
        project.extension = &extension;
        project.polyte = true;
        ready = project.ready && RegisterTerrainLevelTags(project.hooks, project.tokens) &&
                SaveGroups();
    }

    // 지금 편집 데이터로 모든 proxy의 묶음을 만든다.
    bool RefreshGroups() noexcept {
        const TerrainInfo* info =
            project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(project.terrainGuid);
        if (info == nullptr) {
            return false;
        }

        for (usize index = 0; index <= info->RegionCount(); ++index) {
            const ObjectHandle proxy =
                index == info->RegionCount() ? project.terrain : info->RegionAt(index);
            if (!RefreshProxy(*info, proxy)) {
                return false;
            }
        }

        return true;
    }

    bool SaveGroups() noexcept {
        return RefreshGroups() && project.Save();
    }

    bool RefreshProxy(const TerrainInfo& info, ObjectHandle proxy) noexcept {
        Allocator& allocator = project.env.allocator;
        World& world = *project.world;
        Array<IntVec2> bases(allocator);
        Array<const TerrainComponentEditData*> data(allocator);
        for (int32 y = 0; y < project.shape.componentsY; ++y) {
            for (int32 x = 0; x < project.shape.componentsX; ++x) {
                const IntVec2 cell(x, y);
                if (info.ComponentProxy(cell) != proxy) {
                    continue;
                }

                if (!bases.TryPushBack(cell * LevelQuads) || !data.TryPushBack(DataAt(cell))) {
                    return false;
                }
            }
        }

        auto groups = TerrainPolyteGroups::Create(LevelQuads, bases.View());
        if (!groups) {
            return false;
        }

        return world
            .With<TerrainProxy>(
                proxy,
                [&](TerrainProxy& value) noexcept -> Result<void> {
                    value.enablePolyte = true;
                    value.polyteGroups.Clear();
                    auto settings = TerrainPolyteSettings::Decide(value, PolyteTestScale);
                    if (!settings) {
                        return Result<void>::Failure(settings.Error());
                    }

                    for (usize index = 0; index < groups.Value().Count(); ++index) {
                        Array<TerrainPolyteSource> sources(allocator);
                        for (const int32 component : groups.Value().Components(index)) {
                            const IntVec2 base = bases[static_cast<usize>(component)];
                            if (auto pushed = sources.TryPushBack(TerrainPolyteSource{
                                    IntVec2(base.x / LevelQuads, base.y / LevelQuads),
                                    data[static_cast<usize>(component)]});
                                !pushed) {
                                return pushed;
                            }
                        }

                        auto hash = TerrainPolyteContentHash(settings.Value(), sources.View());
                        if (!hash) {
                            return Result<void>::Failure(hash.Error());
                        }

                        TerrainPolyteGroup group(value.polyteGroups.GetAllocator());
                        group.firstCell = sources[0].cell;
                        group.settings = settings.Value();
                        group.contentHash = hash.Value();
                        if (auto assigned = group.level.TryAssign(FixedId(LevelId), StringView());
                            !assigned) {
                            return assigned;
                        }

                        if (auto pushed = value.polyteGroups.TryPushBack(Move(group)); !pushed) {
                            return pushed;
                        }
                    }

                    return Result<void>::Success();
                })
            .IsOk();
    }

    // 편집 World의 칸 cell component의 편집 데이터다(없으면 null).
    TerrainComponentEditData* DataAt(IntVec2 cell) noexcept {
        const TerrainInfo* info =
            project.world->GetSubsystem<TerrainWorldSubsystem>()->FindInfo(project.terrainGuid);
        TerrainComponentEditData* data = nullptr;
        if (info != nullptr) {
            (void)project.world->With<TerrainComponent>(
                info->FindComponent(cell),
                [&](TerrainComponent& value) noexcept { data = value.EditData(); });
        }

        return data;
    }

    // proxy의 묶음 index의 레시피다.
    Result<TerrainPolyteRecipe> RecipeOf(ObjectHandle proxy, usize index) noexcept {
        auto recipe = project.world->With<TerrainProxy>(
            proxy, [&](TerrainProxy& value) noexcept -> Result<TerrainPolyteRecipe> {
                return index < value.polyteGroups.Size()
                           ? Result<TerrainPolyteRecipe>::Success(TerrainPolyteRecipe::Of(
                                 value.terrainGuid, value.polyteGroups[index]))
                           : Result<TerrainPolyteRecipe>::Failure(ErrorCode::NotFound);
            });
        return recipe;
    }

    // 원본이 level인 레시피의 파생 id다(글로 바꾸지 못하면 null).
    AssetId MeshId(const TerrainPolyteRecipe& recipe, uint64 level = LevelId) noexcept {
        String value(project.env.allocator);
        if (!recipe.Encode(project.env.allocator, value)) {
            return {};
        }

        auto id = DerivedAssetId({TerrainPolyteGeneratorName, FixedId(level), value.View()});
        return id ? id.Value() : AssetId{};
    }

    AssetId MeshIdOf(ObjectHandle proxy, usize index) noexcept {
        auto recipe = RecipeOf(proxy, index);
        return recipe ? MeshId(recipe.Value()) : AssetId{};
    }

    CountingPolyteGenerator generator;
    PolyteCookExtension extension;
    LevelCookProject project;
    bool ready = false;
};

inline bool PolyteRegisterTypes(AssetEnv& env) noexcept {
    return LevelRegisterTypes(env) && RegisterMeshTypes(env.modules).IsOk();
}

} // namespace rocks::test::terrain_polyte_level

#endif // ROCKS_WITH_EDITOR_DATA
