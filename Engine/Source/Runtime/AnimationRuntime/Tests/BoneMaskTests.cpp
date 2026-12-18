#include <Animation/Skeleton.h>
#include <AnimationRuntime/BoneMask.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/PerBoneBlendScratch.h>
#include <AnimationRuntime/PoseBlendPerBone.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AnimationRuntime/SkeletonBoneTable.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR4e 시험이다(Docs/Design/AnimationRuntime 7.9.6절): 스켈레톤 본 표·마스크 가중·pose 옮기기·본별
// 섞기·커브 방식.
namespace rocks::test {
namespace bone_mask_tests_file {

constexpr float Tolerance = 1.0e-4f;

// 스켈레톤 본 번호(표 번호와 같다)와 가상 본 표 번호다.
constexpr uint32 Root = 0;
constexpr uint32 Spine = 1;
constexpr uint32 Spine2 = 2;
constexpr uint32 Head = 3;
constexpr uint32 Leg = 4;
constexpr uint32 TableHeadVirtual = 5;
constexpr uint32 TableChainVirtual = 6;
// pose 본 번호: 메시 본 0–4는 스켈레톤과 같고, 5는 메시에만 있는 본, 6–8은 가상 본이다(8은 메시에만
// 있는 본이 원본이라 스켈레톤 표에는 없다).
constexpr uint32 PoseExtra = 5;
constexpr uint32 PoseHeadVirtual = 6;
constexpr uint32 PoseChainVirtual = 7;
constexpr uint32 PoseExtraVirtual = 8;
constexpr uint32 PoseBoneCount = 9;

bool NearMaskWeight(const BoneMaskWeight& weight, int32 sourceIndex, float value) noexcept {
    return weight.sourceIndex == sourceIndex && Near(weight.weight, value, Tolerance);
}

bool SameMaskRotation(const Quat& a, const Quat& b) noexcept {
    return Near(math::Abs(Dot(a, b)), 1.0f, Tolerance);
}

bool NearMaskVector(const Vec3& a, const Vec3& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance);
}

Quat MaskYaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

// 스켈레톤: root → spine → spine2 → head, root → leg. 가상 본: "VB head"(spine → head), "VB
// bad"(없는 원본 — 표에 없음), "VB chain"("VB head" → leg), "VB extra"(extra → head — 메시에만).
// 메시: 스켈레톤 본 다섯 + extra(root 자식, 메시에만).
struct MaskAssets {
    MaskAssets() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), table(allocator),
          poseBones(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddBone("root", NoParentBone, true) &&
                AddBone("spine", 0, true) && AddBone("spine2", 1, true) &&
                AddBone("head", 2, true) && AddBone("leg", 0, true) && AddBone("extra", 0, false) &&
                AddVirtual("VB head", "spine", "head") && AddVirtual("VB bad", "missing", "head") &&
                AddVirtual("VB chain", "VB head", "leg") && AddVirtual("VB extra", "extra", "head");
        PoseSkeletonReport report(allocator);
        ready = ready && BuildSkeletonBoneTable(skeleton, table).IsOk() &&
                BuildPoseSkeleton(mesh, skeleton, poseBones, report).IsOk() &&
                poseBones.BoneCount() == PoseBoneCount;
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView text, int32 parent, bool inSkeleton) noexcept {
        const Name name = Intern(text);
        BoneHierarchy* hierarchies[] = {&mesh.bones, &skeleton.bones};
        for (usize index = 0; index < (inSkeleton ? 2u : 1u); ++index) {
            BoneInfo bone(allocator);
            bone.name = name;
            bone.parentIndex = parent;
            if (!hierarchies[index]->bones.TryPushBack(Move(bone)) ||
                !hierarchies[index]->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()))) {
                return false;
            }
        }

        return !inSkeleton ||
               skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    bool AddVirtual(StringView name, StringView source, StringView target) noexcept {
        VirtualBone bone;
        bone.name = Intern(name);
        bone.sourceBone = Intern(source);
        bone.targetBone = Intern(target);
        return skeleton.virtualBones.TryPushBack(bone).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    SkeletonBoneTable table;
    PoseSkeleton poseBones;
    bool ready = false;
};

