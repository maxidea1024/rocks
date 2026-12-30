#include <Animation/Skeleton.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/MorphTargetWeights.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AnimationRuntime/SkinningMatrices.h>
#include <AnimationRuntime/SkinningMatrixHistory.h>
#include <AnimationRuntime/SocketTransform.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedMorphTarget.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <string.h>

// AR6 시험이다(Docs/Design/AnimationRuntime 9.4절): 소켓 변환·skinning 행렬·이전 프레임·morph
// 가중치.
namespace rocks::test {
namespace skinning_output_tests_file {

constexpr float Tolerance = 1.0e-4f;
// 메시 본: root → arm → hand, root → leg. 기준 pose는 이동만이다.
constexpr uint32 Root = 0;
constexpr uint32 Arm = 1;
constexpr uint32 Hand = 2;
constexpr uint32 Leg = 3;
constexpr uint32 BoneCount = 4;

bool NearValue(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

bool NearVector(const Vec3& a, const Vec3& b) noexcept {
    return NearValue(a.x, b.x) && NearValue(a.y, b.y) && NearValue(a.z, b.z);
}

// 셰이더와 같은 식으로 점을 옮긴다(dot(float4(p, 1), c_i)).
Vec3 SkinPoint(const SkinningMatrix& matrix, const Vec3& point) noexcept {
    float result[SkinningMatrixColumns] = {};
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        const float* c = matrix.columns[column];
        result[column] = point.x * c[0] + point.y * c[1] + point.z * c[2] + c[3];
    }

    return Vec3(result[0], result[1], result[2]);
}

bool IsIdentity(const SkinningMatrix& matrix) noexcept {
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        for (int row = 0; row < SkinningMatrixColumnFloats; ++row) {
            if (!NearValue(matrix.columns[column][row], row == column ? 1.0f : 0.0f)) {
                return false;
            }
        }
    }

