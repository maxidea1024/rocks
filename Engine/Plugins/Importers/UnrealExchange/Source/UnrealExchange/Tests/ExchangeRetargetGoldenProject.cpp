#include "ExchangeRetargetGoldenProject.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Text/NamePool.h>
#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkHierarchyInput.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <IkRig/PoleIkSolverDefinition.generated.h>
#include <IkRig/PoleIkSolverDefinition.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetBindInput.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>
#include <PoseRetarget/RetargetIkChainSettings.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks::exchange_retarget_test {

namespace {

// 객체를 빌려 가리킨다. 타입이 다르면 nullptr이다.
template <class T>
T* Borrow(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), handle);
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

constexpr StringView CommandName = "retarget-golden-test";
constexpr StringView RetargetPath = "/Game/Unreal/Game/RxGoldenRetarget/RTG_Golden";
constexpr StringView SourceMeshPath =
    "/Game/Unreal/Game/RxGoldenRetarget/SK_GoldenTall/SkeletalMeshes/SK_GoldenTall";
constexpr StringView TargetMeshPath =
    "/Game/Unreal/Game/RxGoldenRetarget/SK_GoldenShort/SkeletalMeshes/SK_GoldenShort";

// IK와 리타깃이 읽는 모양의 뼈대다.
struct Hierarchy {
    explicit Hierarchy(Allocator& allocator) noexcept : names(allocator), parents(allocator) {
    }

    bool Fill(const PoseSkeleton& bones) noexcept {
        for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
            if (!names.TryPushBack(bones.BoneName(bone)) ||
                !parents.TryPushBack(bones.ParentIndex(bone))) {
                return false;
            }
        }

        return true;
    }

    IkHierarchyInput Input(const PoseSkeleton& bones) const noexcept {
        return {.names = names.View(),
                .parents = parents.View(),
                .referenceLocal = bones.ReferenceLocal(),
                .rawBoneCount = bones.RawBoneCount()};
    }

    Array<Name> names;
    Array<int32> parents;
};

template <class T>
bool SetEnabled(ObjectRegistry& registry, NamePool& names, ObjectHandle handle,
                const ExchangeRetargetGoldenPoses::Run& run) noexcept {
    T* step = Borrow<T>(registry, handle);
    auto name = step == nullptr ? Result<NameLease>::Failure(ErrorCode::NotFound)
                                : names.Acquire(step->name);
    if (!name) {
        return false;
    }

    step->isEnabled = run.Has(name.Value().View());
    return true;
}

} // namespace

ExchangeRetargetGoldenProject::ExchangeRetargetGoldenProject(Allocator& allocator,
                                                             const exchange_test::Scene& scene,
                                                             exchange_test::Tool& tool) noexcept
    : allocator_(allocator), root_(scene.root.Root()),
      output_{&exchange_test::Captured::Write, &tool.captured}, session_(tool.assets),
      source_(allocator), target_(allocator) {
}

bool ExchangeRetargetGoldenProject::Import(exchange_test::Scene& scene,
                                           exchange_test::Tool& tool) noexcept {
    scene.bundle.Clear();
    if (!exchange_test::FixtureSourcePath(Bundle, scene.bundle)) {
        return false;
    }

    const StringView run[] = {scene.bundle.View(), scene.project.View()};
    const bool imported = tool.Unreal(run) == 0;
    if (!imported) {
        tool.Print("asset-import-unreal");
    }

    return imported;
}

ObjectHandle ExchangeRetargetGoldenProject::OpenAsset(StringView path) noexcept {
    EditorPackageSet& packages = session_.service->Packages();
    auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return {};
    }

    auto package = packages.Open(parsed.Value());
    if (!package) {
        return {};
    }

    auto asset = packages.Registry().FindChild(packages.Access(), package.Value(), "");
    return asset ? asset.Value() : ObjectHandle{};
}

bool ExchangeRetargetGoldenProject::BuildBones(StringView path, PoseSkeleton& out) noexcept {
    const SkeletalMesh* mesh = Borrow<SkeletalMesh>(Registry(), OpenAsset(path));
    const Skeleton* skeleton =
        mesh == nullptr ? nullptr : Borrow<Skeleton>(Registry(), mesh->skeleton.Handle());
    PoseSkeletonReport report(allocator_);
    return skeleton != nullptr && BuildPoseSkeleton(*mesh, *skeleton, out, report) &&
           report.warnings.IsEmpty();
}

