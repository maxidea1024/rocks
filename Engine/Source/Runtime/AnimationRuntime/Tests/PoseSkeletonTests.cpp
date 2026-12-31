#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR1 시험이다(Docs/Design/AnimationRuntime 3.6절): 연결·가상 본·소켓·필요 본·pose.

namespace rocks::test {
namespace pose_skeleton_tests_file {

// 상한 시험이 쓰는 pool entry 상한이다(기본 65536보다 많은 이름을 만든다).
constexpr uint64 LargePoolEntries = 1u << 18;
constexpr float Tolerance = 1.0e-3f;

struct Fixture {
    explicit Fixture(uint64 maxEntries = 0) noexcept : names(allocator) {
        NamePoolConfig config;
        if (maxEntries != 0) {
            config.maxEntries = maxEntries;
        }

        ready = names.Initialize(config).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    bool ready = false;
};

struct BoneSpec {
    StringView name;
    int32 parent = NoParentBone;
    Transform pose;
};

Quatd YawDegrees(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::Up(), degrees * math::Pi<double> / 180.0);
}

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

bool AddBones(Fixture& fixture, Span<const BoneSpec> specs, BoneHierarchy& out) noexcept {
    for (const BoneSpec& spec : specs) {
        BoneInfo bone(out.bones.GetAllocator());
        bone.name = fixture.Intern(spec.name);
        bone.parentIndex = spec.parent;
        if (!out.bones.TryPushBack(Move(bone)) || !out.referencePose.TryPushBack(spec.pose)) {
            return false;
        }
    }

    return true;
}

BoneSocket MakeSocket(Fixture& fixture, StringView name, StringView bone, bool force) noexcept {
    BoneSocket socket;
    socket.name = fixture.Intern(name);
    socket.boneName = fixture.Intern(bone);
    socket.forceAlwaysAnimated = force;
    return socket;
}

bool NearVector(const Vec3& a, const Vec3& b, float tolerance = Tolerance) noexcept {
    return test::Near(a.x, b.x, tolerance) && test::Near(a.y, b.y, tolerance) &&
           test::Near(a.z, b.z, tolerance);
}

bool SameRotation(const Quat& a, const Quat& b) noexcept {
    const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return test::Near(math::Abs(dot), 1.0f, 1.0e-4f);
}

bool NearTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return SameRotation(a.rotation, b.rotation) && NearVector(a.translation, b.translation) &&
           NearVector(a.scale, b.scale);
}

bool SameList(Span<const uint16> actual, std::initializer_list<uint16> expected) noexcept {
    if (actual.Size() != expected.size()) {
        return false;
    }

    usize at = 0;
    for (const uint16 bone : expected) {
        if (actual[at++] != bone) {
            return false;
        }
    }

    return true;
}

// 메시: root → pelvis → spine(yaw 90) → {head, arm → hand}.
// 스켈레톤: 순서가 다르고 tail이 더 있으며 hand가 없다.
struct HumanAssets {
    explicit HumanAssets(Fixture& fixture) noexcept
        : mesh(fixture.allocator), skeleton(fixture.allocator) {
        const BoneSpec meshBones[] = {
            {"root", NoParentBone, At(0.0, 0.0, 0.0)},
            {"pelvis", 0, At(0.0, 0.0, 100.0)},
            {"spine", 1, Transform(YawDegrees(90.0), Vec3d(0.0, 0.0, 20.0), Vec3d::One())},
            {"head", 2, At(0.0, 0.0, 30.0)},
            {"arm", 2, At(10.0, 0.0, 0.0)},
            {"hand", 4, At(20.0, 0.0, 0.0)}};
        const BoneSpec skeletonBones[] = {{"root", NoParentBone, At(0.0, 0.0, 0.0)},
                                          {"pelvis", 0, At(0.0, 0.0, 100.0)},
                                          {"tail", 1, At(-5.0, 0.0, 0.0)},
                                          {"spine", 1, At(0.0, 0.0, 20.0)},
                                          {"arm", 3, At(10.0, 0.0, 0.0)},
                                          {"head", 3, At(0.0, 0.0, 30.0)}};
        ready = AddBones(fixture, meshBones, mesh.bones) &&
                AddBones(fixture, skeletonBones, skeleton.bones);
        const BoneTranslationRetarget modes[] = {
            BoneTranslationRetarget::Skeleton,          BoneTranslationRetarget::AnimationScaled,
            BoneTranslationRetarget::AnimationRelative, BoneTranslationRetarget::OrientAndScale,
            BoneTranslationRetarget::Skeleton,          BoneTranslationRetarget::AnimationScaled};
        for (const BoneTranslationRetarget mode : modes) {
            ready = ready && skeleton.retargetModes.TryPushBack(mode);
        }
    }