    return true;
}

struct SkinAssets {
    SkinAssets() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator),
          inverseBind(allocator), component(allocator) {
        const Vec3d offsets[BoneCount] = {Vec3d::Zero(), Vec3d(10.0, 0.0, 0.0),
                                          Vec3d(5.0, 0.0, 0.0), Vec3d(0.0, 0.0, -20.0)};
        const int32 parents[BoneCount] = {-1, 0, 1, 0};
        const char* boneNames[BoneCount] = {"root", "arm", "hand", "leg"};
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        for (uint32 bone = 0; ready && bone < BoneCount; ++bone) {
            ready = AddBone(boneNames[bone], parents[bone], offsets[bone]);
        }

        BoneSocket grip;
        grip.name = Intern("grip");
        grip.boneName = Intern("hand");
        grip.relativeLocation = Vec3d(1.0, 0.0, 0.0);
        BoneSocket lost = grip;
        lost.name = Intern("lost");
        lost.boneName = Intern("nobone");
        PoseSkeletonReport report(allocator);
        ready = ready && mesh.sockets.TryPushBack(grip).IsOk() &&
                skeleton.sockets.TryPushBack(lost).IsOk() &&
                BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk() &&
                bones.RawBoneCount() == BoneCount && bones.Sockets().Size() == 2;
        // InvBind(b) = 기준 component 이동의 역(이동만).
        ready = ready && inverseBind.TryResize(BoneCount * SkinnedInverseBindMatrixBytes).IsOk() &&
                component.TryResize(bones.BoneCount()).IsOk();
        for (uint32 bone = 0; ready && bone < BoneCount; ++bone) {
            Mat4 matrix = Mat4::Identity();
            const Vec3 translation = bones.ReferenceComponent()[bone].translation;
            matrix.m[12] = -translation.x;
            matrix.m[13] = -translation.y;
            matrix.m[14] = -translation.z;
            memcpy(inverseBind.Data() + bone * SkinnedInverseBindMatrixBytes, matrix.m,
                   SkinnedInverseBindMatrixBytes);
        }

        ResetComponent();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView text, int32 parent, const Vec3d& offset) noexcept {
        BoneHierarchy* hierarchies[] = {&mesh.bones, &skeleton.bones};
        for (BoneHierarchy* hierarchy : hierarchies) {
            BoneInfo bone(allocator);
            bone.name = Intern(text);
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), offset, Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    void ResetComponent() noexcept {
        for (usize bone = 0; bone < component.Size(); ++bone) {
            component[bone] = bones.ReferenceComponent()[bone];
        }
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    Array<uint8> inverseBind;
    Array<Transform3f> component;
    bool ready = false;
};

// 소켓: 본에 붙은 소켓은 local × 본, 본 없는 소켓은 항등.
TEST(SkinningOutput_Socket) {
    SkinAssets assets;
    REQUIRE(assets.ready);
    const Transform3f grip = SocketComponentTransform(assets.bones, assets.component.View(), 0);
    CHECK(NearVector(grip.translation, Vec3(16.0f, 0.0f, 0.0f)));
    assets.component[Hand] = Transform3f(Quat::FromUnitAxisAngle(Vec3::Up(), math::HalfPi<float>),
                                         Vec3(15.0f, 0.0f, 0.0f), Vec3::Splat(2.0f));
    const Transform3f moved = SocketComponentTransform(assets.bones, assets.component.View(), 0);
    CHECK(NearVector(moved.translation,
                     assets.component[Hand].TransformPoint(Vec3(1.0f, 0.0f, 0.0f))));
    CHECK(NearVector(moved.scale, Vec3::Splat(2.0f)));
    const Transform3f lost = SocketComponentTransform(assets.bones, assets.component.View(), 1);
    CHECK(NearVector(lost.translation, Vec3::Zero()) && NearVector(lost.scale, Vec3::One()));
}

// 기준 pose면 항등, 움직인 본은 C(p − 기준), bone map 순서, 열 배치.
TEST(SkinningOutput_Matrices) {
    SkinAssets assets;
    REQUIRE(assets.ready);
    const uint16 allBones[] = {Root, Arm, Hand, Leg};
    SkinningMatrix out[BoneCount];
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(allBones, BoneCount), {},
                            Span<SkinningMatrix>(out, BoneCount));
    for (const SkinningMatrix& matrix : out) {
        CHECK(IsIdentity(matrix));
    }

    assets.component[Arm] = Transform3f(Quat::FromUnitAxisAngle(Vec3::Up(), math::HalfPi<float>),
                                        Vec3(10.0f, 3.0f, 0.0f), Vec3::Splat(2.0f));
    const uint16 partial[] = {Leg, Arm};
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(partial, 2), {}, Span<SkinningMatrix>(out, 2));
    CHECK(IsIdentity(out[0]));
    const Vec3 point(11.0f, 1.0f, 2.0f);
    const Vec3 expected = assets.component[Arm].TransformPoint(point - Vec3(10.0f, 0.0f, 0.0f));
    CHECK(NearVector(SkinPoint(out[1], point), expected));
    CHECK(NearVector(SkinPoint(out[1], Vec3(10.0f, 0.0f, 0.0f)), Vec3(10.0f, 3.0f, 0.0f)));

    // 열 배치: 이동만 한 본은 c0 = (1, 0, 0, 0), c1 = (0, 1, 0, 0), c2 = (0, 0, 1, 5).
    assets.component[Leg].translation = Vec3(0.0f, 0.0f, -15.0f);
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(partial, 1), {}, Span<SkinningMatrix>(out, 1));
    const float layout[SkinningMatrixColumns][SkinningMatrixColumnFloats] = {
        {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 5.0f}};
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        for (int row = 0; row < SkinningMatrixColumnFloats; ++row) {
            CHECK(NearValue(out[0].columns[column][row], layout[column][row]));
        }
    }
}

