#include "ExchangeRetargetGoldenProject.h"

#include <Base/InitializerList.h>
#include <IkRig/IkRigBinding.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetProfile.h>
#include <stdio.h>

// UE에서 만든 rig 둘과 리타기터를 들이는 시험이다(Docs/Design/UnrealExchange 25.7절, 26.7절). 값과
// 미리 보기 메시의 연결, 메시가 실패하거나 없는 묶음, 실제 뼈대에 연결한 결과를 본다. UE와 같은
// 움직임인지는 ExchangeRetargetGoldenTests.cpp가 본다.
using namespace rocks;
using namespace rocks::exchange_test;
using namespace rocks::exchange_retarget_test;
namespace exchange_retarget_golden_import_tests_file {

namespace {

constexpr StringView GoldenFolder = "/Plugins/Importers/UnrealExchange/Tests/Bundles/";
constexpr StringView RetargetAsset = "/Game/Unreal/Game/RxGoldenRetarget/RTG_Golden";
constexpr StringView TargetRigAsset = "/Game/Unreal/Game/RxGoldenRetarget/IK_GoldenShort";
constexpr StringView OnlyRetarget = "--only=/Game/RxGoldenRetarget/RTG_Golden.RTG_Golden";
constexpr StringView AllCreated =
    "asset-import-unreal: 7 created, 0 reimported, 0 failed, 0 skipped";
constexpr StringView Documents[] = {
    "bundle.json",
    "assets/Game/RxGoldenRetarget/IK_GoldenShort.json",
    "assets/Game/RxGoldenRetarget/IK_GoldenTall.json",
    "assets/Game/RxGoldenRetarget/RTG_Golden.json",
    "assets/Game/RxGoldenRetarget/SK_GoldenShort/SkeletalMeshes/SK_GoldenShort.json",
    "assets/Game/RxGoldenRetarget/SK_GoldenShort/SkeletalMeshes/SK_GoldenShort_Skeleton.json",
    "assets/Game/RxGoldenRetarget/SK_GoldenTall/SkeletalMeshes/SK_GoldenTall.json",
    "assets/Game/RxGoldenRetarget/SK_GoldenTall/SkeletalMeshes/SK_GoldenTall_Skeleton.json",
};

bool Ran(const Tool& tool, StringView expected, int32 code) noexcept {
    const bool ran = code == 0 && tool.Out(expected);
    if (!ran) {
        tool.Print("command");
    }

    return ran;
}

// text의 from을 모두 to로 바꾼다. from이 비면 그대로다.
bool ReplaceAll(StringView text, StringView from, StringView to, StringBuilderBase& out) noexcept {
    usize start = 0;
    while (!from.IsEmpty()) {
        const usize at = text.Find(from, StringComparison::CaseSensitive,
                                   StringSearchDirection::FromStart, start);
        if (at == StringView::NotFound) {
            break;
        }

        if (!out.TryAppend(StringView(text.Data() + start, at - start)) || !out.TryAppend(to)) {
            return false;
        }

        start = at + from.ByteCount();
    }

    return static_cast<bool>(
        out.TryAppend(StringView(text.Data() + start, text.ByteCount() - start)));
}

// golden의 JSON만 프로젝트에 옮긴다. blob이 없으므로 메시를 들일 수 없다. from은 to로 바꾼다.
bool WriteDocuments(Scene& scene, StringView from, StringView to) noexcept {
    constexpr StringView Folder = "Broken.rxbundle";
    for (const StringView document : Documents) {
        StringBuilder<512> source(scene.allocator);
        StringBuilder<512> target(scene.allocator);
        StringBuilder<1024> text(scene.allocator);
        Array<char> bytes(scene.allocator);
        if (!source.TryAppendFormat("{}{}/{}", GoldenFolder, ExchangeRetargetGoldenProject::Bundle,
                                    document) ||
            !target.TryAppendFormat("{}/{}", Folder, document) ||
            !ReadRepositoryFile(scene.allocator, source.View(), bytes) ||
            !ReplaceAll(StringView(bytes.Data(), bytes.Size()), from, to, text) ||
            !scene.WriteText(target.View(), text.View())) {
            return false;
        }
    }

    scene.bundle.Clear();
    return static_cast<bool>(scene.bundle.TryAppendFormat("{}/{}", scene.root.Root(), Folder));
}

const RetargetProfile* FindProfile(const PoseRetarget& retarget, NamePool& names,
                                   StringView name) noexcept {
    const auto key = names.TryIntern(name);
    for (const RetargetProfile& profile : retarget.profiles) {
        if (key && profile.name == key.Value()) {
            return &profile;
        }
    }

    return nullptr;
}

// profile에 이 줄이 있으면 참이다. 비어 있는 이름은 없는 것이다.
bool HasLine(const RetargetProfile& profile, Name step, Name chain, StringView field,
             StringView value, Name curve, Name gameValue) noexcept {
    for (const RetargetOverride& line : profile.overrides) {
        if (line.step == step && line.chain == chain && line.field.View() == field &&
            line.value.View() == value && line.curve == curve && line.gameValue == gameValue) {
            return true;
        }
    }

    printf("  no line %.*s = %.*s\n", static_cast<int>(field.ByteCount()), field.Data(),
           static_cast<int>(value.ByteCount()), value.Data());
    return false;
}

} // namespace

// 메시 둘과 스켈레톤 둘, rig 둘, 리타기터가 함께 들어온다. 고른 리타기터만 들여도 같다.
TEST(UnrealExchangeRetargetGoldenImport_Links) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-golden-import");
        REQUIRE(scene.ready);
        scene.bundle.Clear();
        REQUIRE(FixtureSourcePath(ExchangeRetargetGoldenProject::Bundle, scene.bundle));
        Tool tool(allocator);
        const StringView only[] = {scene.bundle.View(), OnlyRetarget, scene.project.View()};
        CHECK(Ran(tool, AllCreated, tool.Unreal(only)));
        // 묶음에 넣지 않은 메시의 머티리얼과 물리 에셋만 알린다.
        CHECK(!tool.Error("RTG_Golden") && !tool.Error("IK_Golden"));