    bool AddVirtual(Fixture& fixture, StringView source, StringView target,
                    StringView name) noexcept {
        VirtualBone bone;
        bone.sourceBone = fixture.Intern(source);
        bone.targetBone = fixture.Intern(target);
        bone.name = fixture.Intern(name);
        return skeleton.virtualBones.TryPushBack(bone).IsOk();
    }

    // 본 하나를 적은 본별 블렌드 프로필이다.
    bool AddProfile(Fixture& fixture, StringView name, BoneBlendProfileMode mode, StringView bone,
                    float scale) noexcept {
        BoneBlendProfile profile(fixture.allocator);
        profile.name = fixture.Intern(name);
        profile.mode = mode;
        BoneBlendScale entry;
        entry.boneName = fixture.Intern(bone);
        entry.scale = scale;
        return profile.bones.TryPushBack(entry) &&
               skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    SkeletalMesh mesh;
    Skeleton skeleton;
    bool ready = false;
};

// 원본 본 표·기준 component·대응 표·리타깃 방식이다.
TEST(PoseSkeleton_RawBonesAndMaps) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report));
    CHECK(report.warnings.IsEmpty());
    REQUIRE(bones.BoneCount() == 6);
    CHECK(bones.RawBoneCount() == 6);
    CHECK(bones.VirtualBones().IsEmpty());
    CHECK(bones.ParentIndex(0) == -1 && bones.ParentIndex(5) == 4);
    CHECK(bones.BoneName(3) == fixture.Intern("head"));
    CHECK(bones.FindBone(fixture.Intern("hand")) == 5);
    CHECK(bones.FindBone(fixture.Intern("tail")) == -1);
    const int32 meshToSkeleton[] = {0, 1, 3, 5, 4, -1};
    for (uint32 bone = 0; bone < 6; ++bone) {
        CHECK(bones.MeshToSkeleton(bone) == meshToSkeleton[bone]);
    }

    REQUIRE(bones.SkeletonBoneCount() == 6);
    const int32 skeletonToMesh[] = {0, 1, -1, 2, 4, 3};
    for (uint32 bone = 0; bone < 6; ++bone) {
        CHECK(bones.SkeletonToMesh(bone) == skeletonToMesh[bone]);
    }

    // 메시 본의 방식은 대응 스켈레톤 본의 것, 스켈레톤에 없는 hand는 Animation이다.
    CHECK(bones.RetargetMode(2) == BoneTranslationRetarget::OrientAndScale);
    CHECK(bones.RetargetMode(3) == BoneTranslationRetarget::AnimationScaled);
    CHECK(bones.RetargetMode(5) == BoneTranslationRetarget::Animation);
    const Quat yaw90 = Quat::FromUnitAxisAngle(Vec3::Up(), math::HalfPi<float>);
    const Span<const Transform3f> component = bones.ReferenceComponent();
    CHECK(NearVector(component[1].translation, Vec3(0.0f, 0.0f, 100.0f)));
    CHECK(NearVector(component[2].translation, Vec3(0.0f, 0.0f, 120.0f)));
    CHECK(SameRotation(component[2].rotation, yaw90));
    CHECK(NearVector(component[3].translation, Vec3(0.0f, 0.0f, 150.0f)));
    CHECK(NearVector(component[4].translation, Vec3(0.0f, 10.0f, 120.0f)));
    CHECK(NearVector(component[5].translation, Vec3(0.0f, 30.0f, 120.0f)));
    CHECK(SameRotation(component[5].rotation, yaw90));
    CHECK(NearVector(bones.ReferenceLocal()[4].translation, Vec3(10.0f, 0.0f, 0.0f)));
}