bool ExchangeRetargetGoldenProject::Open() noexcept {
    auto failure = Result<int32>::Success(0);
    if (!commandlet_host::OpenSession(output_, allocator_, CommandName, root_, {}, {}, false,
                                      session_, failure)) {
        return false;
    }

    retargetHandle_ = OpenAsset(RetargetPath);
    retarget_ = Borrow<PoseRetarget>(Registry(), retargetHandle_);
    return retarget_ != nullptr && BuildBones(SourceMeshPath, source_) &&
           BuildBones(TargetMeshPath, target_);
}

const IkRig& ExchangeRetargetGoldenProject::Rig(RetargetSide side) noexcept {
    const ObjectRef<IkRig>& rig =
        side == RetargetSide::Source ? retarget_->sourceRig : retarget_->targetRig;
    return *Borrow<IkRig>(Registry(), rig.Handle());
}

bool ExchangeRetargetGoldenProject::EnableStep(
    ObjectHandle handle, const ExchangeRetargetGoldenPoses::Run& run) noexcept {
    NamePool& names = session_.types.Names();
    if (!SetEnabled<RetargetStepDefinition>(Registry(), names, handle, run)) {
        return false;
    }

    auto* ik = Borrow<IkRetargetStepDefinition>(Registry(), handle);
    if (ik == nullptr) {
        return true;
    }

    for (RetargetIkChainSettings& chain : ik->settings.chains) {
        chain.isEnabled = true;
    }

    for (const ObjectHandle goal : ik->goalSteps.View()) {
        if (!SetEnabled<RetargetGoalStepDefinition>(Registry(), names, goal, run)) {
            return false;
        }
    }

    return true;
}

bool ExchangeRetargetGoldenProject::Enable(const ExchangeRetargetGoldenPoses::Run& run) noexcept {
    for (const ObjectHandle handle : retarget_->steps.View()) {
        if (!EnableStep(handle, run)) {
            return false;
        }
    }

    int32 index = 0;
    for (const ObjectHandle handle : Rig(RetargetSide::Target).solvers.View()) {
        auto* solver = Borrow<IkSolverDefinition>(Registry(), handle);
        if (solver == nullptr) {
            return false;
        }

        solver->isEnabled = index++ == run.solver;
        if (solver->isEnabled && !EditSolver(run.name.View(), handle)) {
            return false;
        }
    }

    return true;
}

bool ExchangeRetargetGoldenProject::EditSolver(StringView run, ObjectHandle handle) noexcept {
    if (run == "Twistless") {
        auto* limb = Borrow<LimbIkSolverDefinition>(Registry(), handle);
        if (limb == nullptr || !limb->settings.correctsTwist) {
            return false;
        }

        limb->settings.correctsTwist = false;
    } else if (run == "Aim") {
        auto* pole = Borrow<PoleIkSolverDefinition>(Registry(), handle);
        if (pole == nullptr) {
            return false;
        }

        pole->settings.goal = Rig(RetargetSide::Target).goals[0].name;
        pole->settings.alpha = 1.0f;
    } else if (run == "Unlocked" || run == "Bend") {
        auto* body = Borrow<FullBodyIkSolverDefinition>(Registry(), handle);
        if (body == nullptr || body->settings.bones.Size() != 1 || body->settings.goals.IsEmpty()) {
            return false;
        }

        FullBodyIkBone& bone = body->settings.bones[0];
        bone.limitY.mode = FullBodyIkLimitMode::Free;
        if (run == "Bend") {
            bone.limitX.mode = FullBodyIkLimitMode::Free;
            // Rocks는 목표의 끄는 힘을 굽는 정도에도 곱한다(IkRig 1.5절). 나누어 두면 UE와 같은
            // 만큼 굽는다.
            const float strength = body->settings.goals[0].strengthAlpha;
            bone.preferredAngles = Vec3(30.0f, -40.0f, 60.0f) / strength;
        }
    }

    return true;
}

void ExchangeRetargetGoldenProject::SetSourceScale(const RetargetSourceScale& scale) noexcept {
    retarget_->sourceScale = scale;
}

SharedPtr<const RetargetBinding>
ExchangeRetargetGoldenProject::Bind(const RetargetBuildOptions& options) noexcept {
    Hierarchy source(allocator_);
    Hierarchy target(allocator_);
    auto made = BuildRetargetTemplate(Registry(), session_.service->Packages().Access(),
                                      retargetHandle_, allocator_, options);
    if (!made || !source.Fill(source_) || !target.Fill(target_)) {
        return {};
    }

    auto binding = BindRetarget(Move(made).Value(), {source.Input(source_), target.Input(target_)},
                                allocator_);
    return binding ? Move(binding).Value() : SharedPtr<const RetargetBinding>();
}

} // namespace rocks::exchange_retarget_test
