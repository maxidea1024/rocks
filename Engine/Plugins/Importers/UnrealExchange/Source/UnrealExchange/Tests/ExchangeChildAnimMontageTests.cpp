#include "ExchangeImportTestSupport.h"

#include <Core/Memory/SystemAllocator.h>

// asset-import-unreal이 파생 AnimMontage(UE Child Montage)를 파생 컴포지션으로 만드는
// 시험이다(Docs/Design/UnrealExchange 21.9절).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_child_anim_montage_tests_file {

namespace {

constexpr StringView ClipPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Anim.SK_Column_Anim";
constexpr StringView SkeletonPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Skeleton.SK_Column_Skeleton";

struct Montage {
    StringView name;
    // 비어 있으면 독립 AnimMontage다.
    StringView parentPath;
    // UE가 부모에서 복사하지 않는 설정이다.
    bool autoBlendOut = true;
};

// montages의 묶음을 scene 아래 directory에 쓰고 그 절대 경로를 path에 둔다. 이름 순이어야 한다.
// 모두 /Game/A 아래에 있고, 부모의 경로는 /Game/RxGolden보다 앞서야 한다(의존은 경로 순이다).
bool WriteMontages(Scene& scene, StringView directory, Span<const Montage> montages,
                   StringBuilderBase& path) noexcept {
    StringBuilder<1024> manifest(scene.allocator);
    bool ok = static_cast<bool>(manifest.TryAppend(
        "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", \"pluginVersion\": "
        "\"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": \"0\"}, "
        "\"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, \"assets\": ["));
    for (usize index = 0; ok && index < montages.Size(); ++index) {
        const Montage& montage = montages[index];
        StringBuilder<4096> asset(scene.allocator);
        StringBuilder<256> file(scene.allocator);
        ok = asset.TryAppendFormat(
                 "{{\"objectPath\": \"/Game/A/{}.{}\", \"class\": \"AnimMontage\", \"ueClass\": "
                 "\"/Script/Engine.AnimMontage\", \"dependencies\": [",
                 montage.name, montage.name) &&
             (montage.parentPath.IsEmpty() ||
              asset.TryAppendFormat(
                  "{{\"objectPath\": \"{}\", \"class\": \"AnimMontage\", \"kind\": \"hard\"}}, ",
                  montage.parentPath)) &&
             asset.TryAppendFormat(
                 "{{\"objectPath\": \"{}\", \"class\": \"AnimSequence\", \"kind\": \"hard\"}}, "
                 "{{\"objectPath\": \"{}\", \"class\": \"Skeleton\", \"kind\": \"hard\"}}], "
                 "\"diagnostics\": [], \"settings\": {{\"Skeleton\": {{\"objectPath\": \"{}\"}}, "
                 "\"RateScale\": 1.5, \"bEnableAutoBlendOut\": {}",
                 ClipPath, SkeletonPath, SkeletonPath,
                 montage.autoBlendOut ? StringView("true") : StringView("false")) &&
             (montage.parentPath.IsEmpty() ||
              asset.TryAppendFormat(
                  ", \"ParentAsset\": {{\"objectPath\": \"{}\"}}, \"AssetMappingTable\": "
                  "{{\"subobject\": \"AssetMappingTable_0\", \"class\": "
                  "\"/Script/Engine.AssetMappingTable\", \"properties\": {{\"MappedAssets\": "
                  "[]}}}}",
                  montage.parentPath)) &&
             asset.TryAppendFormat(
                 "}}, \"data\": {{\"slotTracks\": [{{\"slot\": \"DefaultSlot\", \"segments\": ["
                 "{{\"clip\": {{\"objectPath\": \"{}\"}}, \"class\": \"AnimSequence\", "
                 "\"clipStartTime\": 0, \"clipEndTime\": 0.5, \"playRate\": 1, \"loopCount\": "
                 "2}}]}}], \"sections\": [{{\"name\": \"Opening\", \"startTime\": 0, "
                 "\"nextSection\": null, \"metadataCount\": 0}}], \"events\": [], "
                 "\"eventTracks\": [], \"curves\": []}}}}\n",
                 ClipPath) &&
             file.TryAppendFormat("{}/assets/Game/A/{}.json", directory, montage.name) &&
             scene.WriteText(file.View(), asset.View()) &&
             manifest.TryAppendFormat("{}{{\"objectPath\": \"/Game/A/{}.{}\", \"class\": "
                                      "\"AnimMontage\", \"file\": \"assets/Game/A/{}.json\"}}",
                                      index == 0 ? StringView("") : StringView(", "), montage.name,
                                      montage.name, montage.name);
    }

    StringBuilder<256> file(scene.allocator);
    return ok && manifest.TryAppend("], \"redirects\": []}\n") &&
           file.TryAppendFormat("{}/bundle.json", directory) &&
           scene.WriteText(file.View(), manifest.View()) &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), directory);
}