// 스켈레톤만으로 만든 연결은 같은 본의 메시로 만든 것과 같고, 본 번호가 스켈레톤 본 번호다.
TEST(PoseSkeleton_FromSkeletonOnly) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    REQUIRE(assets.AddVirtual(fixture, "tail", "head", "VB tail_head"));
    REQUIRE(assets.skeleton.sockets.TryPushBack(MakeSocket(fixture, "sk", "arm", false)));
    SkeletalMesh same(fixture.allocator);
    for (const BoneInfo& source : assets.skeleton.bones.bones) {
        BoneInfo bone(fixture.allocator);
        bone.name = source.name;
        bone.parentIndex = source.parentIndex;
        REQUIRE(same.bones.bones.TryPushBack(Move(bone)));
    }

    REQUIRE(same.bones.referencePose.TryAppend(assets.skeleton.bones.referencePose.View()));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeleton expected(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(same, assets.skeleton, expected, report));
    REQUIRE(BuildPoseSkeleton(assets.skeleton, bones, report));
    CHECK(report.warnings.IsEmpty());
    REQUIRE(bones.BoneCount() == 7 && expected.BoneCount() == 7);
    CHECK(bones.RawBoneCount() == 6 && bones.SkeletonBoneCount() == 6);
    for (uint32 bone = 0; bone < 7; ++bone) {
        CHECK(bones.BoneName(bone) == expected.BoneName(bone));
        CHECK(bones.ParentIndex(bone) == expected.ParentIndex(bone));
        CHECK(bones.MeshToSkeleton(bone) == (bone < 6 ? static_cast<int32>(bone) : -1));
        CHECK(bones.RetargetMode(bone) == expected.RetargetMode(bone));
        CHECK(NearTransform(bones.ReferenceComponent()[bone], expected.ReferenceComponent()[bone]));
    }

    CHECK(bones.RetargetMode(2) == BoneTranslationRetarget::AnimationRelative);
    REQUIRE(bones.Sockets().Size() == 1);
    CHECK(bones.Sockets()[0].bone == 4);

    // 빈 스켈레톤은 거부하고 out은 그대로다.
    Skeleton empty(fixture.allocator);
    SkeletonDiagnostic failure;
    CHECK(BuildPoseSkeleton(empty, bones, report, &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.issue == SkeletonIssue::MissingAncestor);
    CHECK(bones.BoneCount() == 7);
}

// 가상 본: 원본·대상이 원본 본, 원본이 앞 가상 본, 대상이 가상 본, 없는 원본·대상.
TEST(PoseSkeleton_VirtualBones) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    REQUIRE(assets.AddVirtual(fixture, "spine", "hand", "VB spine_hand"));
    REQUIRE(assets.AddVirtual(fixture, "VB spine_hand", "head", "VB chain"));
    REQUIRE(assets.AddVirtual(fixture, "nope", "head", "VB lost_source"));
    REQUIRE(assets.AddVirtual(fixture, "root", "nope", "VB lost_target"));
    REQUIRE(assets.AddVirtual(fixture, "root", "VB spine_hand", "VB to_virtual"));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report));
    REQUIRE(bones.BoneCount() == 9);
    CHECK(bones.RawBoneCount() == 6);
    REQUIRE(report.warnings.Size() == 2);
    CHECK(report.warnings[0].kind == PoseSkeletonWarningKind::VirtualBoneMissingBone);
    CHECK(report.warnings[0].index == 2 && report.warnings[0].related == 0);
    CHECK(report.warnings[1].index == 3 && report.warnings[1].related == 1);
    CHECK(StringView(PoseSkeletonWarningName(report.warnings[0].kind)) ==
          StringView("VirtualBoneMissingBone"));
    const Span<const PoseVirtualBone> virtuals = bones.VirtualBones();
    REQUIRE(virtuals.Size() == 3);
    CHECK(virtuals[0].bone == 6 && virtuals[0].source == 2 && virtuals[0].target == 5);
    CHECK(virtuals[1].bone == 7 && virtuals[1].source == 6 && virtuals[1].target == 3);
    CHECK(virtuals[2].bone == 8 && virtuals[2].source == 0 && virtuals[2].target == 6);
    CHECK(bones.ParentIndex(6) == 2 && bones.ParentIndex(7) == 6 && bones.ParentIndex(8) == 0);
    CHECK(bones.MeshToSkeleton(6) == -1);
    CHECK(bones.RetargetMode(7) == BoneTranslationRetarget::Animation);
    CHECK(bones.FindBone(fixture.Intern("VB chain")) == 7);
    const Span<const Transform3f> local = bones.ReferenceLocal();
    const Span<const Transform3f> component = bones.ReferenceComponent();
    // spine 기준 hand: yaw 90을 되돌린 (30, 0, 0).
    CHECK(NearVector(local[6].translation, Vec3(30.0f, 0.0f, 0.0f)));
    CHECK(NearTransform(component[6], component[5]));
    CHECK(NearTransform(component[7], component[3]));
    CHECK(NearTransform(component[8], component[5]));
}