// 숨은 본은 가장 가까운 보이는 조상 위치로 접힌다(크기 0). 루트는 숨어도 그대로다.
TEST(SkinningOutput_Visibility) {
    SkinAssets assets;
    REQUIRE(assets.ready);
    assets.component[Root].translation = Vec3(0.0f, 0.0f, 7.0f);
    assets.component[Arm].translation = Vec3(10.0f, 4.0f, 7.0f);
    BoneVisibility visibility[BoneCount] = {BoneVisibility::Visible, BoneVisibility::Visible,
                                            BoneVisibility::ExplicitlyHidden,
                                            BoneVisibility::Visible};
    const uint16 map[] = {Hand, Arm, Root};
    SkinningMatrix out[3];
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(map, 3),
                            Span<const BoneVisibility>(visibility, BoneCount),
                            Span<SkinningMatrix>(out, 3));
    CHECK(NearVector(SkinPoint(out[0], Vec3(15.0f, 2.0f, 9.0f)), Vec3(10.0f, 4.0f, 7.0f)));
    CHECK(NearVector(SkinPoint(out[0], Vec3::Zero()), Vec3(10.0f, 4.0f, 7.0f)));
    CHECK(NearVector(SkinPoint(out[1], Vec3(10.0f, 0.0f, 0.0f)), Vec3(10.0f, 4.0f, 7.0f)));

    // 부모도 숨으면 조상(루트) 위치, 루트가 숨으면 그대로 움직인다.
    visibility[Arm] = BoneVisibility::HiddenByParent;
    visibility[Hand] = BoneVisibility::HiddenByParent;
    visibility[Root] = BoneVisibility::ExplicitlyHidden;
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(map, 3),
                            Span<const BoneVisibility>(visibility, BoneCount),
                            Span<SkinningMatrix>(out, 3));
    CHECK(NearVector(SkinPoint(out[0], Vec3(15.0f, 0.0f, 0.0f)), Vec3(0.0f, 0.0f, 7.0f)));
    CHECK(NearVector(SkinPoint(out[1], Vec3(1.0f, 2.0f, 3.0f)), Vec3(0.0f, 0.0f, 7.0f)));
    CHECK(NearVector(SkinPoint(out[2], Vec3(1.0f, 2.0f, 3.0f)), Vec3(1.0f, 2.0f, 10.0f)));
}

SkinningMatrix Filled(float value) noexcept {
    SkinningMatrix matrix;
    matrix.columns[0][3] = value;
    return matrix;
}

constexpr uint64 LayoutA = 1;
constexpr uint64 LayoutB = 2;

// 한 프레임: BeginFrame → 현재를 value로 → EndFrame.
bool RunFrame(SkinningMatrixHistory& history, uint32 count, uint64 layout, uint64 frame,
              float value) noexcept {
    if (!history.BeginFrame(count, layout, frame)) {
        return false;
    }

    for (SkinningMatrix& matrix : history.Current()) {
        matrix = Filled(value);
    }

    history.EndFrame();
    return true;
}

float PreviousValue(const SkinningMatrixHistory& history) noexcept {
    return history.Previous()[0].columns[0][3];
}

// 이력: 이어지는 프레임만 이전을 쓴다. 첫 프레임·본 수·layoutKey·건너뛴 프레임·무효 요청이면 이전 =
// 현재.
TEST(SkinningOutput_History) {
    SystemAllocator system;
    SkinningMatrixHistory history(system);
    REQUIRE(RunFrame(history, 2, LayoutA, 10, 1.0f));
    CHECK(history.Previous().Size() == 2 && PreviousValue(history) == 1.0f);
    REQUIRE(RunFrame(history, 2, LayoutA, 11, 2.0f));
    CHECK(PreviousValue(history) == 1.0f && history.Current()[1].columns[0][3] == 2.0f);
    // 늘어남·줄어듦.
    REQUIRE(RunFrame(history, 3, LayoutA, 12, 3.0f));
    CHECK(history.Previous().Size() == 3 && PreviousValue(history) == 3.0f);
    REQUIRE(RunFrame(history, 2, LayoutA, 13, 4.0f));
    CHECK(history.Previous().Size() == 2 && PreviousValue(history) == 4.0f);
    REQUIRE(RunFrame(history, 2, LayoutA, 14, 5.0f));
    CHECK(PreviousValue(history) == 4.0f);
    // 같은 본 수의 다른 배치(LOD 바꿈), 건너뛴 프레임.
    REQUIRE(RunFrame(history, 2, LayoutB, 15, 6.0f));
    CHECK(PreviousValue(history) == 6.0f);
    REQUIRE(RunFrame(history, 2, LayoutB, 17, 7.0f));
    CHECK(PreviousValue(history) == 7.0f);
    // BeginFrame 전·뒤 무효 요청, 그다음 프레임은 다시 이어진다.
    history.InvalidatePrevious();
    REQUIRE(RunFrame(history, 2, LayoutB, 18, 8.0f));
    CHECK(PreviousValue(history) == 8.0f);
    REQUIRE(history.BeginFrame(2, LayoutB, 19));
    history.InvalidatePrevious();
    for (SkinningMatrix& matrix : history.Current()) {
        matrix = Filled(9.0f);
    }

    history.EndFrame();
    CHECK(PreviousValue(history) == 9.0f);
    REQUIRE(RunFrame(history, 2, LayoutB, 20, 10.0f));
    CHECK(PreviousValue(history) == 9.0f);
}