        const StringView rig[] = {TargetRigAsset, scene.project.View()};
        CHECK(Ran(tool,
                  "previewMesh=/Game/Unreal/Game/RxGoldenRetarget/SK_GoldenShort/SkeletalMeshes/"
                  "SK_GoldenShort",
                  tool.Info(rig)));
        const StringView info[] = {RetargetAsset, scene.project.View()};
        CHECK(Ran(tool,
                  "sourcePreviewMesh=/Game/Unreal/Game/RxGoldenRetarget/SK_GoldenTall/"
                  "SkeletalMeshes/SK_GoldenTall",
                  tool.Info(info)));
        CHECK(tool.Out("targetPreviewMesh=/Game/Unreal/Game/RxGoldenRetarget/SK_GoldenShort/"
                       "SkeletalMeshes/SK_GoldenShort"));
        CHECK(tool.Out("sourceRig=/Game/Unreal/Game/RxGoldenRetarget/IK_GoldenTall") &&
              tool.Out("targetRig=/Game/Unreal/Game/RxGoldenRetarget/IK_GoldenShort"));
        String before(allocator);
        REQUIRE(Keep(tool, before));

        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        CHECK(Ran(tool, "asset-import-unreal: 0 created, 7 reimported, 0 failed, 0 skipped",
                  tool.Unreal(run)));
        CHECK(tool.Info(info) == 0 && StringView(tool.captured.out.View()) == before.View());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 메시의 blob이 없으면 메시가 실패하고, 메시를 가리키는 rig와 리타기터도 실패한다.
TEST(UnrealExchangeRetargetGoldenImport_FailedMesh) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-golden-failed");
        REQUIRE(scene.ready && WriteDocuments(scene, {}, {}));
        Tool tool(allocator);
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 1);
        const bool counted =
            tool.Out("asset-import-unreal: 2 created, 0 reimported, 5 failed, 0 skipped");
        CHECK(counted);
        if (!counted) {
            tool.Print("failed mesh");
        }

        const StringView info[] = {RetargetAsset, scene.project.View()};
        CHECK(tool.Info(info) != 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 메시가 들일 수 없는 종류면 건너뛴다. rig와 리타기터는 미리 보기 메시 없이 들어온다.
TEST(UnrealExchangeRetargetGoldenImport_SkippedMesh) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-golden-skipped");
        REQUIRE(scene.ready &&
                WriteDocuments(scene, "\"class\": \"SkeletalMesh\"", "\"class\": \"World\""));
        Tool tool(allocator);
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        CHECK(Ran(tool, "asset-import-unreal: 5 created, 0 reimported, 0 failed, 2 skipped",
                  tool.Unreal(run)));
        CHECK(tool.Error("MissingUnrealDependency"));
        const StringView info[] = {RetargetAsset, scene.project.View()};
        CHECK(Ran(tool, "sourceRig=/Game/Unreal/Game/RxGoldenRetarget/IK_GoldenTall",
                  tool.Info(info)));
        CHECK(!tool.Out("PreviewMesh=/Game"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// UE에서 정한 값이 그대로 들어온다(RocksExportGoldenRigs.cpp, RocksExportGoldenRetarget.cpp).
TEST(UnrealExchangeRetargetGoldenImport_Values) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-golden-values");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        REQUIRE(ExchangeRetargetGoldenProject::Import(scene, tool));
        ExchangeRetargetGoldenProject project(allocator, scene, tool);
        REQUIRE(project.Open());
        const auto name = [&](StringView text) noexcept {
            const auto made = project.Names().TryIntern(text);
            return made ? made.Value() : Name();
        };

        const IkRig& rig = project.Rig(RetargetSide::Target);
        CHECK(rig.goals.Size() == 3 && rig.solvers.Size() == 6 && rig.excludedBones.Size() == 2);
        CHECK(rig.pelvisBone == name("pelvis") && rig.rootBone == name("root"));
        REQUIRE(rig.chains.Size() == 6);

        const PoseRetarget& retarget = project.Retarget();
        // op 스물하나에서 에셋의 값이 되는 셋과 목표 op 여덟을 뺀다.
        CHECK(retarget.steps.Size() == 10);
        CHECK(retarget.sourceScale.scale == 1.25f &&
              retarget.sourceScale.pivot == RetargetScalePivot::Bone &&
              retarget.sourceScale.pivotBone == name("pelvis") &&
              retarget.sourceScale.isPivotOnFloor);
        CHECK(retarget.sourcePose == name("Bent"));
        CHECK(retarget.sourcePoses.Size() == 2 && retarget.targetPoses.Size() == 2);
        CHECK(retarget.chainMap.Size() == 6);
        CHECK(!retarget.curves.copiesSource && retarget.curves.maps.Size() == 1);
        CHECK(retarget.gameValues.Size() == 3);

        const RetargetProfile* crouch = FindProfile(retarget, project.Names(), "Crouch");
        const RetargetProfile* stiff = FindProfile(retarget, project.Names(), "Stiff");
        const RetargetProfile* armed = FindProfile(retarget, project.Names(), "Armed");
        const RetargetProfile* aim = FindProfile(retarget, project.Names(), "Aim");
        REQUIRE(crouch != nullptr && stiff != nullptr && armed != nullptr && aim != nullptr);
        // Crouch는 UE에서 모든 설정을 담지만 다른 칸은 셋이다: 골반의 위치(성분 셋), 팔의 회전,
        // 그리고 SpringStrength. UE는 에셋을 열 때마다 마지막 것을 옛 Stiffness에서 다시 구하지만
        // 프로필의 것은 그대로 둔다.
        CHECK(crouch->overrides.Size() == 5 && !crouch->isActiveByDefault);
        // 원본의 pose는 프로필이 정한 것을 pose op이 다시 덮는다.
        CHECK(!crouch->changesSourcePose && crouch->changesTargetPose &&
              crouch->targetPose == name("Default Pose"));
        CHECK(stiff->isActiveByDefault && stiff->changesTargetPose &&
              stiff->targetPose == name("Lean"));
        CHECK(armed->isActiveByDefault && aim->parent == name("Armed"));
        CHECK(aim->changesTargetPose && aim->targetPose == name("Lean"));
        const Name none;
        CHECK(HasLine(*crouch, name("Pelvis"), none, "settings.globalOffset.z", "-20", none, none));
        CHECK(HasLine(*crouch, name("FK"), name("LeftArm"), "rotationAlpha", "0.5", none, none));
        CHECK(HasLine(*crouch, name("Plant"), none, "settings.springStrength", "3", none, none));
        // Stiff의 FK 설정에는 등뼈의 줄만 있어 나머지 다섯 사슬은 멈춘다.
        CHECK(stiff->overrides.Size() == 6 &&
              HasLine(*stiff, name("FK"), name("Spine"), "rotationMode", "MatchChain", none, none));
        usize stopped = 0;
        for (const RetargetOverride& line : stiff->overrides) {
            stopped += line.field.View() == "isEnabled" && line.value.View() == "false" ? 1u : 0u;
        }

        CHECK(stopped == 5);
        CHECK(HasLine(*armed, name("Pelvis"), none, "settings.rotationAlpha", "0.25", none,
                      name("Armor")));
        CHECK(HasLine(*armed, name("Pelvis"), none, "settings.globalOffset.y", "2", none, none));
        CHECK(
            HasLine(*armed, name("Pelvis"), none, "settings.globalOffset", "", none, name("Lift")));
        CHECK(HasLine(*armed, name("Pelvis"), none, "settings.localRotationOffset", "", none,
                      name("Twist")));
        CHECK(HasLine(*armed, name("FK"), name("LeftArm"), "rotationAlpha", "0.5", name("ArmCurve"),
                      none));
        CHECK(HasLine(*armed, name("Root"), none, "isEnabled", "false", none, none));
        CHECK(aim->overrides.Size() == 1 &&
              HasLine(*aim, name("FK"), name("LeftArm"), "rotationMode", "CopyLocal", none, none));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 실제 뼈대에 연결해도 쉬는 step과 솔버가 없다. 프로필을 켜도 같다.
TEST(UnrealExchangeRetargetGoldenImport_BindsEverything) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-golden-bind");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        REQUIRE(ExchangeRetargetGoldenProject::Import(scene, tool));
        ExchangeRetargetGoldenProject project(allocator, scene, tool);
        REQUIRE(project.Open());
        for (const bool usesDefaultProfiles : {false, true}) {
            const auto binding = project.Bind({.usesDefaultProfiles = usesDefaultProfiles});
            REQUIRE(binding);
            // 무기 op은 양손을 보는데 오른손에는 목표가 없다. 그 손만 쉰다.
            REQUIRE(binding->Issues().Size() == 1);
            CHECK(binding->Issues()[0].kind == RetargetBindIssue::Kind::HandWithoutGoal);
            CHECK(binding->Steps().Size() == binding->Template().steps.Size());
            REQUIRE(binding->IkRigs().Size() == 1);
            CHECK(binding->IkRigs()[0]->Issues().IsEmpty());
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_retarget_golden_import_tests_file