// 표: 원본 본 다섯 + 유효한 가상 본 둘(부모 = 원본, 가상 본 원본도 된다), 없는 원본은 빠진다.
TEST(BoneMask_SkeletonTable) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    const SkeletonBoneTable& table = assets.table;
    CHECK(table.BoneCount() == 7 && table.RawBoneCount() == 5);
    CHECK(table.ParentIndex(Root) == -1 && table.ParentIndex(Head) == static_cast<int32>(Spine2));
    CHECK(table.ParentIndex(TableHeadVirtual) == static_cast<int32>(Spine));
    CHECK(table.ParentIndex(TableChainVirtual) == static_cast<int32>(TableHeadVirtual));
    CHECK(table.FindBone(assets.Intern("VB bad")) == -1);
    CHECK(table.FindBone(assets.Intern("missing")) == -1);
    CHECK(table.FindBone(assets.Intern("VB chain")) == static_cast<int32>(TableChainVirtual));
    CHECK(table.FindBone(assets.Intern("VB extra")) == -1);

    // 할당 실패면 out은 그대로다.
    NFailAllocator failing(assets.allocator);
    SkeletonBoneTable kept(failing);
    REQUIRE(BuildSkeletonBoneTable(assets.skeleton, kept));
    failing.FailOnAttempt(1);
    CHECK(!BuildSkeletonBoneTable(assets.skeleton, kept));
    CHECK(kept.BoneCount() == 7 &&
          kept.ParentIndex(TableChainVirtual) == static_cast<int32>(TableHeadVirtual));
}

// 가지 가중: 깊이 0·2, 음수 깎기, 뒤 pose 덮기, 없는 이름, 가상 본 깊이.
TEST(BoneMask_Branch) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    const Name spine = assets.Intern("spine");
    const Name spine2 = assets.Intern("spine2");
    const Name head = assets.Intern("head");
    Array<BoneMaskWeight> weights(assets.allocator);

    const BranchFilter whole[] = {{spine, 0}};
    const Span<const BranchFilter> wholePoses[] = {whole};
    REQUIRE(CreateBranchMaskWeights(assets.table, wholePoses, weights));
    REQUIRE(weights.Size() == assets.table.BoneCount());
    CHECK(NearMaskWeight(weights[Root], 0, 0.0f) && NearMaskWeight(weights[Leg], 0, 0.0f));
    for (const uint32 bone : {Spine, Spine2, Head, TableHeadVirtual, TableChainVirtual}) {
        CHECK(NearMaskWeight(weights[bone], 0, 1.0f));
    }

    // 깊이 2: 마스크 본 0.5, 자식 1, 손자 1.5 → 1. 가상 본은 부모(원본) 깊이 + 1이다.
    const BranchFilter graded[] = {{spine, 2}};
    const Span<const BranchFilter> gradedPoses[] = {graded};
    REQUIRE(CreateBranchMaskWeights(assets.table, gradedPoses, weights));
    CHECK(NearMaskWeight(weights[Spine], 0, 0.5f) && NearMaskWeight(weights[Spine2], 0, 1.0f));
    CHECK(NearMaskWeight(weights[Head], 0, 1.0f));
    CHECK(NearMaskWeight(weights[TableHeadVirtual], 0, 1.0f));
    CHECK(NearMaskWeight(weights[TableChainVirtual], 0, 1.0f));

    // 음수 깊이는 앞 pose 가중을 깎고 sourceIndex를 바꾼다. 가지 밖(가상 본)은 그대로다.
    const BranchFilter cut[] = {{spine2, -1}};
    const Span<const BranchFilter> cutPoses[] = {whole, cut};
    REQUIRE(CreateBranchMaskWeights(assets.table, cutPoses, weights));
    CHECK(NearMaskWeight(weights[Spine], 0, 1.0f));
    CHECK(NearMaskWeight(weights[Spine2], 1, 0.0f) && NearMaskWeight(weights[Head], 1, 0.0f));
    CHECK(NearMaskWeight(weights[TableHeadVirtual], 0, 1.0f));

    // 뒤 pose가 같은 본을 덮으면 sourceIndex가 뒤 pose이고 가중은 더해진다.
    const BranchFilter quarter[] = {{spine, 4}};
    const BranchFilter headQuarter[] = {{head, 4}};
    const Span<const BranchFilter> twoPoses[] = {quarter, headQuarter};
    REQUIRE(CreateBranchMaskWeights(assets.table, twoPoses, weights));
    CHECK(NearMaskWeight(weights[Spine], 0, 0.25f) && NearMaskWeight(weights[Spine2], 0, 0.5f));
    CHECK(NearMaskWeight(weights[Head], 1, 1.0f));

    const BranchFilter missing[] = {{assets.Intern("missing"), 0}};
    const Span<const BranchFilter> missingPoses[] = {missing};
    REQUIRE(CreateBranchMaskWeights(assets.table, missingPoses, weights));
    for (const BoneMaskWeight& weight : weights) {
        CHECK(NearMaskWeight(weight, 0, 0.0f));
    }
}

