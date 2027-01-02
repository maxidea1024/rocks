#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"
#include "CompositionRetargetScene.h"

#include <AssetDatabase/Tests/EditorPackageSetTestSupport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Tests/ClipTestSupport.h>
#include <Animation/Tests/EventSettingsTestSupport.h>
#include <AssetDatabase/ImportRecord.h>
#include <Base/InitializerList.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Object/ValueSame.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 컴포지션을 옮기는 시험이다(Docs/Design/PoseRetarget 6.4절). 실패와 취소는
// ClipRetargetCompositionRunTests.cpp에 있다.
namespace rocks::test {
namespace clip_retarget_composition_tests_file {

using namespace clip_retarget_test;

constexpr StringView AttackDwarf = "/Game/Anims/Attack_Dwarf";
constexpr StringView DwarfSkeleton = "/Game/Bodies/DwarfSkeleton";

// 두 컴포지션의 칸을 하나씩 견준다.
struct FieldComparer {
    template <class T>
    void Field(StringView name, const T& value) noexcept {
        // parent와 substitutions는 파생 컴포지션의 시험이 본다.
        if (name == "assetId_" || name == "skeleton" || name == "clips" || name == "parent" ||
            name == "substitutions") {
            return;
        }

        const auto offset =
            reinterpret_cast<const uint8*>(&value) - reinterpret_cast<const uint8*>(&source);
        const T& other =
            *reinterpret_cast<const T*>(reinterpret_cast<const uint8*>(&made) + offset);
        ++compared;
        if constexpr (IsSameV<T, Array<ClipCurve>>) {
            REQUIRE(value.Size() == other.Size());
            for (usize index = 0; index < value.Size(); ++index) {
                CHECK(clip_test::SameCurve(value[index], other[index]));
            }
        } else if constexpr (IsSameV<T, Array<ClipEvent>>) {
            CHECK(clip_test::SameEvents(value.View(), other.View()));
        } else if constexpr (IsSameV<T, AnimationCompositionBlend>) {
            CHECK(value.time == other.time && value.easing == other.easing);
            CHECK(value.mode == other.mode && value.boneProfile == other.boneProfile);
            CHECK(value.customCurve.Handle().IsNull() && other.customCurve.Handle().IsNull());
        } else {
            const bool isSame = detail::SameValue(value, other);
            if (!isSame) {
                printf("  %.*s differs\n", static_cast<int>(name.ByteCount()), name.Data());
            }

            CHECK(isSame);
        }
    }