// 소켓 표: 메시 소켓 우선, 스켈레톤 소켓 이어짐, 가상 본 소켓, 없는 본, local 변환.
TEST(PoseSkeleton_Sockets) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    REQUIRE(assets.AddVirtual(fixture, "spine", "hand", "VB spine_hand"));
    BoneSocket grip = MakeSocket(fixture, "grip", "hand", true);
    grip.relativeLocation = Vec3d(1.0, 2.0, 3.0);
    grip.relativeRotation = Rotator<double>(0.0, 90.0, 0.0);
    grip.relativeScale = Vec3d::Splat(2.0);
    REQUIRE(assets.mesh.sockets.TryPushBack(grip));
    REQUIRE(assets.mesh.sockets.TryPushBack(MakeSocket(fixture, "mesh_only", "spine", false)));
    REQUIRE(assets.skeleton.sockets.TryPushBack(MakeSocket(fixture, "grip", "head", false)));
    REQUIRE(assets.skeleton.sockets.TryPushBack(MakeSocket(fixture, "sk", "arm", false)));
    REQUIRE(assets.skeleton.sockets.TryPushBack(MakeSocket(fixture, "lost", "nobone", true)));
    REQUIRE(assets.skeleton.sockets.TryPushBack(MakeSocket(fixture, "vb", "VB spine_hand", true)));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report));
    const Span<const PoseSocket> sockets = bones.Sockets();
    REQUIRE(sockets.Size() == 5);
    CHECK(sockets[0].name == fixture.Intern("grip") && sockets[0].bone == 5);
    CHECK(sockets[0].forceAlwaysAnimated);
    CHECK(NearVector(sockets[0].local.translation, Vec3(1.0f, 2.0f, 3.0f)));
    CHECK(NearVector(sockets[0].local.scale, Vec3::Splat(2.0f)));
    CHECK(SameRotation(sockets[0].local.rotation,
                       Quat::FromUnitAxisAngle(Vec3::Up(), math::HalfPi<float>)));
    CHECK(sockets[1].name == fixture.Intern("mesh_only") && sockets[1].bone == 2);
    CHECK(!sockets[1].forceAlwaysAnimated);
    CHECK(sockets[2].name == fixture.Intern("sk") && sockets[2].bone == 4);
    CHECK(sockets[3].name == fixture.Intern("lost") && sockets[3].bone == -1);
    CHECK(sockets[4].name == fixture.Intern("vb") && sockets[4].bone == 6);
    CHECK(bones.FindSocket(fixture.Intern("sk")) == 2);
    CHECK(bones.FindSocket(fixture.Intern("absent")) == -1);
    REQUIRE(report.warnings.Size() == 1);
    CHECK(report.warnings[0].kind == PoseSkeletonWarningKind::SocketMissingBone);
    CHECK(report.warnings[0].index == 3);
}

// 실패: 사슬 불일치·빈 메시·빈 스켈레톤은 진단을 내고 out을 그대로 둔다.
TEST(PoseSkeleton_IncompatibleFails) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    // 스켈레톤의 spine 부모를 root로 바꾸면 메시 사슬(spine → pelvis)과 다르다.
    assets.skeleton.bones.bones[3].parentIndex = 0;
    SkeletonDiagnostic failure;
    auto mismatch = BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report, &failure);
    REQUIRE(!mismatch);
    CHECK(failure.code == AssetDiagnosticCode::SkeletonMismatch);
    CHECK(failure.issue == SkeletonIssue::ParentChainMismatch);
    CHECK(bones.BoneCount() == 0);
    assets.skeleton.bones.bones[3].parentIndex = 1;

    SkeletalMesh empty(fixture.allocator);
    auto emptyMesh = BuildPoseSkeleton(empty, assets.skeleton, bones, report, &failure);
    REQUIRE(!emptyMesh);
    CHECK(failure.issue == SkeletonIssue::EmptyMeshHierarchy);
    CHECK(bones.BoneCount() == 0);

    Skeleton emptySkeleton(fixture.allocator);
    auto emptyBones = BuildPoseSkeleton(assets.mesh, emptySkeleton, bones, report, &failure);
    REQUIRE(!emptyBones);
    CHECK(emptyBones.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::SkeletonMismatch);
    CHECK(failure.issue == SkeletonIssue::MissingAncestor && failure.index == 0);
    CHECK(bones.BoneCount() == 0);
}