// 섞기 마스크: 덮기, clamp 안 함, 없는 이름.
TEST(BoneMask_BlendMask) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    Array<BoneMaskWeight> weights(assets.allocator);
    const BlendMaskEntry first[] = {{assets.Intern("spine"), 0.3f},
                                    {assets.Intern("head"), 2.0f},
                                    {assets.Intern("leg"), 1.5f}};
    const BlendMaskEntry second[] = {{assets.Intern("head"), 0.6f},
                                     {assets.Intern("missing"), 1.0f}};
    const Span<const BlendMaskEntry> masks[] = {first, second};
    REQUIRE(CreateBlendMaskWeights(assets.table, masks, weights));
    CHECK(NearMaskWeight(weights[Spine], 0, 0.3f) && NearMaskWeight(weights[Head], 1, 0.6f));
    CHECK(NearMaskWeight(weights[Leg], 0, 1.5f) && NearMaskWeight(weights[Spine2], 0, 0.0f));
}

// pose 옮기기: 메시 본은 스켈레톤 번호, 가상 본은 이름, 메시에만 있는 본은 0.
TEST(BoneMask_MapToPose) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    Array<BoneMaskWeight> weights(assets.allocator);
    const BlendMaskEntry entries[] = {{assets.Intern("spine2"), 0.2f},
                                      {assets.Intern("VB head"), 0.4f},
                                      {assets.Intern("VB chain"), 0.7f}};
    const Span<const BlendMaskEntry> masks[] = {entries};
    REQUIRE(CreateBlendMaskWeights(assets.table, masks, weights));
    BoneMaskWeight pose[PoseBoneCount];
    MapMaskWeightsToPose(assets.table, assets.poseBones, weights.View(), pose);
    CHECK(NearMaskWeight(pose[Spine2], 0, 0.2f) && NearMaskWeight(pose[Spine], 0, 0.0f));
    CHECK(NearMaskWeight(pose[PoseExtra], 0, 0.0f));
    CHECK(NearMaskWeight(pose[PoseHeadVirtual], 0, 0.4f));
    CHECK(NearMaskWeight(pose[PoseChainVirtual], 0, 0.7f));
    CHECK(NearMaskWeight(pose[PoseExtraVirtual], 0, 0.0f));
}

// 가지 가중 곱: 의미 없는 곱은 {0, 0}.
TEST(BoneMask_UpdateDesired) {
    const BoneMaskWeight desired[] = {{0, 1.0f}, {1, 0.5f}, {0, 0.0f}, {1, 1.0e-5f}};
    const float poseWeights[] = {0.5f, 0.4f};
    BoneMaskWeight current[4];
    UpdateDesiredBoneWeights(desired, poseWeights, current);
    CHECK(NearMaskWeight(current[0], 0, 0.5f) && NearMaskWeight(current[1], 1, 0.2f));
    CHECK(NearMaskWeight(current[2], 0, 0.0f) && NearMaskWeight(current[3], 0, 0.0f));
}

// 본별 섞기 입력: 항등 pose 둘과 가중(pose 본 수 길이).
struct BlendInput {
    BlendInput() noexcept {
        for (uint32 bone = 0; bone < PoseBoneCount; ++bone) {
            base[bone] = Transform3f::Identity();
            target[bone] = Transform3f::Identity();
            other[bone] = Transform3f::Identity();
            bones[bone] = static_cast<uint16>(bone);
        }
    }

    Transform3f base[PoseBoneCount];
    Transform3f target[PoseBoneCount];
    Transform3f other[PoseBoneCount];
    Transform3f out[PoseBoneCount];
    BoneMaskWeight weights[PoseBoneCount];
    uint16 bones[PoseBoneCount];
};