    const AnimationComposition& source;
    const AnimationComposition& made;
    uint32 compared = 0;
};

// 모든 설정을 기본값이 아닌 것으로 채운다.
void FillSettings(ClipRetargetBatchScene& scene, AnimationComposition& composition) noexcept {
    const auto name = [&](StringView text) noexcept { return scene.assets.Intern(text); };
    ClipEvent event;
    event.time = 0.05f;
    event.duration = 0.02f;
    event.track = 1;
    event.name = name("Combo");
    event.type = name("Window");
    event.immediate = true;
    event.triggerChance = 0.5f;
    scene.ready =
        scene.ready && event_settings_test::RegisterSettings(scene.assets.env.modules) &&
        event_settings_test::AddAim(scene.assets.env.types, scene.Memory(), event, name("Door"));
    ClipCurve curve(scene.Memory());
    curve.name = name("smile");
    scene.ready = scene.ready && curve.curve.TryAddKey(0.0f, 0.25f).IsOk() &&
                  curve.curve.TryAddKey(0.1f, 0.5f).IsOk();
    AnimationCompositionSection section;
    section.name = name("Loop");
    section.startTime = 0.1f;
    section.nextSection = section.name;
    section.linkMethod = AnimationLinkMethod::Relative;
    section.linkSlot = name("DefaultSlot");
    composition.sections[0].nextSection = section.name;
    composition.slotTracks[0].segments[1].playRate = 0.5f;
    composition.slotTracks[0].segments[1].loopCount = 2;
    composition.blendIn.time = 0.125f;
    composition.blendIn.easing = BlendEasing::Linear;
    composition.blendOut.time = 0.5f;
    composition.blendOut.mode = CompositionBlendMode::Inertial;
    composition.blendOutTriggerTime = 0.0625f;
    composition.autoBlendOut = false;
    composition.rateScale = 1.5f;
    composition.timeStretchCurve = curve.name;
    composition.syncGroup = name("Locomotion");
    composition.syncSlot = section.linkSlot;
    scene.ready = scene.ready && composition.eventTracks.TryPushBack(name("First")).IsOk() &&
                  composition.eventTracks.TryPushBack(name("Second")).IsOk() &&
                  composition.events.TryPushBack(Move(event)).IsOk() &&
                  composition.sections.TryPushBack(section).IsOk() &&
                  composition.curves.TryPushBack(Move(curve)).IsOk();
}

ClipRetargetIssue PlanIssue(ClipRetargetProject& project, const ClipRetargetRequest& request,
                            AssetId source) noexcept {
    ClipRetargetPlan plan(project.scene.Memory());
    CHECK(PlanClipRetarget(*project.service, request, project.scene.Memory(), plan));
    const ClipRetargetItem* const item = FindItem(plan, source);
    CHECK(item != nullptr);
    return item != nullptr ? item->issue : ClipRetargetIssue::NotFound;
}

// slot이 있는 그룹의 이름이다. 없으면 비어 있다.
Name GroupOf(ClipRetargetProject& project, StringView slot) noexcept {
    const Skeleton& skeleton = *project.Asset<Skeleton>(DwarfSkeleton);
    const NamePool& names = project.scene.assets.body.names;
    const auto group = FindAnimationSlotGroup(skeleton, names, project.scene.assets.Intern(slot));
    return group ? skeleton.slotGroups[group.Value()].name : Name{};
}

} // namespace clip_retarget_composition_tests_file

// 새 컴포지션은 뼈대와 클립만 새 것을 가리키고 나머지는 원본과 같다. 필드가 늘어도 여기서 견준다.
TEST(ClipRetargetComposition_ChangesOnlyTheReferences) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-fields");
    AnimationComposition* const source = AddAttack(scene);
    REQUIRE(scene.ready);
    FillSettings(scene, *source);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId assets[] = {scene.Id("Attack")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 3);
    const ClipRetargetItem& planned = plan.items[2];
    CHECK(planned.kind == ClipRetargetKind::Composition && !planned.isAdded);
    CHECK(planned.source == assets[0] && planned.targetPath.View() == AttackDwarf);
    REQUIRE(planned.clips.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const ClipRetargetItem& clip = plan.items[index];
        CHECK(clip.kind == ClipRetargetKind::Clip && clip.isAdded);
        CHECK(clip.source == planned.clips[index]);
    }

    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    for (const ClipRetargetItem& item : plan.items) {
        CHECK(item.state == ClipRetargetState::Written);
        CHECK(item.target == project.IdOf(item.targetPath.View()) && !item.target.IsNull());
    }

    CHECK(plan.items[2].compositionIssues.IsEmpty());
    CHECK(project.AssetCount() == scene.entries.Size() + 3);
    project.Reopen();
    const auto* const made = project.Asset<AnimationComposition>(AttackDwarf);
    REQUIRE(project.ready && made != nullptr);
    CHECK(made->skeleton.Handle() == project.Open(DwarfSkeleton));
    REQUIRE(made->clips.Size() == 2);
    CHECK(made->clips[0] == project.Open("/Game/Anims/Walk_Dwarf"));
    CHECK(made->clips[1] == project.Open("/Game/Anims/Idle_Dwarf"));
    FieldComparer comparer{*source, *made};
    GeneratedType<AnimationComposition>::VisitFields(*source, comparer);
    CHECK(comparer.compared != 0);
    REQUIRE(made->events.Size() == 1);
    CHECK(event_settings_test::HasAim(made->events[0].settings, scene.assets.Intern("Door")));

    // 원본은 그대로다.
    const auto* const kept = project.Asset<AnimationComposition>("/Game/Anims/Attack");
    REQUIRE(kept != nullptr);
    CHECK(kept->skeleton.Handle() == project.Open("/Game/Bodies/HumanSkeleton"));
    CHECK(kept->clips[0] == project.Open("/Game/Anims/Walk"));
}