// 메시 본 + 가상 본이 MeshMaxBones를 넘으면 TooManyBones다.
TEST(PoseSkeleton_TooManyBones) {
    Fixture fixture(LargePoolEntries);
    REQUIRE(fixture.ready);
    SkeletalMesh mesh(fixture.allocator);
    Skeleton skeleton(fixture.allocator);
    const BoneSpec root[] = {{"root", NoParentBone, At(0.0, 0.0, 0.0)}};
    REQUIRE(AddBones(fixture, root, skeleton.bones));
    REQUIRE(AddBones(fixture, root, mesh.bones));
    char text[16] = {};
    for (uint32 bone = 1; bone < MeshMaxBones; ++bone) {
        usize length = 0;
        text[length++] = 'b';
        for (uint32 value = bone; value != 0; value /= 26) {
            text[length++] = static_cast<char>('a' + value % 26);
        }

        const BoneSpec spec[] = {{StringView(text, length), 0, At(1.0, 0.0, 0.0)}};
        REQUIRE(AddBones(fixture, spec, mesh.bones));
    }

    VirtualBone extra;
    extra.sourceBone = fixture.Intern("root");
    extra.targetBone = mesh.bones.bones[1].name;
    extra.name = fixture.Intern("VB extra");
    REQUIRE(skeleton.virtualBones.TryPushBack(extra));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    SkeletonDiagnostic failure;
    auto built = BuildPoseSkeleton(mesh, skeleton, bones, report, &failure);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::CapacityExceeded);
    CHECK(failure.code == AssetDiagnosticCode::InvalidSkeletonData);
    CHECK(failure.issue == SkeletonIssue::TooManyBones);
    CHECK(bones.BoneCount() == 0);
    skeleton.virtualBones.Clear();
    REQUIRE(BuildPoseSkeleton(mesh, skeleton, bones, report));
    CHECK(bones.BoneCount() == MeshMaxBones);
}

// 본별 블렌드 프로필은 메시의 본 번호 순서다. 적지 않은 본은 1이고, 가상 본도 적을 수 있고, 메시에
// 없는 본은 건너뛴다.
TEST(PoseSkeleton_BlendProfiles) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready && assets.AddVirtual(fixture, "spine", "hand", "VB hand"));
    REQUIRE(assets.AddProfile(fixture, "Fast", BoneBlendProfileMode::TimeFactor, "ARM", 0.5f));
    REQUIRE(
        assets.AddProfile(fixture, "Soft", BoneBlendProfileMode::WeightFactor, "VB hand", 2.0f));
    REQUIRE(assets.AddProfile(fixture, "Mask", BoneBlendProfileMode::BlendMask, "arm", 0.5f));
    REQUIRE(assets.AddProfile(fixture, "Tail", BoneBlendProfileMode::WeightFactor, "tail", 0.0f));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report));
    CHECK(report.warnings.IsEmpty() && bones.BoneCount() == 7);
    const auto scaleIs = [&](StringView name, usize bone, float expected) noexcept {
        const PoseBlendProfile* profile = bones.FindBlendProfile(fixture.Intern(name));
        if (profile == nullptr || profile->scales.Size() != bones.BoneCount()) {
            return false;
        }

        for (usize index = 0; index < profile->scales.Size(); ++index) {
            if (profile->scales[index] != (index == bone ? expected : 1.0f)) {
                return false;
            }
        }

        return true;
    };

    CHECK(scaleIs("fast", 4, 0.5f) && scaleIs("Soft", 6, 2.0f) && scaleIs("Tail", 0, 1.0f));
    CHECK(bones.FindBlendProfile(fixture.Intern("Fast"))->mode == BoneBlendProfileMode::TimeFactor);
    // 섞기 마스크는 컴포지션이 쓰지 못한다.
    CHECK(bones.FindBlendProfile(fixture.Intern("Mask")) == nullptr);
    CHECK(bones.FindBlendProfile(Name{}) == nullptr &&
          bones.FindBlendProfile(fixture.Intern("arm")) == nullptr);
}

// 할당 실패는 그 오류이고 out은 그대로다.
TEST(PoseSkeleton_AllocationFailure) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    REQUIRE(assets.AddVirtual(fixture, "spine", "hand", "VB spine_hand"));
    REQUIRE(assets.mesh.sockets.TryPushBack(MakeSocket(fixture, "lost", "nobone", true)));
    REQUIRE(assets.AddProfile(fixture, "Fast", BoneBlendProfileMode::TimeFactor, "arm", 0.5f));
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        test::NFailAllocator failing(fixture.allocator);
        PoseSkeleton bones(failing);
        PoseSkeletonReport report(failing);
        failing.FailOnAttempt(attempt);
        auto built = BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report);
        if (built) {
            CHECK(bones.BoneCount() == 7 && report.warnings.Size() == 1);
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(bones.BoneCount() == 0);
        ++failures;
    }

    CHECK(failures >= 10);
}