// local 섞기: 0·부분·1(clamp 포함), pose별 최대 가중, 빈 blendPoses는 base 복사.
TEST(PoseBlendPerBone_Local) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.target[Spine] = Transform3f(MaskYaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::Splat(3.0f));
    input.target[Head] = Transform3f(MaskYaw(30.0f), Vec3(1.0f, 2.0f, 3.0f), Vec3::One());
    input.other[Leg] = Transform3f(MaskYaw(60.0f), Vec3(0.0f, 5.0f, 0.0f), Vec3::One());
    input.weights[Spine] = {0, 0.5f};
    input.weights[Head] = {0, 1.5f};
    input.weights[Leg] = {1, 0.25f};
    const Span<const Transform3f> poses[] = {input.target, input.other};
    float maxWeights[2] = {-1.0f, -1.0f};
    PerBoneBlendScratch scratch(assets.allocator);
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::None, input.bones, input.out, maxWeights,
                                    scratch));
    CHECK(SameMaskRotation(input.out[Spine].rotation, MaskYaw(45.0f)));
    CHECK(NearMaskVector(input.out[Spine].translation, Vec3(5.0f, 0.0f, 0.0f)));
    CHECK(NearMaskVector(input.out[Spine].scale, Vec3::Splat(2.0f)));
    CHECK(SameMaskRotation(input.out[Head].rotation, MaskYaw(30.0f)));
    CHECK(NearMaskVector(input.out[Head].translation, Vec3(1.0f, 2.0f, 3.0f)));
    CHECK(SameMaskRotation(input.out[Leg].rotation, MaskYaw(15.0f)));
    CHECK(NearMaskVector(input.out[Root].translation, Vec3::Zero()));
    CHECK(Near(maxWeights[0], 1.0f, Tolerance) && Near(maxWeights[1], 0.25f, Tolerance));

    input.base[Spine].translation = Vec3(7.0f, 0.0f, 0.0f);
    REQUIRE(BlendPosesPerBoneFilter(
        assets.poseBones, input.base, Span<const Span<const Transform3f>>(), input.weights,
        PerBoneBlendFlags::None, input.bones, input.out, Span<float>(), scratch));
    CHECK(NearMaskVector(input.out[Spine].translation, Vec3(7.0f, 0.0f, 0.0f)));
}

// mesh 회전: 부모가 base에서 돌아 있어도 대상 쪽 자식의 mesh 회전을 지킨다(전체·부분 가중).
TEST(PoseBlendPerBone_MeshRotation) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.base[Spine].rotation = MaskYaw(90.0f);
    input.weights[Spine2] = {0, 1.0f};
    input.weights[Head] = {0, 0.5f};
    const Span<const Transform3f> poses[] = {input.target};
    float maxWeights[1] = {};
    PerBoneBlendScratch scratch(assets.allocator);

    // local이면 대상 local(항등)을 그대로 써서 mesh 회전이 yaw 90이 된다.
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::None, input.bones, input.out, maxWeights,
                                    scratch));
    CHECK(SameMaskRotation(input.out[Spine2].rotation, Quat::Identity()));

    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::MeshSpaceRotation, input.bones, input.out,
                                    maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Spine].rotation, MaskYaw(90.0f)));
    // spine2 mesh = 대상 mesh(항등) → local = yaw 90⁻¹.
    CHECK(SameMaskRotation(input.out[Spine2].rotation, MaskYaw(-90.0f)));
    // head: 원본 mesh yaw 90, 대상 mesh 항등, 섞인 mesh yaw 45, 부모 섞인 mesh 항등 → local yaw 45.
    CHECK(SameMaskRotation(input.out[Head].rotation, MaskYaw(45.0f)));
}

// root 공간: 루트 회전을 빼고 섞는다(mesh 공간과 비교).
TEST(PoseBlendPerBone_RootSpace) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.base[Root].rotation = MaskYaw(90.0f);
    input.weights[Spine] = {0, 1.0f};
    const Span<const Transform3f> poses[] = {input.target};
    float maxWeights[1] = {};
    PerBoneBlendScratch scratch(assets.allocator);
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::MeshSpaceRotation, input.bones, input.out,
                                    maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Spine].rotation, MaskYaw(-90.0f)));
    // RootSpaceRotation이 있으면 MeshSpaceRotation은 무시한다.
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::RootSpaceRotation |
                                        PerBoneBlendFlags::MeshSpaceRotation,
                                    input.bones, input.out, maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Root].rotation, MaskYaw(90.0f)));
    CHECK(SameMaskRotation(input.out[Spine].rotation, Quat::Identity()));
}