// 파생 컴포지션은 부모와 합친 독립 컴포지션이 된다. 바뀐 클립만 옮기고 원본은 그대로다.
TEST(ClipRetargetComposition_MakesAChildIndependent) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-child");
    AnimationComposition* const parent = AddAttack(scene);
    (void)scene.AddClip("Run", 7);
    AnimationComposition* const child = AddChild(scene, "Attack_Child", "Attack", "Walk", "Run");
    REQUIRE(scene.ready && child != nullptr);
    AddTrack(scene, *parent, "Arm");
    AddSlot(scene, scene.SkeletonOf(RetargetSide::Source), "DefaultGroup", "Arm");
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId assets[] = {scene.Id("Attack_Child")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 3 && plan.newSlots.Size() == 1);
    CHECK(FindItem(plan, scene.Id("Run")) != nullptr &&
          FindItem(plan, scene.Id("Idle")) != nullptr);
    CHECK(FindItem(plan, scene.Id("Walk")) == nullptr);
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    const ClipRetargetItem& item = *FindItem(plan, assets[0]);
    CHECK(item.state == ClipRetargetState::Written && item.source == assets[0] &&
          item.compositionIssues.IsEmpty());
    CHECK(project.AssetCount() == scene.entries.Size() + 3);
    Array<AssetId> open(scene.Memory());
    REQUIRE(project.service->Packages().CollectOpen(open));
    CHECK(open.IsEmpty());

    project.Reopen();
    const auto* const made = project.Asset<AnimationComposition>("/Game/Anims/Attack_Child_Dwarf");
    REQUIRE(project.ready && made != nullptr);
    CHECK(made->parent.Handle().IsNull() && made->substitutions.IsEmpty());
    CHECK(made->skeleton.Handle() == project.Open(DwarfSkeleton));
    REQUIRE(made->clips.Size() == 2 && made->slotTracks.Size() == 2);
    CHECK(made->clips[0] == project.Open("/Game/Anims/Run_Dwarf"));
    CHECK(made->clips[1] == project.Open("/Game/Anims/Idle_Dwarf"));
    CHECK(made->sections.Size() == parent->sections.Size());
    const auto* const kept = project.Asset<AnimationComposition>("/Game/Anims/Attack_Child");
    REQUIRE(kept != nullptr);
    CHECK(kept->parent.Handle() == project.Open("/Game/Anims/Attack") &&
          kept->substitutions.Size() == 1 && kept->clips.IsEmpty());
}

// 부모를 쓸 수 없거나 쓸 수 없는 바꾸기가 있는 파생 컴포지션은 옮기지 않는다.
TEST(ClipRetargetComposition_RefusesABrokenChild) {
    using namespace clip_retarget_composition_tests_file;
    for (const bool hasBadParent : {false, true}) {
        ClipRetargetBatchScene scene("clip-composition-broken-child");
        (void)AddAttack(scene);
        AnimationClip* const run = scene.AddClip("Run", 7);
        (void)AddChild(scene, "Attack_Child", "Attack", "Walk", "Run");
        REQUIRE(scene.ready);
        if (hasBadParent) {
            scene.SetSkeleton("Attack", scene.Find("DwarfSkeleton").asset);
        } else {
            run->rateScale = 0.0f;
        }

        scene.Write();
        REQUIRE(scene.ready);
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        const AssetId child = scene.Id("Attack_Child");
        const AssetId assets[] = {child};
        CHECK(PlanIssue(project, scene.Request(assets), child) ==
              (hasBadParent ? ClipRetargetIssue::Unreadable : ClipRetargetIssue::DependencyFailed));
    }
}

