#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"
#include "ExchangePhysicsAssetTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/UnrealPhysicsAssetImporter.h>

// 교환 물리 에셋 임포트 시험이다(Docs/Design/UnrealExchange 22.4절): 물리 재질을 참조하는 작은
// 묶음의 명령 임포트(값·참조·볼록 형상 bulk), 편집한 뒤 재임포트가 새 임포트와 같은 결과, 검증
// 위반과 형식 위반의 거부.
using namespace rocks;
using namespace rocks::asset_database_test;
using namespace rocks::exchange_test;
namespace exchange_physics_asset_import_tests_file {

namespace {

constexpr StringView MiniBundle = "Mini.rxbundle";
constexpr StringView PhysicsAssetName = "/Game/Unreal/Game/P/PA";
constexpr StringView MaterialName = "/Game/Unreal/Game/P/PM";

// 물리 재질과 그것을 참조하는 물리 에셋(PhysicsAssetDump에 edits를 더한 것)의 묶음을 scene 아래에
// 쓰고 그 절대 경로를 path에 둔다. withMaterial이 거짓이면 물리 재질을 묶음에 넣지 않는다.
bool WriteMini(Scene& scene, Span<const JsonEdit> edits, StringBuilderBase& path,
               bool withMaterial = true) noexcept {
    StringBuilder<> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    if (!MakePhysicsAssetDocument(scene.allocator, edits, asset) ||
        !file.TryAppendFormat("{}/assets/Game/P/PA.json", MiniBundle) ||
        !scene.WriteText(file.View(), asset.View())) {
        return false;
    }

    file.Clear();
    if (withMaterial &&
        (!file.TryAppendFormat("{}/assets/Game/P/PM.json", MiniBundle) ||
         !scene.WriteText(file.View(),
                          R"({"objectPath": "/Game/P/PM.PM", "class": "PhysicalMaterial", )"
                          R"("ueClass": "/Script/PhysicsCore.PhysicalMaterial", )"
                          R"("dependencies": [], "diagnostics": [], )"
                          R"("settings": {"Friction": 0.5}, "data": {}})"))) {
        return false;
    }

    const StringView material =
        withMaterial ? StringView(R"(, {"objectPath": "/Game/P/PM.PM", "class": )"
                                  R"("PhysicalMaterial", "file": "assets/Game/P/PM.json"})")
                     : StringView{};
    StringBuilder<> manifest(scene.allocator);
    file.Clear();
    return file.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           manifest.TryAppendFormat(
               R"({{"formatVersion": 2, "exporter": {{"plugin": "RocksExport", )"
               R"("pluginVersion": "1.0.0", "engineVersion": "5.8.4", "engineCommit": "0"}}, )"
               R"("projectSettings": {{"substrate": false, "retainJpegFormat": true}}, "assets": [)"
               R"({{"objectPath": "/Game/P/PA.PA", "class": "PhysicsAsset", )"
               R"("file": "assets/Game/P/PA.json"}}{}], "redirects": []}})",
               material) &&
           scene.WriteText(file.View(), manifest.View()) &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

} // namespace

// asset-import-unreal: 새 임포트의 값·참조·bulk와, 필드를 고친 뒤 재임포트의 되돌림.
TEST(UnrealExchangePhysicsAsset_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux12b-command");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteMini(scene, {}, bundle));
        Tool tool(allocator);
        const StringView dry[] = {bundle.View(), "--dry-run", scene.project.View()};
        CHECK(tool.Unreal(dry) == 0);
        CHECK(tool.Out("asset-import-unreal: plan-create /Game/P/PA.PA /Game/Unreal/Game/P/PA\n") &&
              tool.Out("asset-import-unreal: 2 to create, 0 to reimport, 0 failed, 0 skipped"));

        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        const bool created =
            tool.Out("asset-import-unreal: 2 created, 0 reimported, 0 failed, 0 skipped") &&
            !tool.Error("warning");
        if (!created) {
            tool.Print("physics asset import");
        }

        CHECK(created);
        const StringView info[] = {PhysicsAssetName, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        const StringView fields[] = {"bodies[0].boneName=Root",
                                     "bodies[0].physicsType=Kinematic",
                                     "bodies[0].collisionResponse=Disabled",
                                     "bodies[0].settings.positionIterations=12",
                                     "bodies[0].settings.linearDamping=0.25",
                                     "bodies[0].physicalAnimationProfiles[0].profileName=Follow",
                                     "bodies[1].boneName=Tip",
                                     "constraints[0].jointName=Tip",
                                     "constraints[0].parentBone=Root",
                                     "constraints[0].defaults.limits.linearX=Limited",
                                     "constraints[0].defaults.limits.linearLimit=4",
                                     "constraints[0].profiles[0].profileName=Loose",
                                     "collisionDisabledPairs[0].second=1",
                                     "notForDedicatedServer=true",
                                     MaterialName};
        bool complete = true;
        for (const StringView field : fields) {
            complete = complete && tool.Out(field);
        }

        if (!complete) {
            tool.Print("physics asset info");
        }

        CHECK(complete);
        String before(allocator);
        REQUIRE(Keep(tool, before));

        // 값과 참조를 고친 뒤 재임포트하면 새 임포트와 같은 결과다.
        const StringView edit[] = {PhysicsAssetName,
                                   "notForDedicatedServer=false",
                                   "bodies[0].settings.linearDamping=0.75",
                                   "bodies[0].physicalMaterial=none",
                                   "bodies[0].settings.physMaterialOverride=none",
                                   "constraints[0].defaults.limits.linearLimit=9",
                                   scene.project.View()};
        if (tool.Set(edit) != 0) {
            tool.Print("physics asset edit");
            CHECK(false);
        }

        CHECK(tool.Info(info) == 0 && !tool.Out(MaterialName) &&
              tool.Out("bodies[0].settings.linearDamping=0.75") &&
              tool.Out("constraints[0].defaults.limits.linearLimit=9"));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 2 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());

        const StringView importInfo[] = {PhysicsAssetName, "--import", scene.project.View()};
        CHECK(tool.Info(importInfo) == 0 &&
              tool.Out("import.importer=unreal_physics_asset 1 current"));

        // 줄어든 덤프의 재임포트는 옛 body·constraint·쌍을 남기지 않는다.
        const JsonEdit fewer[] = {
            {"settings.SkeletalBodySetups.0", ""},   {"settings.ConstraintSetup", "[]"},
            {"data.constraintDefaults", "[]"},       {"data.collisionDisabledPairs", "[]"},
            {"settings.bNotForDedicatedServer", ""},
        };
        bundle.Clear();
        REQUIRE(WriteMini(scene, fewer, bundle));
        const StringView again[] = {bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(again) == 0);
        CHECK(tool.Info(info) == 0);
        CHECK(tool.Out("bodies[0].boneName=Tip") && !tool.Out("bodies[1]") &&
              !tool.Out("constraints[0]") && !tool.Out("collisionDisabledPairs[0]") &&
              tool.Out("notForDedicatedServer=false") && !tool.Out(MaterialName));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 묶음과 프로젝트에 없는 물리 재질은 경고 하나이고 참조만 비운다(22.2절 3번).
TEST(UnrealExchangePhysicsAsset_MissingMaterial) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux12b-missing");
        REQUIRE(scene.ready);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteMini(scene, {}, bundle, false));
        Tool tool(allocator);
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        const bool warned =
            tool.Out("asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped") &&
            tool.Error("asset-import-unreal: MissingUnrealDependency: /Game/P/PA.PA: warning "
                       "MissingTarget /Game/P/PM.PM");
        if (!warned) {
            tool.Print("physics asset without material");
        }