// 필요 본 시험 메시: root → a → b, root → c → d → e(늘 애니메이션 소켓), root → f(component 소켓).
struct ChainAssets {
    explicit ChainAssets(Fixture& fixture) noexcept
        : mesh(fixture.allocator), skeleton(fixture.allocator), bones(fixture.allocator),
          report(fixture.allocator) {
        const BoneSpec specs[] = {{"root", NoParentBone, At(0.0, 0.0, 0.0)},
                                  {"a", 0, At(1.0, 0.0, 0.0)},
                                  {"b", 1, At(1.0, 0.0, 0.0)},
                                  {"c", 0, At(0.0, 1.0, 0.0)},
                                  {"d", 3, At(0.0, 1.0, 0.0)},
                                  {"e", 4, At(0.0, 1.0, 0.0)},
                                  {"f", 0, At(0.0, 0.0, 1.0)}};
        ready = AddBones(fixture, specs, mesh.bones) && AddBones(fixture, specs, skeleton.bones) &&
                mesh.sockets.TryPushBack(MakeSocket(fixture, "s1", "e", true)) &&
                mesh.sockets.TryPushBack(MakeSocket(fixture, "s2", "f", false)) &&
                BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk();
    }

    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    PoseSkeletonReport report;
    bool ready = false;
};

// LOD 목록 + 늘 애니메이션 소켓 본 + 부모, component 목록의 나머지 소켓 본.
TEST(RequiredBones_LodAndSockets) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets assets(fixture);
    REQUIRE(assets.ready);
    const uint16 lod[] = {1, 1};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 3, 4, 5}));
    CHECK(SameList(required.Component(), {0, 1, 3, 4, 5, 6}));
    CHECK(required.Contains(4) && !required.Contains(2) && !required.Contains(6));
}

// 숨김 제거와 다시 들어오는 본(force 소켓·제거 뒤 추가·남은 자식의 부모).
TEST(RequiredBones_Exclusion) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets assets(fixture);
    REQUIRE(assets.ready);
    const uint16 lod[] = {1, 2};
    const uint16 extra[] = {6};
    const uint16 excluded[] = {2, 6, 5};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    input.extraBones = extra;
    input.excludedBones = excluded;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    // e(5)는 숨겼지만 늘 애니메이션 소켓이라 다시 들어오고, f(6)는 component 목록에만 있다.
    CHECK(SameList(required.Evaluate(), {0, 1, 3, 4, 5}));
    CHECK(SameList(required.Component(), {0, 1, 3, 4, 5, 6}));
    const uint16 after[] = {6};
    input.extraAfterExclusion = after;
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 3, 4, 5, 6}));
    // 숨긴 부모도 남은 자식이 있으면 부모 채우기로 다시 들어온다.
    const uint16 lodChild[] = {2};
    const uint16 hiddenParent[] = {1};
    RequiredBonesInput parentInput;
    parentInput.lodRequiredBones = lodChild;
    parentInput.excludedBones = hiddenParent;
    REQUIRE(BuildRequiredBones(assets.bones, parentInput, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 2, 3, 4, 5}));
}

// componentBones는 부모와 함께 component 목록에만 들어간다. 이미 평가하는 본은 그대로다.
TEST(RequiredBones_ComponentOnlyBones) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets assets(fixture);
    REQUIRE(assets.ready);
    const uint16 lod[] = {0};
    const uint16 componentBones[] = {2, 0, 2};
    const uint16 excluded[] = {1};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    RequiredBones without(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, without));
    CHECK(!without.Contains(1) && !without.Contains(2));

    input.componentBones = componentBones;
    // 숨긴 본도 component 변환은 채운다.
    input.excludedBones = excluded;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    CHECK(SameList(required.Evaluate(), {0, 3, 4, 5}));
    CHECK(SameList(required.Component(), {0, 1, 2, 3, 4, 5, 6}));
}

// 가상 본과 그 원본·대상이 평가 목록에 들어간다.
TEST(RequiredBones_VirtualBoneSources) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    REQUIRE(assets.AddVirtual(fixture, "pelvis", "hand", "VB pelvis_hand"));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report));
    const uint16 lod[] = {0};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(bones, input, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 2, 4, 5, 6}));
}