// 여러 컴포지션이 쓰는 클립은 한 번만 옮긴다. 그 기준 클립도 따라온다. 작업 스레드가 있어도 같다.
TEST(ClipRetargetComposition_SharesTheClips) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-share");
    (void)AddAttack(scene);
    (void)scene.AddClip("Base", 2);
    scene.SetBase("Idle", "Base");
    const StringView walk[] = {"Walk"};
    (void)scene.AddComposition("Combo", walk);
    (void)scene.AddComposition("Pose", {});
    scene.Write();
    REQUIRE(scene.ready);
    // Walk는 직접 고르기도 했다.
    const AssetId assets[] = {scene.Id("Combo"), scene.Id("Pose"), scene.Id("Attack"),
                              scene.Id("Walk")};
    for (const uint32 workers : {0u, 3u}) {
        ClipRetargetProject project(scene);
        REQUIRE(project.ready && project.StartWorkers(workers));
        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan));
        REQUIRE(plan.items.Size() == 6);
        // 클립이 먼저고, 컴포지션은 고른 차례다.
        CHECK(plan.items[0].source == scene.Id("Walk") && !plan.items[0].isAdded);
        CHECK(plan.items[1].source == scene.Id("Base") && plan.items[1].isAdded);
        CHECK(plan.items[2].source == scene.Id("Idle") && plan.items[2].isAdded);
        CHECK(plan.items[3].source == scene.Id("Combo"));
        CHECK(plan.items[4].source == scene.Id("Pose"));
        CHECK(plan.items[5].source == scene.Id("Attack"));
        REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
        for (const ClipRetargetItem& item : plan.items) {
            CHECK(item.state == ClipRetargetState::Written);
        }

        CHECK(project.AssetCount() == scene.entries.Size() + 6);
        project.Reopen();
        const auto* const attack = project.Asset<AnimationComposition>(AttackDwarf);
        const auto* const combo = project.Asset<AnimationComposition>("/Game/Anims/Combo_Dwarf");
        const auto* const pose = project.Asset<AnimationComposition>("/Game/Anims/Pose_Dwarf");
        REQUIRE(attack != nullptr && combo != nullptr && pose != nullptr);
        CHECK(combo->clips.Size() == 1 && combo->clips[0] == attack->clips[0]);
        CHECK(pose->clips.Size() == 0);
        const auto* const idle = project.Asset<AnimationClip>("/Game/Anims/Idle_Dwarf");
        REQUIRE(idle != nullptr);
        CHECK(idle->additive.basePoseClip.Handle() == project.Open("/Game/Anims/Base_Dwarf"));
    }
}

// 대상 뼈대에 없는 슬롯은 원본 뼈대의 그룹에 더한다. 다른 그룹에 있는 것은 그대로 쓰고 알린다.
TEST(ClipRetargetComposition_AddsTheMissingSlots) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-slots");
    AnimationComposition* const source = AddAttack(scene);
    REQUIRE(scene.ready);
    for (const StringView slot : {"Arm", "Leg", "Head", "Ghost"}) {
        AddTrack(scene, *source, slot);
    }

    Skeleton& human = scene.SkeletonOf(RetargetSide::Source);
    Skeleton& dwarf = scene.SkeletonOf(RetargetSide::Target);
    AddSlot(scene, human, "DefaultGroup", "Arm");
    AddSlot(scene, human, "Lower", "Leg");
    AddSlot(scene, human, "DefaultGroup", "Head");
    AddSlot(scene, dwarf, "Lower", "Tail");
    AddSlot(scene, dwarf, "Face", "Head");
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId assets[] = {scene.Id("Attack")};
    const ClipRetargetRequest request = scene.Request(assets);
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    REQUIRE(plan.newSlots.Size() == 2);
    CHECK(plan.newSlots[0].slot == scene.assets.Intern("Arm"));
    CHECK(plan.newSlots[0].group == scene.assets.Intern("DefaultGroup"));
    CHECK(plan.newSlots[1].slot == scene.assets.Intern("Leg"));
    CHECK(plan.newSlots[1].group == scene.assets.Intern("Lower"));
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(plan.newSlots.IsEmpty());
    const ClipRetargetItem& item = *FindItem(plan, assets[0]);
    CHECK(item.state == ClipRetargetState::Written);
    uint32 groups = 0;
    uint32 unknowns = 0;
    for (const AnimationCompositionDiagnostic& found : item.compositionIssues) {
        groups += found.issue == AnimationCompositionIssue::SlotGroup ? 1 : 0;
        unknowns += found.issue == AnimationCompositionIssue::UnknownSlot ? 1 : 0;
    }

    // Leg와 Head는 첫 트랙과 그룹이 다르고, Ghost는 어느 뼈대에도 없다.
    CHECK(groups == 2 && unknowns == 1);
    CHECK(item.compositionIssues.Size() == groups + unknowns);
    project.Reopen();
    REQUIRE(project.ready && project.Asset<Skeleton>(DwarfSkeleton) != nullptr);
    CHECK(GroupOf(project, "Arm") == scene.assets.Intern("DefaultGroup"));
    CHECK(GroupOf(project, "Leg") == scene.assets.Intern("Lower"));
    CHECK(GroupOf(project, "Tail") == scene.assets.Intern("Lower"));
    CHECK(GroupOf(project, "Head") == scene.assets.Intern("Face"));
    CHECK(GroupOf(project, "Ghost").IsNone());
    CHECK(project.Asset<Skeleton>(DwarfSkeleton)->slotGroups.Size() == 3);

    // 다시 하면 더할 것이 없다.
    ClipRetargetRequest again = request;
    again.overwrites = true;
    REQUIRE(project.service->Packages().CloseOpened({}));
    REQUIRE(PlanClipRetarget(*project.service, again, scene.Memory(), plan));
    CHECK(plan.newSlots.IsEmpty());
}