// 명령이 0을 돌려주고 출력에 expected가 있는지 본다. 아니면 출력을 남긴다.
bool Ran(const Tool& tool, int32 code, StringView expected) noexcept {
    if (code == 0 && tool.Out(expected)) {
        return true;
    }

    tool.Print("child AnimMontage import");
    return false;
}

struct Commands {
    explicit Commands(Scene& scene) noexcept : scene(scene), tool(scene.allocator) {
    }

    // 클립과 스켈레톤을 golden 묶음에서 먼저 임포트한다.
    bool ImportClip() noexcept {
        StringBuilder<256> only(scene.allocator);
        if (!only.TryAppendFormat("--only={}", ClipPath)) {
            return false;
        }

        const StringView args[] = {scene.bundle.View(), only.View(), scene.project.View()};
        return Ran(tool, tool.Unreal(args), "2 created, 0 reimported, 0 failed");
    }

    bool Import(StringView directory, Span<const Montage> montages, StringView expected) noexcept {
        StringBuilder<512> path(scene.allocator);
        if (!WriteMontages(scene, directory, montages, path)) {
            return false;
        }

        const StringView args[] = {path.View(), scene.project.View()};
        return Ran(tool, tool.Unreal(args), expected);
    }

    bool Shows(StringView asset, StringView expected) noexcept {
        const StringView args[] = {asset, scene.project.View()};
        return Ran(tool, tool.Info(args), expected);
    }

    Scene& scene;
    Tool tool;
};

} // namespace

// 부모보다 이름이 앞서는 자식도 부모를 가리킨다. 자식의 파일에는 부모에서 온 내용이 없고,
// 재임포트의 결과는 같다. 묶음에서 부모를 빼도 프로젝트에 있는 부모에 잇는다.
TEST(UnrealExchangeChildAnimMontage_ImportsTheLink) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "acm11d4-child");
        REQUIRE(scene.ready);
        Commands commands(scene);
        REQUIRE(commands.ImportClip());

        constexpr StringView Child = "/Game/Unreal/Game/A/Attack";
        const Montage both[] = {{"Attack", "/Game/A/Base.Base"}, {"Base", ""}};
        REQUIRE(
            commands.Import("Both.rxbundle", both, "2 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(!commands.tool.Error("warning"));
        CHECK(commands.Shows(Child, "parent=/Game/Unreal/Game/A/Base"));
        CHECK(commands.tool.Out("SK_Column_Skeleton") && !commands.tool.Out("Opening") &&
              !commands.tool.Out("DefaultSlot") && !commands.tool.Out("rateScale=1.5"));
        String before(allocator);
        REQUIRE(Keep(commands.tool, before));
        CHECK(scene.FileContains("Content/Unreal/Game/A/Attack.rasset", "/Game/A/Base.Base"));
        CHECK(commands.Shows("/Game/Unreal/Game/A/Base", "Opening"));

        REQUIRE(
            commands.Import("Both.rxbundle", both, "0 created, 2 reimported, 0 failed, 0 skipped"));
        CHECK(commands.Shows(Child, "parent=") &&
              StringView(commands.tool.captured.out.View()) == before.View());

        REQUIRE(commands.Import("Child.rxbundle", Span<const Montage>(both, 1),
                                "0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(!commands.tool.Error("MissingUnrealDependency"));
        CHECK(commands.Shows(Child, "parent=/Game/Unreal/Game/A/Base"));

        // UE에서 부모를 떼면 독립 컴포지션이 된다.
        const Montage detached[] = {{"Attack", ""}};
        REQUIRE(commands.Import("Detached.rxbundle", detached,
                                "0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(commands.Shows(Child, "Opening") && commands.tool.Out("rateScale=1.5") &&
              !commands.tool.Out("parent=/Game/Unreal/Game/A/Base"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// UE가 부모에서 복사하지 않는 설정이 부모와 다르면 알린다. 어디에도 없는 부모는 경고이고, 자식은
// UE가 복사해 둔 내용으로 독립 컴포지션이 된다.
TEST(UnrealExchangeChildAnimMontage_Warns) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "acm11d4-warn");
        REQUIRE(scene.ready);
        Commands commands(scene);
        REQUIRE(commands.ImportClip());

        const Montage differing[] = {{"Attack", "/Game/A/Base.Base", true}, {"Base", "", false}};
        REQUIRE(commands.Import("Differing.rxbundle", differing,
                                "2 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(commands.tool.Error("UnsupportedSetting"));
        CHECK(commands.Shows("/Game/Unreal/Game/A/Attack", "parent=/Game/Unreal/Game/A/Base"));

        const Montage orphan[] = {{"Orphan", "/Game/Ext/Gone.Gone"}};
        REQUIRE(commands.Import("Orphan.rxbundle", orphan,
                                "1 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(commands.tool.Error("MissingUnrealDependency") &&
              commands.tool.Error("/Game/Ext/Gone.Gone"));
        CHECK(commands.Shows("/Game/Unreal/Game/A/Orphan", "Opening") &&
              commands.tool.Out("rateScale=1.5"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_child_anim_montage_tests_file
