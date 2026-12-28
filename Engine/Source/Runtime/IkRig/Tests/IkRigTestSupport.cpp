#include "IkRigTestSupport.h"

#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRigModule.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <IkRigTestFixtures/IkRigTestFixtures.module.generated.h>
#include <Object/ConstructionContext.h>
#include <string.h>

namespace rocks::ik_test {

RigScene::RigScene(PackageKind kind) noexcept
    : random(7), body(random), env(&body.names), registry(*env.source),
      access(registry.OwnerAccess()) {
    if (!env.Ready() || !RegisterIkRigTypes(env.modules) ||
        !generated::IkRigTestFixtures::RegisterModuleTypes(env.modules) || !body.Finish()) {
        return;
    }

    ConstructionContext transaction(registry, access);
    auto made = NewPackage(transaction, asset_test::FixedId(RigNumber), kind);
    if (!made) {
        return;
    }

    auto asset = NewRepresentativeAsset(transaction, made.Value(), GeneratedType<IkRig>::Id());
    if (!asset) {
        return;
    }

    auto root = transaction.Commit();
    if (!root) {
        return;
    }

    package = Move(root.Value());
    rig = asset.Value();
    ready = asset_test::Pointer<IkRig>(registry, rig) != nullptr;
}

void RigScene::AddGoal(StringView name, StringView bone) noexcept {
    IkRigGoal goal;
    goal.name = Intern(name);
    goal.bone = Intern(bone);
    ready = ready && Rig().goals.TryPushBack(goal).IsOk();
}

void RigScene::AddSolverHandle(ObjectHandle handle) noexcept {
    ready = ready && asset_test::WithBorrow<IkRig>(registry, rig, [&](IkRig& data) noexcept {
                return registry.AddReference(access, rig, data.solvers, handle).IsOk();
            });
}

void RigScene::FillTwoLimbs() noexcept {
    AddGoal("hand", "RightHand");
    AddGoal("foot", "LeftFoot");
    auto* arm = AddSolver<LimbIkSolverDefinition>();
    auto* leg = AddSolver<LimbIkSolverDefinition>();
    if (arm == nullptr || leg == nullptr) {
        ready = false;
        return;
    }

    arm->settings.startBone = Intern("RightUpperArm");
    arm->settings.endBone = Intern("RightHand");
    arm->settings.goal = Intern("hand");
    leg->settings.startBone = Intern("LeftThigh");
    leg->settings.endBone = Intern("LeftFoot");
    leg->settings.goal = Intern("foot");
}

Array<IkRigIssue> RigScene::Issues() noexcept {
    Array<IkRigIssue> issues(env.allocator);
    ready = ready && ValidateIkRig(registry, access, rig, issues).IsOk();
    return issues;
}

SharedPtr<const IkRigTemplate> RigScene::Build() noexcept {
    auto made = BuildIkRigTemplate(registry, access, rig, env.allocator);
    return made ? Move(made.Value()) : SharedPtr<const IkRigTemplate>();
}

IkHierarchyInput RigScene::InputOf(const TestRig& source) noexcept {
    IkHierarchyInput input;
    input.names = source.boneNames.View();
    input.parents = source.parents.View();
    input.referenceLocal = source.local.View();
    input.rawBoneCount = source.rawBoneCount;
    return input;
}

SharedPtr<const IkRigBinding> RigScene::BindTo(const SharedPtr<const IkRigTemplate>& made,
                                               const TestRig& source) noexcept {
    auto bound = BindIkRig(made, InputOf(source), env.allocator);
    return bound ? Move(bound.Value()) : SharedPtr<const IkRigBinding>();
}

RigWarnings::RigWarnings() noexcept : logs_(allocator_, Config()), installed_(Started()) {
}

LogSystem& RigWarnings::Started() noexcept {
    {
        // 앞 시험이 남긴 기록을 버린다.
        LogSystem reset(allocator_, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope drained(reset);
    }

    ready = logs_.Start().IsOk() && logs_.AddSink(sink_).IsOk();
    return logs_;
}

LogSystemConfig RigWarnings::Config() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Warning;
    return config;
}

Result<void> RigWarnings::Sink::Write(const LogEvent& event) noexcept {
    if (count < MaxRecords) {
        const usize bytes =
            event.message.ByteCount() < TextBytes - 1 ? event.message.ByteCount() : TextBytes - 1;
        memcpy(messages[count], event.message.Data(), bytes);
        messages[count][bytes] = 0;
        ++count;
    }

    return Result<void>::Success();
}

uint32 RigWarnings::Count() noexcept {
    return CountWith("");
}

uint32 RigWarnings::CountWith(StringView text) noexcept {
    (void)logs_.Pump();
    uint32 matches = 0;
    for (uint32 index = 0; index < sink_.count; ++index) {
        matches += StringView(sink_.messages[index]).Contains(text) ? 1 : 0;
    }

    return matches;
}

} // namespace rocks::ik_test