// 슬롯을 더해야 하는데 뼈대를 저장할 수 없으면 계획이 실패한다. 더할 것이 없으면 뼈대를 보지
// 않는다.
TEST(ClipRetargetComposition_NeedsAWritableSkeletonForTheSlots) {
    using namespace clip_retarget_composition_tests_file;
    for (const bool needsSlot : {false, true}) {
        ClipRetargetBatchScene scene("clip-composition-readonly");
        AnimationComposition* const source = AddAttack(scene);
        REQUIRE(scene.ready);
        if (needsSlot) {
            AddTrack(scene, *source, "Arm");
        }

        AddSlot(scene, scene.SkeletonOf(RetargetSide::Source), "DefaultGroup", "Arm");
        scene.Write();
        REQUIRE(scene.ready);
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(scene.Memory());
        const AssetId assets[] = {scene.Id("Attack")};
        project.files.faults.readOnlyPath = "Content/Bodies/DwarfSkeleton.rasset";
        CHECK(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan)
                  .IsOk() != needsSlot);
        project.files.faults.readOnlyPath = nullptr;
        REQUIRE(!project.Open(DwarfSkeleton).IsNull());
        REQUIRE(project.service->Packages().MarkDirty(scene.Id("DwarfSkeleton")));
        const auto planned =
            PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan);
        CHECK(planned.IsOk() != needsSlot);
        CHECK(planned || planned.Error() == ErrorCode::Busy);
    }
}

// 앞서 옮긴 클립이 있으면 그것을 쓴다. 고친 것을 덮어쓰지 않는다.
TEST(ClipRetargetComposition_UsesTheClipsThatAreAlreadyThere) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-reuse");
    (void)AddAttack(scene);
    AnimationClip* const old = scene.AddClip("Walk_Dwarf", 2);
    REQUIRE(scene.ready);
    old->rateScale = OldRate;
    scene.SetSkeleton("Walk_Dwarf", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId assets[] = {scene.Id("Attack")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan));
    CHECK(FindItem(plan, scene.Id("Walk"))->state == ClipRetargetState::Reused);
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    const ClipRetargetItem& item = *FindItem(plan, assets[0]);
    CHECK(item.state == ClipRetargetState::Written);
    // 그대로 쓴 클립이 원본보다 짧아 원본의 구간이 넘친다.
    REQUIRE(item.compositionIssues.Size() == 1);
    CHECK(item.compositionIssues[0].issue == AnimationCompositionIssue::SegmentRange);
    CHECK(project.AssetCount() == scene.entries.Size() + 2);
    project.Reopen();
    const auto* const made = project.Asset<AnimationComposition>(AttackDwarf);
    REQUIRE(made != nullptr);
    CHECK(made->clips[0] == project.Open("/Game/Anims/Walk_Dwarf"));
    CHECK(project.Asset<AnimationClip>("/Game/Anims/Walk_Dwarf")->rateScale == OldRate);
}