        CHECK(warned);
        const StringView info[] = {PhysicsAssetName, scene.project.View()};
        CHECK(tool.Info(info) == 0 && tool.Out("bodies[0].boneName=Root") &&
              !tool.Out(MaterialName));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 저장 전 검증(ValidatePhysicsAsset)·형식 위반은 그 에셋만 실패하고 재질은 만든다.
TEST(UnrealExchangePhysicsAsset_InvalidDumps) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        struct Case {
            const char* tag;
            JsonEdit edit;
            StringView code;
        };

        const Case cases[] = {
            {"ux12b-bone",
             {"settings.SkeletalBodySetups.1.properties.BoneName", R"("Root")"},
             "InvalidSource"},
            {"ux12b-none",
             {"settings.SkeletalBodySetups.1.properties.BoneName", R"("None")"},
             "InvalidSource"},
            {"ux12b-radius",
             {"settings.SkeletalBodySetups.0.properties.AggGeom.SphereElems.0.Radius", "-1"},
             "InvalidSource"},
            // 볼록 형상의 index가 점 밖이다.
            {"ux12b-convex",
             {"settings.SkeletalBodySetups.0.properties.AggGeom.ConvexElems.0.IndexData",
              "[0, 1, 9]"},
             "InvalidSource"},
            {"ux12b-angle",
             {"data.constraintDefaults.0.ConeLimit.Swing1LimitDegrees", "400"},
             "InvalidSource"},
            {"ux12b-range", {"data.collisionDisabledPairs", "[[0, 2]]"}, "InvalidSource"},
            {"ux12b-order", {"data.collisionDisabledPairs", "[[1, 0]]"}, "InvalidSource"},
            {"ux12b-pairs", {"data.collisionDisabledPairs", ""}, "CorruptBundle"},
        };
        for (const Case& item : cases) {
            Scene scene(allocator, item.tag);
            REQUIRE(scene.ready);
            StringBuilder<512> bundle(allocator);
            REQUIRE(WriteMini(scene, Span<const JsonEdit>(&item.edit, 1), bundle));
            Tool tool(allocator);
            const StringView run[] = {bundle.View(), scene.project.View()};
            const int32 code = tool.Unreal(run);
            const bool rejected =
                code == 1 &&
                tool.Out("asset-import-unreal: 1 created, 0 reimported, 1 failed, 0 skipped") &&
                tool.Error(item.code);
            if (!rejected) {
                tool.Print(item.tag);
            }

            CHECK(rejected);
            const StringView info[] = {PhysicsAssetName, scene.project.View()};
            CHECK(tool.Info(info) != 0);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_physics_asset_import_tests_file