// 이전 다시 쓰기(UE UpdatePrevious): 이어지지 않는 프레임(첫·건너뜀·본 수 바뀜)에도 쓴 값이
// 이전으로 남는다, 무효 요청이 있으면 빈 Span이고 이전 = 현재, 다음 프레임은 다시 이어진다.
TEST(SkinningOutput_HistoryRewritePrevious) {
    SystemAllocator system;
    SkinningMatrixHistory history(system);
    REQUIRE(history.BeginFrame(2, LayoutA, 1));
    Span<SkinningMatrix> previous = history.RewritePrevious();
    REQUIRE(previous.Size() == 2);
    for (SkinningMatrix& matrix : previous) {
        matrix = Filled(-1.0f);
    }

    for (SkinningMatrix& matrix : history.Current()) {
        matrix = Filled(1.0f);
    }

    history.EndFrame();
    CHECK(PreviousValue(history) == -1.0f && history.Current()[0].columns[0][3] == 1.0f);
    // 본 수가 바뀐 프레임도 다시 쓴 길이는 현재 길이다.
    REQUIRE(history.BeginFrame(3, LayoutA, 5));
    previous = history.RewritePrevious();
    REQUIRE(previous.Size() == 3);
    for (SkinningMatrix& matrix : previous) {
        matrix = Filled(-2.0f);
    }

    for (SkinningMatrix& matrix : history.Current()) {
        matrix = Filled(2.0f);
    }

    history.EndFrame();
    CHECK(history.Previous().Size() == 3 && PreviousValue(history) == -2.0f);
    // 무효 요청이 이긴다.
    history.InvalidatePrevious();
    REQUIRE(history.BeginFrame(3, LayoutA, 6));
    CHECK(history.RewritePrevious().IsEmpty());
    for (SkinningMatrix& matrix : history.Current()) {
        matrix = Filled(3.0f);
    }

    history.EndFrame();
    CHECK(PreviousValue(history) == 3.0f);
    REQUIRE(RunFrame(history, 3, LayoutA, 7, 4.0f));
    CHECK(PreviousValue(history) == 3.0f);
}

// 같은 프레임 다시 열기: 이번 이전이 현재 복사였으면 다시 쓴 현재로 다시 채운다, 이어진 이전은
// 그대로, 끝낸 뒤 무효 요청은 다시 연 프레임에 적용된다, Clear는 둘을 비우고 다음 이전 = 현재.
TEST(SkinningOutput_HistoryReopen) {
    SystemAllocator system;
    SkinningMatrixHistory history(system);
    auto rewrite = [&](float value) noexcept {
        history.ReopenFrame();
        for (SkinningMatrix& matrix : history.Current()) {
            matrix = Filled(value);
        }

        history.EndFrame();
    };
    CHECK(!history.IsPreviousCopied());
    REQUIRE(RunFrame(history, 2, LayoutA, 1, 1.0f));
    CHECK(history.IsPreviousCopied());
    rewrite(2.0f);
    CHECK(PreviousValue(history) == 2.0f && history.IsPreviousCopied());
    REQUIRE(RunFrame(history, 2, LayoutA, 2, 3.0f));
    CHECK(!history.IsPreviousCopied());
    rewrite(4.0f);
    CHECK(PreviousValue(history) == 2.0f && history.Current()[0].columns[0][3] == 4.0f);
    history.InvalidatePrevious();
    rewrite(5.0f);
    CHECK(PreviousValue(history) == 5.0f);
    REQUIRE(RunFrame(history, 2, LayoutA, 3, 6.0f));
    CHECK(PreviousValue(history) == 5.0f);
    history.Clear();
    CHECK(history.Current().IsEmpty() && history.Previous().IsEmpty());
    REQUIRE(RunFrame(history, 2, LayoutA, 4, 7.0f));
    CHECK(PreviousValue(history) == 7.0f);
}