// 클립 하나라도 만들 수 없으면 컴포지션도 만들지 않는다. 그것만 쓰던 클립도 옮기지 않는다.
TEST(ClipRetargetComposition_NeedsEveryClip) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-broken");
    (void)AddAttack(scene);
    (void)scene.AddClip("Foreign", 2);
    (void)scene.AddClip("Lost", 2);
    scene.SetSkeleton("Foreign", scene.Find("DwarfSkeleton").asset);
    const StringView foreign[] = {"Idle", "Foreign"};
    const StringView lost[] = {"Idle", "Lost"};
    const StringView walk[] = {"Walk"};
    (void)scene.AddComposition("UsesForeign", foreign);
    (void)scene.AddComposition("UsesLost", lost);
    (void)scene.AddComposition("OnDwarf", walk);
    scene.SetSkeleton("OnDwarf", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    project.files.Remove("Content/Anims/Lost.rasset");
    project.Reopen();
    REQUIRE(project.ready);
    const AssetId assets[] = {scene.Id("UsesForeign"), scene.Id("UsesLost"), scene.Id("OnDwarf")};
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan));
    CHECK(FindItem(plan, scene.Id("Foreign"))->issue == ClipRetargetIssue::OtherSkeleton);
    CHECK(FindItem(plan, scene.Id("UsesForeign"))->issue == ClipRetargetIssue::DependencyFailed);
    const ClipRetargetItem& lostUser = *FindItem(plan, scene.Id("UsesLost"));
    CHECK(lostUser.issue == ClipRetargetIssue::DependencyFailed);
    CHECK(lostUser.diagnostic.code == AssetDiagnosticCode::MissingDependency);
    CHECK(lostUser.diagnostic.related == scene.Id("Lost"));
    CHECK(FindItem(plan, scene.Id("OnDwarf"))->issue == ClipRetargetIssue::OtherSkeleton);
    CHECK(FindItem(plan, scene.Id("Idle")) == nullptr && plan.items.Size() == 4);
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(project.AssetCount() == scene.entries.Size() - 1);
}

// 덮어쓴 컴포지션은 AssetId가 그대로라 그것을 쓰던 것을 고칠 일이 없다.
TEST(ClipRetargetComposition_OverwritesTheFile) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-overwrite");
    (void)AddAttack(scene);
    AddOldAttack(scene);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId assets[] = {scene.Id("Attack")};
    ClipRetargetRequest request = scene.Request(assets);
    CHECK(PlanIssue(project, request, assets[0]) == ClipRetargetIssue::AlreadyExists);
    request.overwrites = true;
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    const ClipRetargetItem& item = *FindItem(plan, assets[0]);
    CHECK(item.issue == ClipRetargetIssue::None && item.overwrites);
    CHECK(item.target == scene.Id("Attack_Dwarf"));
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(item.state == ClipRetargetState::Written);
    CHECK(item.target == scene.Id("Attack_Dwarf"));
    CHECK(project.AssetCount() == scene.entries.Size() + 2);
    project.Reopen();
    const auto* const made = project.Asset<AnimationComposition>(AttackDwarf);
    REQUIRE(made != nullptr);
    CHECK(made->rateScale == 1.0f && made->clips.Size() == 2);
}