// 고른 본과 조상만 담고 소켓 본은 넣지 않는다. 가상 본이면 대상과 그 조상도 넣는다.
TEST(RequiredBones_BoneChains) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets chain(fixture);
    REQUIRE(chain.ready);
    RequiredBones required(fixture.allocator);
    const uint16 repeated[] = {2, 1, 2};
    REQUIRE(BuildBoneChains(chain.bones, repeated, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 2}) && SameList(required.Component(), {0, 1, 2}));
    REQUIRE(BuildBoneChains(chain.bones, {}, required));
    CHECK(required.Evaluate().IsEmpty() && required.Component().IsEmpty());

    // 가상 본 6번은 pelvis와 hand, 7번은 6번과 head를 잇는다.
    HumanAssets assets(fixture);
    REQUIRE(assets.ready && assets.AddVirtual(fixture, "pelvis", "hand", "VB hand") &&
            assets.AddVirtual(fixture, "VB hand", "head", "VB head"));
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report) &&
            bones.BoneCount() == 8);
    const uint16 first[] = {6};
    REQUIRE(BuildBoneChains(bones, first, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 2, 4, 5, 6}));
    const uint16 second[] = {7};
    REQUIRE(BuildBoneChains(bones, second, required));
    CHECK(SameList(required.Evaluate(), {0, 1, 2, 3, 4, 5, 6, 7}));

    const uint16 outside[] = {0, 8};
    auto built = BuildBoneChains(bones, outside, required);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::InvalidArgument);
    CHECK(required.Evaluate().Size() == 8);
}

// 표시한 본만 남긴다. 용량이 충분하면 할당하지 않고, 표시가 없으면 빈 목록이다.
TEST(RequiredBones_Filter) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    HumanAssets assets(fixture);
    REQUIRE(assets.ready);
    PoseSkeleton bones(fixture.allocator);
    PoseSkeletonReport report(fixture.allocator);
    REQUIRE(BuildPoseSkeleton(assets.mesh, assets.skeleton, bones, report));
    const uint16 all[] = {2, 3, 4};
    RequiredBones source(fixture.allocator);
    REQUIRE(BuildBoneChains(bones, all, source));
    Array<uint8> marks(fixture.allocator);
    REQUIRE(marks.TryResize(bones.BoneCount()));
    for (uint8& mark : marks) {
        mark = 0;
    }

    // 5번은 source에 없으므로 표시해도 들어가지 않는다. 4번은 그 부모다.
    for (const uint16 bone : {0, 1, 2, 4, 5}) {
        marks[bone] = 1;
    }

    NFailAllocator allocator(fixture.allocator);
    RequiredBones kept(allocator);
    REQUIRE(FilterRequiredBones(source, marks.View(), kept));
    CHECK(SameList(kept.Evaluate(), {0, 1, 2, 4}) && SameList(kept.Component(), {0, 1, 2, 4}));
    CHECK(kept.Contains(4) && !kept.Contains(3) && allocator.Attempts() > 0);
    for (uint8& mark : marks) {
        mark = 0;
    }

    const uint64 before = allocator.Attempts();
    REQUIRE(FilterRequiredBones(source, marks.View(), kept));
    CHECK(kept.Evaluate().IsEmpty() && kept.Component().IsEmpty());
    CHECK(allocator.Attempts() == before);
}

// 범위 밖 번호는 다섯 입력 어디서든 InvalidArgument이고 out은 그대로다.
TEST(RequiredBones_OutOfRange) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets assets(fixture);
    REQUIRE(assets.ready);
    const uint16 lod[] = {1};
    RequiredBonesInput valid;
    valid.lodRequiredBones = lod;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, valid, required));
    const uint16 bad[] = {3, 7};
    for (uint32 slot = 0; slot < 5; ++slot) {
        RequiredBonesInput input = valid;
        Span<const uint16>* spans[] = {&input.lodRequiredBones, &input.extraBones,
                                       &input.excludedBones, &input.extraAfterExclusion,
                                       &input.componentBones};
        *spans[slot] = bad;
        auto built = BuildRequiredBones(assets.bones, input, required);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(SameList(required.Evaluate(), {0, 1, 3, 4, 5}));
    }
}