// 두 배열 각각의 할당 실패면 현재·이전·표지가 그대로다.
TEST(SkinningOutput_HistoryFailure) {
    SystemAllocator system;
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        NFailAllocator failing(system);
        SkinningMatrixHistory history(failing);
        REQUIRE(RunFrame(history, 2, LayoutA, 1, 1.0f));
        REQUIRE(RunFrame(history, 2, LayoutA, 2, 2.0f));
        failing.FailOnAttempt(attempt);
        CHECK(!history.BeginFrame(64, LayoutA, 3));
        CHECK(history.Current().Size() == 2 && history.Current()[0].columns[0][3] == 2.0f &&
              PreviousValue(history) == 1.0f);
        failing.DisableFailure();
        // 실패는 프레임을 지나지 않았다: 3번 프레임은 이어진다.
        REQUIRE(RunFrame(history, 2, LayoutA, 3, 3.0f));
        CHECK(PreviousValue(history) == 2.0f);
    }
}

// 회전·크기가 있는 inverse bind, 회전·크기가 있는 부모 아래 숨은 본.
TEST(SkinningOutput_RotatedBind) {
    SkinAssets assets;
    REQUIRE(assets.ready);
    const Transform3f bind(Quat::FromUnitAxisAngle(Vec3::Forward(), 0.5f), Vec3(10.0f, 1.0f, 2.0f),
                           Vec3(1.0f, 2.0f, 0.5f));
    auto inverted = bind.ToMatrix().TryInverse();
    REQUIRE(inverted);
    memcpy(assets.inverseBind.Data() + Arm * SkinnedInverseBindMatrixBytes, inverted.Value().m,
           SkinnedInverseBindMatrixBytes);
    // 기준 = bind면 항등.
    assets.component[Arm] = bind;
    const uint16 map[] = {Arm, Hand};
    SkinningMatrix out[2];
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(map, 1), {}, Span<SkinningMatrix>(out, 1));
    CHECK(IsIdentity(out[0]));
    // 움직이면 bind 공간 점이 새 변환을 따른다.
    assets.component[Arm] = Transform3f(Quat::FromUnitAxisAngle(Vec3::Up(), 1.0f),
                                        Vec3(3.0f, 4.0f, 5.0f), Vec3::Splat(1.5f));
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(map, 1), {}, Span<SkinningMatrix>(out, 1));
    const Vec3 local(1.0f, -2.0f, 0.5f);
    CHECK(NearVector(SkinPoint(out[0], bind.TransformPoint(local)),
                     assets.component[Arm].TransformPoint(local)));
    // 회전·크기가 있는 부모(Arm) 아래 숨은 Hand는 Arm 이동으로만 접힌다.
    const BoneVisibility visibility[BoneCount] = {BoneVisibility::Visible, BoneVisibility::Visible,
                                                  BoneVisibility::ExplicitlyHidden,
                                                  BoneVisibility::Visible};
    ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                            Span<const uint16>(map, 2),
                            Span<const BoneVisibility>(visibility, BoneCount),
                            Span<SkinningMatrix>(out, 2));
    CHECK(NearVector(SkinPoint(out[1], Vec3(20.0f, -3.0f, 1.0f)), Vec3(3.0f, 4.0f, 5.0f)));
    CHECK(NearVector(SkinPoint(out[1], Vec3(15.0f, 0.0f, 0.0f)), Vec3(3.0f, 4.0f, 5.0f)));
}