// 교체할 수 없는 대상마다 까닭을 알린다.
TEST(ClipRetargetComposition_RejectsTheTargetsThatCannotBeReplaced) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-target");
    (void)AddAttack(scene);
    AddOldAttack(scene);
    const StringView walk[] = {"Walk"};
    (void)scene.AddComposition("OnHuman", walk);
    (void)scene.AddComposition("OnHuman_Dwarf", walk);
    (void)scene.AddComposition("Mixed", walk);
    (void)scene.AddClip("Mixed_Dwarf", 2);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId assets[] = {scene.Id("Attack"), scene.Id("OnHuman"), scene.Id("Mixed")};
    ClipRetargetRequest request = scene.Request(assets);
    request.overwrites = true;
    CHECK(PlanIssue(project, request, scene.Id("Attack")) == ClipRetargetIssue::None);
    CHECK(PlanIssue(project, request, scene.Id("OnHuman")) == ClipRetargetIssue::TargetSkeleton);
    CHECK(PlanIssue(project, request, scene.Id("Mixed")) == ClipRetargetIssue::PathTaken);

    project.files.faults.readOnlyPath = "Content/Anims/Attack_Dwarf.rasset";
    CHECK(PlanIssue(project, request, scene.Id("Attack")) == ClipRetargetIssue::NotWritable);
    project.files.faults.readOnlyPath = nullptr;

    // 열려 있으면 파일만 바뀌고 메모리의 것이 옛 내용으로 남는다.
    REQUIRE(!project.Open(AttackDwarf).IsNull());
    CHECK(PlanIssue(project, request, scene.Id("Attack")) == ClipRetargetIssue::TargetOpen);
    CHECK(ClipRetargetIssueName(ClipRetargetIssue::TargetOpen) == StringView("TargetOpen"));
    REQUIRE(project.service->Packages().MarkDirty(scene.Id("Attack_Dwarf")));
    CHECK(PlanIssue(project, request, scene.Id("Attack")) == ClipRetargetIssue::UnsavedEdits);
}

// 임포트한 컴포지션을 옮기면 기록이 없는 에셋이 된다. 임포트한 것은 덮어쓰지 않는다.
TEST(ClipRetargetComposition_LeavesTheImportRecordBehind) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-record");
    (void)AddAttack(scene);
    AddOldAttack(scene);
    scene.Write();
    REQUIRE(scene.ready);
    const auto putRecord = [&](StringView name) noexcept {
        const AssetId id = scene.Id(name);
        const ImportSourceInput sources[] = {{"source", "Raw", "Attack.json", ContentHash{}, 1}};
        const ImportOutputInput outputs[] = {
            {"composition", id, GeneratedType<AnimationComposition>::Id()}};
        ImportRecordInput input;
        input.owner = id;
        input.importerId = Guid{0x434f4d50, 1};
        input.importerName = "CompositionImporter";
        input.importerVersion = 1;
        input.sources = sources;
        input.outputs = outputs;
        auto record = WriteImportRecord(scene.Memory(), id, input);
        REQUIRE(record);
        PackageWriteOptions options = asset_test::EditorOptions();
        options.importRecord = record.Value().View();
        ClipRetargetBatchScene::Entry& entry = scene.Find(name);
        entry.bytes =
            asset_test::Write(scene.Memory(), scene.assets.registry, entry.package, options);
        REQUIRE(!entry.bytes.IsEmpty());
    };
    putRecord("Attack");
    const AssetId assets[] = {scene.Id("Attack")};
    ClipRetargetRequest request = scene.Request(assets);
    for (const bool overwrites : {false, true}) {
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        request.overwrites = overwrites;
        request.suffix = overwrites ? "_Dwarf" : "_New";
        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
        const ClipRetargetItem& item = *FindItem(plan, assets[0]);
        REQUIRE(item.state == ClipRetargetState::Written);
        auto made = project.service->Index().FindById(item.target);
        auto source = project.service->Index().FindById(assets[0]);
        REQUIRE(made && source);
        CHECK(!made.Value()->importRecord.present && source.Value()->importRecord.present);
    }

    putRecord("Attack_Dwarf");
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    CHECK(PlanIssue(project, request, assets[0]) == ClipRetargetIssue::Imported);
}