// mesh scale: 부모 scale을 상쇄해 대상 쪽 mesh scale을 지킨다. 작업 버퍼 할당 실패.
TEST(PoseBlendPerBone_MeshScale) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.base[Spine].scale = Vec3::Splat(2.0f);
    input.weights[Spine2] = {0, 1.0f};
    const Span<const Transform3f> poses[] = {input.target};
    float maxWeights[1] = {};
    PerBoneBlendScratch scratch(assets.allocator);
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::None, input.bones, input.out, maxWeights,
                                    scratch));
    CHECK(NearMaskVector(input.out[Spine2].scale, Vec3::One()));
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::MeshSpaceScale, input.bones, input.out,
                                    maxWeights, scratch));
    CHECK(NearMaskVector(input.out[Spine].scale, Vec3::Splat(2.0f)));
    CHECK(NearMaskVector(input.out[Spine2].scale, Vec3::Splat(0.5f)));

    // 부분 가중: mesh scale lerp(2, 1, 0.5) = 1.5, 부모 섞인 mesh scale 2 → local 0.75.
    input.weights[Spine2] = {0, 0.5f};
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::MeshSpaceScale, input.bones, input.out,
                                    maxWeights, scratch));
    CHECK(NearMaskVector(input.out[Spine2].scale, Vec3::Splat(0.75f)));

    // 할당 실패면 out·maxPoseWeights는 그대로다.
    NFailAllocator failing(assets.allocator);
    PerBoneBlendScratch failingScratch(failing);
    const Vec3 sentinel(9.0f, 9.0f, 9.0f);
    for (Transform3f& transform : input.out) {
        transform.translation = sentinel;
    }

    maxWeights[0] = -1.0f;
    failing.FailOnAttempt(1);
    CHECK(!BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                   PerBoneBlendFlags::MeshSpaceRotation, input.bones, input.out,
                                   maxWeights, failingScratch));
    CHECK(NearMaskVector(input.out[Spine2].translation, sentinel) && maxWeights[0] == -1.0f);
}

// 조합: root 공간 + mesh scale, mesh 회전 + mesh scale.
TEST(PoseBlendPerBone_Combined) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.base[Root].rotation = MaskYaw(90.0f);
    input.base[Spine].scale = Vec3::Splat(2.0f);
    input.weights[Spine2] = {0, 1.0f};
    const Span<const Transform3f> poses[] = {input.target};
    float maxWeights[1] = {};
    PerBoneBlendScratch scratch(assets.allocator);
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::RootSpaceRotation |
                                        PerBoneBlendFlags::MeshSpaceScale,
                                    input.bones, input.out, maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Root].rotation, MaskYaw(90.0f)));
    CHECK(SameMaskRotation(input.out[Spine2].rotation, Quat::Identity()));
    CHECK(NearMaskVector(input.out[Spine2].scale, Vec3::Splat(0.5f)));

    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::MeshSpaceRotation |
                                        PerBoneBlendFlags::MeshSpaceScale,
                                    input.bones, input.out, maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Spine2].rotation, MaskYaw(-90.0f)));
    CHECK(NearMaskVector(input.out[Spine2].scale, Vec3::Splat(0.5f)));
}

// root 본 부분 가중: mesh 모드는 자식이 base mesh 회전을 지키고, root 모드는 root 회전을 뺀다.
TEST(PoseBlendPerBone_RootPartial) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.base[Root].rotation = MaskYaw(90.0f);
    input.weights[Root] = {0, 0.5f};
    const Span<const Transform3f> poses[] = {input.target};
    float maxWeights[1] = {};
    PerBoneBlendScratch scratch(assets.allocator);
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::MeshSpaceRotation, input.bones, input.out,
                                    maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Root].rotation, MaskYaw(45.0f)));
    // spine(가중 0)의 mesh 회전은 base mesh yaw 90 → local = yaw 45⁻¹ × yaw 90.
    CHECK(SameMaskRotation(input.out[Spine].rotation, MaskYaw(45.0f)));

    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::RootSpaceRotation, input.bones, input.out,
                                    maxWeights, scratch));
    CHECK(SameMaskRotation(input.out[Root].rotation, MaskYaw(45.0f)));
    CHECK(SameMaskRotation(input.out[Spine].rotation, Quat::Identity()));
}