// LOD가 바뀐 프레임의 이전 행렬: 두 배치에 있는 본은 지난 값을 옮기고, 앞 배치에 없는 본은 그
// 배치에 있는 가장 가까운 조상을 따라 움직인다.
TEST(SkinningOutput_RemapPrevious) {
    SkinAssets assets;
    REQUIRE(assets.ready);
    const auto compute = [&](Span<const uint16> map, Span<const BoneVisibility> visibility,
                             Span<SkinningMatrix> out) noexcept {
        ComputeSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                map, visibility, out);
    };
    const auto isSame = [](const SkinningMatrix& a, const SkinningMatrix& b) noexcept {
        return memcmp(&a, &b, sizeof(a)) == 0;
    };
    const uint16 all[] = {Root, Arm, Hand, Leg};
    const uint16 coarse[] = {Root, Arm};
    // 지난 프레임: 팔을 돌려 옮겼다.
    const Transform3f formerArm(Quat::FromUnitAxisAngle(Vec3::Up(), 0.5f), Vec3(10.0f, 3.0f, 0.0f),
                                Vec3::Splat(2.0f));
    assets.component[Arm] = formerArm;
    assets.component[Leg].translation = Vec3(0.0f, 7.0f, -20.0f);
    SkinningMatrix fineBefore[BoneCount];
    SkinningMatrix coarseBefore[2];
    compute(all, {}, fineBefore);
    compute(coarse, {}, coarseBefore);
    // 이번 프레임: 팔과 손이 따로 움직였다.
    const Transform3f arm(Quat::FromUnitAxisAngle(Vec3::Forward(), -0.25f), Vec3(12.0f, 0.0f, 1.0f),
                          Vec3::One());
    assets.component[Arm] = arm;
    assets.component[Hand].translation = Vec3(18.0f, 1.0f, 2.0f);
    SkinningMatrix fine[BoneCount];
    compute(all, {}, fine);

    // 거칠어진다: 모두 앞 배치에 있다. 자리는 번호가 아니라 본으로 찾는다.
    const uint16 sparse[] = {Arm, Leg};
    SkinningMatrix now[2];
    SkinningMatrix previous[BoneCount];
    compute(sparse, {}, now);
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  sparse, {}, now, {all, fineBefore},
                                  Span<SkinningMatrix>(previous, 2));
    CHECK(isSame(previous[0], fineBefore[Arm]) && isSame(previous[1], fineBefore[Leg]));

    // 고와진다: 손은 팔을, 다리는 루트를 따라왔다.
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  all, {}, fine, {coarse, coarseBefore}, previous);
    CHECK(isSame(previous[Root], coarseBefore[0]) && isSame(previous[Arm], coarseBefore[1]));
    // 손의 정점이 지금 있는 곳을 팔의 공간으로 보내고, 팔의 지난 자리로 되돌린다.
    const Vec3 point(16.0f, -1.0f, 0.5f);
    const Result<Vec3> inArm = arm.TryInverseTransformPoint(SkinPoint(fine[Hand], point));
    REQUIRE(inArm);
    const Vec3 formerPoint = formerArm.TransformPoint(inArm.Value());
    CHECK(NearVector(SkinPoint(previous[Hand], point), formerPoint));
    CHECK(NearVector(SkinPoint(previous[Leg], point), SkinPoint(fine[Leg], point)));

    // 새 배치에 조상이 없어도 같다.
    const uint16 handOnly[] = {Hand};
    compute(handOnly, {}, Span<SkinningMatrix>(now, 1));
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  handOnly, {}, Span<const SkinningMatrix>(now, 1),
                                  {coarse, coarseBefore}, Span<SkinningMatrix>(previous, 1));
    CHECK(NearVector(SkinPoint(previous[0], point), formerPoint));

    // 앞 배치에 조상이 하나도 없다.
    const uint16 legOnly[] = {Leg};
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  handOnly, {}, Span<const SkinningMatrix>(now, 1),
                                  {legOnly, Span<const SkinningMatrix>(fineBefore, 1)},
                                  Span<SkinningMatrix>(previous, 1));
    CHECK(isSame(previous[0], now[0]));

    // 조상을 숨겼거나 크기가 0이면 뒤집을 수 없다.
    const BoneVisibility hidden[BoneCount] = {BoneVisibility::Visible,
                                              BoneVisibility::ExplicitlyHidden,
                                              BoneVisibility::Visible, BoneVisibility::Visible};
    compute(handOnly, hidden, Span<SkinningMatrix>(now, 1));
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  handOnly, hidden, Span<const SkinningMatrix>(now, 1),
                                  {coarse, coarseBefore}, Span<SkinningMatrix>(previous, 1));
    CHECK(isSame(previous[0], now[0]));
    assets.component[Arm].scale = Vec3::Zero();
    compute(handOnly, {}, Span<SkinningMatrix>(now, 1));
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  handOnly, {}, Span<const SkinningMatrix>(now, 1),
                                  {coarse, coarseBefore}, Span<SkinningMatrix>(previous, 1));
    CHECK(isSame(previous[0], now[0]));

    // 한 축만 0이고 기준 자세가 돌아가 있으면 반올림 때문에 행렬식이 0이 아니다. 그래도 뒤집지
    // 않는다. 고르게 작은 본은 뒤집는다.
    const Transform3f tilted(
        Quat::FromUnitAxisAngle(Vec3(1.0f, 2.0f, 3.0f) / math::Sqrt(14.0f), 0.7f), Vec3::Zero(),
        Vec3::One());
    memcpy(assets.inverseBind.Data() + Arm * SkinnedInverseBindMatrixBytes, tilted.ToMatrix().m,
           SkinnedInverseBindMatrixBytes);
    assets.component[Arm].scale = Vec3(1.0f, 1.0f, 0.0f);
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  handOnly, {}, Span<const SkinningMatrix>(now, 1),
                                  {coarse, coarseBefore}, Span<SkinningMatrix>(previous, 1));
    CHECK(isSame(previous[0], now[0]));
    assets.component[Arm].scale = Vec3::Splat(0.001f);
    RemapPreviousSkinningMatrices(assets.bones, assets.component.View(), assets.inverseBind.View(),
                                  handOnly, {}, Span<const SkinningMatrix>(now, 1),
                                  {coarse, coarseBefore}, Span<SkinningMatrix>(previous, 1));
    CHECK(!isSame(previous[0], now[0]));
}