// 바꿀 컴포지션이 가리키던 클립이 없어졌어도 덮어쓴다. 그 내용은 버린다.
TEST(ClipRetargetComposition_ReplacesABrokenOne) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-broken-target");
    (void)AddAttack(scene);
    (void)scene.AddClip("Gone", 2);
    const StringView gone[] = {"Gone"};
    (void)scene.AddComposition("Attack_Dwarf", gone);
    REQUIRE(scene.ready);
    scene.SetSkeleton("Attack_Dwarf", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    project.files.Remove("Content/Anims/Gone.rasset");
    project.Reopen();
    REQUIRE(project.ready);
    const AssetId assets[] = {scene.Id("Attack")};
    ClipRetargetRequest request = scene.Request(assets);
    request.overwrites = true;
    project.files.faults.readOnlyPath = "Content/Anims/Attack_Dwarf.rasset";
    CHECK(PlanIssue(project, request, assets[0]) == ClipRetargetIssue::NotWritable);
    project.files.faults.readOnlyPath = nullptr;
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(FindItem(plan, assets[0])->state == ClipRetargetState::Written);
    project.Reopen();
    const auto* const made = project.Asset<AnimationComposition>(AttackDwarf);
    REQUIRE(made != nullptr);
    CHECK(made->clips.Size() == 2);
}

// 복제할 수 없는 원본은 계획할 때 안다. 열지 못한 것도 컴포지션인 것은 안다.
TEST(ClipRetargetComposition_KnowsTheSourcesThatCannotBeCopied) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-newer");
    AnimationComposition* const attack = AddAttack(scene);
    const StringView walk[] = {"Walk"};
    (void)scene.AddComposition("Cut", walk);
    REQUIRE(scene.ready);
    AddTrack(scene, *attack, "Arm");
    AddSlot(scene, scene.SkeletonOf(RetargetSide::Source), "DefaultGroup", "Arm");
    scene.Write();
    REQUIRE(scene.ready);
    PackageWriteOptions newer = asset_test::EditorOptions();
    newer.customVersions = editor_set_test::UnknownCustomVersions;
    ClipRetargetBatchScene::Entry& entry = scene.Find("Attack");
    entry.bytes = asset_test::Write(scene.Memory(), scene.assets.registry, entry.package, newer);
    REQUIRE(!entry.bytes.IsEmpty());
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    // 색인한 뒤에 파일이 잘렸다.
    const ClipRetargetBatchScene::Entry& cut = scene.Find("Cut");
    project.files.Remove(cut.file.View());
    REQUIRE(project.files.AddFile(cut.file.View(), cut.bytes.View().Left(cut.bytes.Size() / 2)));
    const AssetId assets[] = {scene.Id("Attack"), scene.Id("Cut")};
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(assets), scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 2 && plan.newSlots.IsEmpty());
    for (const ClipRetargetItem& item : plan.items) {
        CHECK(item.issue == ClipRetargetIssue::Unreadable);
        CHECK(item.kind == ClipRetargetKind::Composition);
    }

    CHECK(plan.items[0].diagnostic.code == AssetDiagnosticCode::NewerVersion);
}

// 만들지 않을 줄은 자리를 다투지 않는다. 따라온 클립은 있는 것을 그대로 쓴다.
TEST(ClipRetargetComposition_ReusesNextToARejectedClip) {
    using namespace clip_retarget_composition_tests_file;
    ClipRetargetBatchScene scene("clip-composition-same-target");
    const StringView walk[] = {"Walk"};
    (void)scene.AddClip("Walk", 4);
    (void)scene.AddClip("Walkx", 4);
    (void)scene.AddClip("Walk_Dwarf", 4);
    (void)scene.AddComposition("Combo", walk);
    REQUIRE(scene.ready);
    scene.SetSkeleton("Walk_Dwarf", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    // 앞서 만든 클립을 함께 골라도 같다.
    const AssetId assets[] = {scene.Id("Combo"), scene.Id("Walkx"), scene.Id("Walk_Dwarf")};
    ClipRetargetRequest request = scene.Request(assets);
    request.replaceFrom = "x";
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    CHECK(FindItem(plan, scene.Id("Walk"))->state == ClipRetargetState::Reused);
    CHECK(FindItem(plan, scene.Id("Walk"))->issue == ClipRetargetIssue::None);
    CHECK(FindItem(plan, scene.Id("Walkx"))->issue == ClipRetargetIssue::AlreadyExists);
    CHECK(FindItem(plan, scene.Id("Combo"))->issue == ClipRetargetIssue::None);
}

} // namespace rocks::test