// 부분 본 목록: 목록 밖 out은 그대로이고 maxPoseWeights는 목록 본만 본다.
TEST(PoseBlendPerBone_PartialBones) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    BlendInput input;
    input.target[Spine2].translation = Vec3(4.0f, 0.0f, 0.0f);
    input.target[Head].translation = Vec3(8.0f, 0.0f, 0.0f);
    input.weights[Spine2] = {0, 0.25f};
    input.weights[Head] = {0, 1.0f};
    const Vec3 sentinel(9.0f, 9.0f, 9.0f);
    input.out[Head].translation = sentinel;
    const uint16 listed[] = {Root, Spine, Spine2};
    const Span<const Transform3f> poses[] = {input.target};
    float maxWeights[1] = {};
    PerBoneBlendScratch scratch(assets.allocator);
    REQUIRE(BlendPosesPerBoneFilter(assets.poseBones, input.base, poses, input.weights,
                                    PerBoneBlendFlags::None, listed, input.out, maxWeights,
                                    scratch));
    CHECK(NearMaskVector(input.out[Spine2].translation, Vec3(1.0f, 0.0f, 0.0f)));
    CHECK(NearMaskVector(input.out[Head].translation, sentinel));
    CHECK(Near(maxWeights[0], 0.25f, Tolerance));
}

// 커브 방식 일곱과 본별 커브.
TEST(BoneMask_CurveOptions) {
    MaskAssets assets;
    REQUIRE(assets.ready);
    const Name x = assets.Intern("x");
    const Name y = assets.Intern("y");
    CurveSet a(assets.allocator);
    CurveSet b(assets.allocator);
    CurveSet out(assets.allocator);
    REQUIRE(a.TrySet(x, 2.0f));
    REQUIRE(b.TrySet(x, 6.0f) && b.TrySet(y, 4.0f));
    const CurveSet* sources[] = {&a, &b};
    const float weights[] = {1.0f, 3.0f};
    auto check = [&](CurveBlendOption option, float expectedX, float expectedY,
                     bool hasY) noexcept {
        CHECK(BlendCurvesWithOption(sources, weights, option, out));
        CHECK(Near(out.Get(x), expectedX, Tolerance) && out.Contains(y) == hasY);
        CHECK(Near(out.Get(y), expectedY, Tolerance));
    };
    check(CurveBlendOption::BlendByWeight, 20.0f, 12.0f, true);
    check(CurveBlendOption::NormalizeByWeight, 5.0f, 3.0f, true);
    check(CurveBlendOption::Override, 6.0f, 4.0f, true);
    check(CurveBlendOption::DoNotOverride, 2.0f, 4.0f, true);
    check(CurveBlendOption::UseBasePose, 2.0f, 0.0f, false);
    check(CurveBlendOption::UseMaxValue, 6.0f, 4.0f, true);
    check(CurveBlendOption::UseMinValue, 2.0f, 4.0f, true);

    // 가중 합이 의미 없으면 나누지 않는다.
    const float zeroWeights[] = {0.0f, 0.0f};
    REQUIRE(BlendCurvesWithOption(sources, zeroWeights, CurveBlendOption::NormalizeByWeight, out));
    // 나누지 않은 가중 0: x는 Override(a, 0) = 0, y는 Accumulate가 건너뛰어 없다.
    CHECK(Near(out.Get(x), 0.0f, Tolerance) && !out.Contains(y));

    // 본별: [base, b] · [1, 0.5].
    const CurveSet* blendCurves[] = {&b};
    const float maxWeights[] = {0.5f};
    REQUIRE(
        BlendCurvesPerBoneFilter(a, blendCurves, maxWeights, CurveBlendOption::BlendByWeight, out));
    CHECK(Near(out.Get(x), 5.0f, Tolerance) && Near(out.Get(y), 2.0f, Tolerance));
    REQUIRE(BlendCurvesPerBoneFilter(a, Span<const CurveSet* const>(), Span<const float>(),
                                     CurveBlendOption::BlendByWeight, out));
    CHECK(Near(out.Get(x), 5.0f, Tolerance));
}

} // namespace bone_mask_tests_file
} // namespace rocks::test