// morph: driven 표, morph 아닌 target, 커브 없는 target, 문턱, clamp, 음수.
TEST(SkinningOutput_MorphWeights) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize(NamePoolConfig{}));
    auto intern = [&](StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    };

    SkinnedMorphTarget targets[5];
    targets[0].name = intern("Smile");
    targets[1].name = intern("Blink");
    targets[2].name = intern("Frown");
    targets[3].name = intern("Brow");
    targets[4].name = intern("Jaw");
    const Name morphCurves[] = {intern("Smile"), intern("Blink"), intern("Frown"), intern("Brow"),
                                intern("Ghost")};
    bool driven[5] = {};
    MarkMorphDrivenTargets(Span<const SkinnedMorphTarget>(targets, 5),
                           Span<const Name>(morphCurves, 5), Span<bool>(driven, 5));
    CHECK(driven[0] && driven[1] && driven[2] && driven[3] && !driven[4]);
    CurveSet curves(allocator);
    REQUIRE(curves.TrySet(intern("Smile"), 0.5f) && curves.TrySet(intern("Blink"), 9.0f) &&
            curves.TrySet(intern("Frown"), MorphTargetMinBlendWeight) &&
            curves.TrySet(intern("Ghost"), 1.0f) && curves.TrySet(intern("Jaw"), 1.0f));
    float weights[5] = {7.0f, 7.0f, 7.0f, 7.0f, 7.0f};
    ComputeMorphTargetWeights(curves, Span<const SkinnedMorphTarget>(targets, 5),
                              Span<const bool>(driven, 5), MorphTargetDefaultMaxBlendWeight,
                              Span<float>(weights, 5));
    CHECK(weights[0] == 0.5f && weights[1] == MorphTargetDefaultMaxBlendWeight &&
          weights[2] == 0.0f && weights[3] == 0.0f && weights[4] == 0.0f);

    REQUIRE(curves.TrySet(intern("Smile"), -8.0f));
    ComputeMorphTargetWeights(curves, Span<const SkinnedMorphTarget>(targets, 5),
                              Span<const bool>(driven, 5), 2.0f, Span<float>(weights, 5));
    CHECK(weights[0] == -2.0f && weights[1] == 2.0f);

    // 빈 morphCurves면 아무것도 driven이 아니다.
    MarkMorphDrivenTargets(Span<const SkinnedMorphTarget>(targets, 5), Span<const Name>(),
                           Span<bool>(driven, 5));
    ComputeMorphTargetWeights(curves, Span<const SkinnedMorphTarget>(targets, 5),
                              Span<const bool>(driven, 5), 2.0f, Span<float>(weights, 5));
    CHECK(weights[0] == 0.0f && weights[1] == 0.0f && !driven[0]);
}

} // namespace skinning_output_tests_file
} // namespace rocks::test
