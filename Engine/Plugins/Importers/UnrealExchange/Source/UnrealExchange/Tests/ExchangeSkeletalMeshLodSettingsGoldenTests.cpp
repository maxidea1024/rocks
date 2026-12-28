#include "ExchangeCookedAssetsTestSupport.h"

#include <AnimationTools/AnimationClipCook.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshTools/PhysicsAssetCook.h>
#include <MeshTools/SkeletalMeshCook.h>

// golden 묶음 GoldenLods.rxbundle의 시험이다(Docs/Design/UnrealExchange 27.4절): UE에서 만든 LOD
// 설정 에셋과 그것을 쓰는 스킨 메시를 임포트 → 재임포트 → 쿠킹 → 로드한다. LOD 1은 본 Tip을 빼고
// 클립의 pose를 굽는다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_skeletal_mesh_lod_settings_golden_tests_file {

namespace {

constexpr StringView Bundle = "GoldenLods.rxbundle";
constexpr StringView CookProfile = "LodSettingsGolden";
constexpr const char* LoadSite = "lod-settings-golden-test";
constexpr StringView SettingsAsset = "/Game/Unreal/Game/RxGoldenLods/LS_GoldenLods";
constexpr StringView MeshAsset =
    "/Game/Unreal/Game/RxGoldenLods/SK_Column/SkeletalMeshes/SK_Column";

// 스킨 메시, 물리 에셋, 클립의 쿠킹 처리기다.
struct LodsCook {
    static Result<void> Register(void* state, CookProcessorTable& table) noexcept {
        LodsCook& cook = *static_cast<LodsCook*>(state);
        if (auto skin = RegisterSkeletalMeshCookProcessors(&cook.skin, table); !skin) {
            return skin;
        }

        if (auto physics = RegisterPhysicsAssetCookProcessor(&cook.physics, table); !physics) {
            return physics;
        }

        return RegisterAnimationClipCookProcessors(&cook.clip, table);
    }

    SkeletalMeshCookProcessor skin;
    PhysicsAssetCookProcessor physics;
    AnimationClipCookProcessor clip;
};

// 쿠킹한 메시의 LOD 둘이 에셋의 값과 본 목록을 따르는지 본다.
void CheckCookedMesh(CookedAssets& assets) {
    AssetManager& manager = *assets.manager;
    const auto id = manager.FindByPath(MeshAsset);
    REQUIRE(id);
    AssetRequest request;
    request.id = id.Value();
    auto lease = manager.LoadBlocking(request, LoadSite);
    REQUIRE(lease);
    bool read = false;
    const Result<void> opened = manager.With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto borrow = registry.Resolve<SkeletalMesh>(registry.OwnerAccess(), object);
        if (!borrow) {
            return;
        }

        auto mesh = borrow.Value().Get();
        if (!mesh || mesh.Value()->renderData.lods.Size() != 2) {
            return;
        }

        read = true;
        const SkinnedRenderLod& base = mesh.Value()->renderData.lods[0];
        const SkinnedRenderLod& reduced = mesh.Value()->renderData.lods[1];
        CHECK(mesh.Value()->minLod.defaultValue == 1);
        CHECK(base.screenSize == 1.0f && base.boneMap.Size() == 2);
        CHECK(reduced.screenSize == 0.375f && reduced.lodHysteresis == 0.0625f);
        CHECK(reduced.boneMap.Size() == 1 && reduced.boneMap[0] == 0);
    });
    CHECK(opened && read);
}

} // namespace

TEST(UnrealExchange_GoldenSkeletalMeshLodSettings) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux14-golden");
        REQUIRE(scene.ready);
        scene.bundle.Clear();
        REQUIRE(FixtureSourcePath(Bundle, scene.bundle));
        Tool tool(allocator);
        // 메시, 스켈레톤, 물리 에셋, 클립, LOD 설정이다.
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        const int32 imported = tool.Unreal(run);
        if (imported != 0 || !tool.Out("5 created, 0 reimported, 0 failed")) {
            tool.Print("asset-import-unreal");
        }

        CHECK(imported == 0 && tool.Out("5 created, 0 reimported, 0 failed"));
        const StringView meshInfo[] = {MeshAsset, scene.project.View()};
        CHECK(tool.Info(meshInfo) == 0 && tool.Out(SettingsAsset));
        // UE가 에셋의 값을 메시에 쓰며 굽는 클립만 비웠다(27.3절).
        CHECK(tool.Out("sourceLods[1].bakePose=none") && tool.Out("sourceLods[1].screenSize") &&
              tool.Out("lodHysteresis=0.0625") && tool.Out("minLod.defaultValue=1"));
        const StringView info[] = {SettingsAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        CHECK(tool.Out("lodHysteresis=0.0625") && tool.Out("weightOfPrioritization=2.5") &&
              tool.Out("bone=Tip") && tool.Out("percentTriangles=0.5") &&
              tool.Out("minLod.defaultValue=1") && tool.Out("lods[1].sectionsToPrioritize[0]=0") &&
              tool.Out("lods[1].bakePose=/Game/Unreal/Game/RxGoldenLods/SK_Column/SkeletalMeshes/"
                       "SK_Column_Anim"));
        String before(allocator);
        REQUIRE(Keep(tool, before));
        CHECK(tool.Unreal(run) == 0 && tool.Out("0 created, 5 reimported, 0 failed"));
        CHECK(tool.Info(info) == 0 && StringView(tool.captured.out.View()) == before.View());

        Scene engine(allocator, "ux14-engine");
        LodsCook cook;
        REQUIRE(CookScene(tool, scene, engine, CookProfile, {&LodsCook::Register, &cook}));
        CookedAssets assets(allocator, CookProfile);
        REQUIRE(assets.Start(scene));
        CheckCookedMesh(assets);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_skeletal_mesh_lod_settings_golden_tests_file