// pose: Reset은 전체 기준 local, ResetToReferencePose는 목록만, FillComponentSpace는 목록만.
TEST(Pose_ResetAndComponentSpace) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets assets(fixture);
    REQUIRE(assets.ready);
    Pose pose(fixture.allocator);
    REQUIRE(pose.Reset(assets.bones));
    REQUIRE(pose.Local().Size() == 7);
    for (uint32 bone = 0; bone < 7; ++bone) {
        CHECK(NearTransform(pose.Local()[bone], assets.bones.ReferenceLocal()[bone]));
    }

    const Transform3f marker(Quat::Identity(), Vec3::Splat(99.0f), Vec3::One());
    for (Transform3f& value : pose.Local()) {
        value = marker;
    }

    const uint16 listed[] = {0, 3};
    ResetToReferencePose(assets.bones, listed, pose.Local());
    CHECK(NearTransform(pose.Local()[3], assets.bones.ReferenceLocal()[3]));
    CHECK(NearTransform(pose.Local()[4], marker));
    REQUIRE(pose.Reset(assets.bones));
    Array<Transform3f> component(fixture.allocator);
    REQUIRE(component.TryResize(7));
    for (Transform3f& value : component) {
        value = marker;
    }

    const uint16 chain[] = {0, 3, 4, 5};
    FillComponentSpace(assets.bones, pose.Local(), chain, component.View());
    CHECK(NearVector(component[5].translation, Vec3(0.0f, 3.0f, 0.0f)));
    CHECK(NearTransform(component[4], assets.bones.ReferenceComponent()[4]));
    CHECK(NearTransform(component[1], marker));
    // 비force 소켓 본(f = 6)은 평가 목록 밖이라 기준 local 그대로이고, component 목록으로 채우면
    // 기준 component가 된다.
    const uint16 lod[] = {1};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    REQUIRE(!required.Contains(6));
    REQUIRE(pose.Reset(assets.bones));
    FillComponentSpace(assets.bones, pose.Local(), required.Component(), component.View());
    CHECK(NearTransform(pose.Local()[6], assets.bones.ReferenceLocal()[6]));
    CHECK(NearTransform(component[6], assets.bones.ReferenceComponent()[6]));
}

// component 채우기는 성분별 합성이다(비균일 scale + 회전 계층 — UE와 같은 결과, 음수 scale).
TEST(Pose_ComponentSpaceNonUniformScale) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ChainAssets assets(fixture);
    REQUIRE(assets.ready);
    Pose pose(fixture.allocator);
    REQUIRE(pose.Reset(assets.bones));
    pose.Local()[3] = Transform3f(Quat::Identity(), Vec3(0.0f, 1.0f, 0.0f), Vec3(1.0f, 3.0f, 1.0f));
    pose.Local()[4] = Transform3f(Quat::FromUnitAxisAngle(Vec3::Up(), math::Pi<float> / 4.0f),
                                  Vec3(0.0f, 2.0f, 0.0f), Vec3::One());
    pose.Local()[5] =
        Transform3f(Quat::Identity(), Vec3(1.0f, 0.0f, 0.0f), Vec3(-1.0f, 1.0f, 1.0f));
    Array<Transform3f> component(fixture.allocator);
    REQUIRE(component.TryResize(7));
    const uint16 chain[] = {0, 3, 4, 5};
    FillComponentSpace(assets.bones, pose.Local(), chain, component.View());
    // d: c(scale y 3) 아래 이동 (0, 2, 0) → (0, 7, 0), 회전 yaw 45, scale (1, 3, 1).
    CHECK(NearVector(component[4].translation, Vec3(0.0f, 7.0f, 0.0f)));
    CHECK(NearVector(component[4].scale, Vec3(1.0f, 3.0f, 1.0f)));
    // e: 음수 scale 행렬 경로. M 행 = (−c, −s, 0), (−3s, 3c, 0), (0, 0, 1) → 단위 길이 → 부호
    // (−1, +1, +1) → 회전 yaw 45, 원점 = (c, s, 0) + (0, 7, 0)(손 계산 — c = s = √½).
    const float half = math::Sqrt(0.5f);
    CHECK(NearVector(component[5].translation, Vec3(half, 7.0f + half, 0.0f)));
    CHECK(NearVector(component[5].scale, Vec3(-1.0f, 3.0f, 1.0f)));
    CHECK(SameRotation(component[5].rotation,
                       Quat::FromUnitAxisAngle(Vec3::Up(), math::Pi<float> / 4.0f)));
}

} // namespace pose_skeleton_tests_file
} // namespace rocks::test
