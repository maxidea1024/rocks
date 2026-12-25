#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR4a 시험이다(Docs/Design/AnimationRuntime 7.5절): 섞기·본별 가중·additive 만들기·적용.
namespace rocks::test {
namespace pose_blend_tests_file {

constexpr float Tolerance = 1.0e-4f;
constexpr float HalfPi = math::Pi<float> / 2.0f;

bool NearVector(const Vec3& a, const Vec3& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance);
}

// 성분까지 같은지(부호 포함)다.
bool NearQuat(const Quat& a, const Quat& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance) &&
           Near(a.w, b.w, Tolerance);
}

// 같은 회전인지(부호 무시)다.
bool SameRotation(const Quat& a, const Quat& b) noexcept {
    const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return Near(math::Abs(dot), 1.0f, Tolerance) && Near(a.LengthSquared(), 1.0f, Tolerance);
}

bool NearTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return SameRotation(a.rotation, b.rotation) && NearVector(a.translation, b.translation) &&
           NearVector(a.scale, b.scale);
}

Quat AxisAngle(const Vec3& axis, float radians) noexcept {
    return Quat::FromUnitAxisAngle(axis, radians);
}

Quat Yaw(float degrees) noexcept {
    return AxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

Quat Negated(const Quat& value) noexcept {
    return Quat(-value.x, -value.y, -value.z, -value.w);
}

Quat Normalized(const Quat& value) noexcept {
    const float inverse = 1.0f / math::Sqrt(value.LengthSquared());
    return Quat(value.x * inverse, value.y * inverse, value.z * inverse, value.w * inverse);
}

Quat Lerp(const Quat& a, const Quat& b, float weightOfB) noexcept {
    const float weightOfA = 1.0f - weightOfB;
    return Quat(a.x * weightOfA + b.x * weightOfB, a.y * weightOfA + b.y * weightOfB,
                a.z * weightOfA + b.z * weightOfB, a.w * weightOfA + b.w * weightOfB);
}

Transform3f Make(const Quat& rotation, const Vec3& translation, const Vec3& scale) noexcept {
    return Transform3f(rotation, translation, scale);
}

// 사슬 root → middle → tip 스켈레톤이다.
struct ChainSkeleton {
    ChainSkeleton() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddBone("root", NoParentBone) &&
                AddBone("middle", 0) && AddBone("tip", 1);
        PoseSkeletonReport report(allocator);
        ready = ready && BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk();
    }

    bool AddBone(StringView text, int32 parent) noexcept {
        auto name = names.TryIntern(text);
        if (!name) {
            return false;
        }

        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name.Value();
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    bool ready = false;
};

constexpr uint16 AllThree[] = {0, 1, 2};

// 둘 섞기: 이동·scale 선형, 회전은 반대 부호 quaternion도 최단 경로로 섞는다.
TEST(PoseBlend_TwoPoses) {
    const Transform3f first[] = {Make(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::One())};
    const Transform3f second[] = {
        Make(Negated(Yaw(90.0f)), Vec3(0.0f, 20.0f, 0.0f), Vec3::Splat(3.0f))};
    Transform3f out[1];
    const uint16 bones[] = {0};
    BlendTwoPoses(first, second, 0.25f, bones, out);
    CHECK(NearVector(out[0].translation, Vec3(2.5f, 15.0f, 0.0f)));
    CHECK(NearVector(out[0].scale, Vec3::Splat(2.5f)));
    CHECK(SameRotation(out[0].rotation, Normalized(Lerp(Quat::Identity(), Yaw(90.0f), 0.75f))));
    // 같은 반구로 맞춘 결과다(w > 0 — first와 같은 쪽).
    CHECK(out[0].rotation.w > 0.0f);
}

// 셋 가중 섞기: Σ pose · w.
TEST(PoseBlend_ThreePoses) {
    const Transform3f a[] = {Make(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::One())};
    const Transform3f b[] = {Make(Yaw(60.0f), Vec3(0.0f, 10.0f, 0.0f), Vec3::Splat(2.0f))};
    const Transform3f c[] = {Make(Negated(Yaw(30.0f)), Vec3(0.0f, 0.0f, 10.0f), Vec3::Splat(3.0f))};
    const Span<const Transform3f> poses[] = {a, b, c};
    const float weights[] = {0.2f, 0.3f, 0.5f};
    const uint16 bones[] = {0};
    Transform3f out[1];
    BlendPoses(poses, weights, bones, out);
    CHECK(NearVector(out[0].translation, Vec3(2.0f, 3.0f, 5.0f)));
    CHECK(NearVector(out[0].scale, Vec3::Splat(2.3f)));
    const Quat yaw60 = Yaw(60.0f);
    const Quat yaw30 = Yaw(30.0f);
    const Quat expected =
        Normalized(Quat(0.3f * yaw60.x + 0.5f * yaw30.x, 0.3f * yaw60.y + 0.5f * yaw30.y,
                        0.3f * yaw60.z + 0.5f * yaw30.z, 0.2f + 0.3f * yaw60.w + 0.5f * yaw30.w));
    CHECK(SameRotation(out[0].rotation, expected));
}

// pose 하나면 정규화하지 않는다(UE와 같다): w = 0.5면 회전 길이 0.5.
TEST(PoseBlend_SinglePoseNotNormalized) {
    const Transform3f a[] = {Make(Yaw(90.0f), Vec3(4.0f, 0.0f, 0.0f), Vec3::Splat(2.0f))};
    const Span<const Transform3f> poses[] = {a};
    const float weights[] = {0.5f};
    const uint16 bones[] = {0};
    Transform3f out[1];
    BlendPoses(poses, weights, bones, out);
    CHECK(Near(math::Sqrt(out[0].rotation.LengthSquared()), 0.5f, Tolerance));
    CHECK(NearVector(out[0].translation, Vec3(2.0f, 0.0f, 0.0f)));
    CHECK(NearVector(out[0].scale, Vec3::One()));
}

// out이 first와 같은 버퍼여도 되고, 목록 밖 칸은 그대로다.
TEST(PoseBlend_SameBufferAndUnlisted) {
    Transform3f first[] = {Make(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::One()),
                           Make(Yaw(45.0f), Vec3(7.0f, 0.0f, 0.0f), Vec3::One()),
                           Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
    const Transform3f second[] = {Make(Quat::Identity(), Vec3::Zero(), Vec3::One()),
                                  Make(Quat::Identity(), Vec3::Zero(), Vec3::One()),
                                  Make(Quat::Identity(), Vec3(0.0f, 0.0f, 8.0f), Vec3::One())};
    const uint16 bones[] = {0, 2};
    BlendTwoPoses(first, second, 0.5f, bones, first);
    CHECK(NearVector(first[0].translation, Vec3(5.0f, 0.0f, 0.0f)));
    CHECK(NearVector(first[2].translation, Vec3(0.0f, 0.0f, 4.0f)));
    CHECK(NearQuat(first[1].rotation, Yaw(45.0f)));
    CHECK(NearVector(first[1].translation, Vec3(7.0f, 0.0f, 0.0f)));

    const float weights[] = {1.0f, 1.0f, 1.0f};
    BlendTwoPosesPerBone(first, second, weights, bones, first);
    CHECK(NearVector(first[0].translation, Vec3::Zero()));
    CHECK(NearVector(first[1].translation, Vec3(7.0f, 0.0f, 0.0f)));
}

// 본별 가중: 전체·0·중간·1e-5 경계.
TEST(PoseBlend_PerBone) {
    constexpr uint32 Count = 5;
    Transform3f first[Count];
    Transform3f second[Count];
    for (uint32 bone = 0; bone < Count; ++bone) {
        first[bone] = Make(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::One());
        second[bone] = Make(Yaw(90.0f), Vec3(0.0f, 10.0f, 0.0f), Vec3::Splat(3.0f));
    }

    // 1 − 1e-5는 전체(second 그대로), 1e-5는 의미 없음(first 그대로), 2e-5는 섞는다.
    const float weights[Count] = {1.0f, 0.0f, 0.5f, 1.0e-5f, 1.0f - 1.0e-5f};
    const uint16 bones[] = {0, 1, 2, 3, 4};
    Transform3f out[Count];
    BlendTwoPosesPerBone(first, second, weights, bones, out);
    CHECK(NearTransform(out[0], second[0]));
    CHECK(NearTransform(out[1], first[1]));
    CHECK(NearVector(out[2].translation, Vec3(5.0f, 5.0f, 0.0f)));
    CHECK(NearVector(out[2].scale, Vec3::Splat(2.0f)));
    CHECK(SameRotation(out[2].rotation, Yaw(45.0f)));
    CHECK(out[3].translation == first[3].translation && out[3].scale == first[3].scale);
    CHECK(out[4].translation == second[4].translation && out[4].scale == second[4].scale);

    const float justAbove[Count] = {2.0e-5f, 0.0f, 0.0f, 0.0f, 0.0f};
    BlendTwoPosesPerBone(first, second, justAbove, bones, out);
    CHECK(!(out[0].translation == first[0].translation));
}

// additive 만들기 손 계산: 회전 차·이동 차·scale 비 − 1·base scale 0이면 −1.
TEST(PoseAdditive_Convert) {
    Transform3f target[] = {Make(Yaw(90.0f), Vec3(5.0f, 1.0f, 0.0f), Vec3(2.0f, 4.0f, 3.0f))};
    const Transform3f base[] = {Make(Yaw(30.0f), Vec3(1.0f, 1.0f, 0.0f), Vec3(1.0f, 2.0f, 0.0f))};
    const uint16 bones[] = {0};
    ConvertToAdditive(target, base, bones);
    CHECK(SameRotation(target[0].rotation, Yaw(60.0f)));
    CHECK(NearVector(target[0].translation, Vec3(4.0f, 0.0f, 0.0f)));
    CHECK(NearVector(target[0].scale, Vec3(1.0f, 1.0f, -1.0f)));

    // target scale 0 성분(x: 0 · 0 − 1, y: 0 · 1 − 1)·base scale 0 성분(z: 2 · 0 − 1)은 모두
    // −1이고, 비단위 회전 입력은 정규화된다.
    const Quat yaw = Yaw(90.0f);
    Transform3f unnormalized[] = {Make(Quat(yaw.x * 3.0f, yaw.y * 3.0f, yaw.z * 3.0f, yaw.w * 3.0f),
                                       Vec3::Zero(), Vec3(0.0f, 0.0f, 2.0f))};
    const Transform3f zeroBase[] = {Make(Quat::Identity(), Vec3::Zero(), Vec3(0.0f, 1.0f, 0.0f))};
    ConvertToAdditive(unnormalized, zeroBase, bones);
    CHECK(NearQuat(unnormalized[0].rotation, yaw));
    CHECK(NearVector(unnormalized[0].scale, Vec3(-1.0f, -1.0f, -1.0f)));
}

// 본별 중간 가중에서 반대 부호 quaternion도 최단 경로로 섞는다.
TEST(PoseBlend_PerBoneOppositeSign) {
    const Transform3f first[] = {Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
    const Transform3f second[] = {Make(Negated(Yaw(90.0f)), Vec3::Zero(), Vec3::One())};
    const float weights[] = {0.5f};
    const uint16 bones[] = {0};
    Transform3f out[1];
    BlendTwoPosesPerBone(first, second, weights, bones, out);
    CHECK(SameRotation(out[0].rotation, Yaw(45.0f)));
}

// 가중치가 모두 0이면 회전 길이가 하한 아래로 떨어져 항등이 된다(UE VectorNormalizeSafe).
TEST(PoseBlend_AllZeroWeights) {
    const Transform3f a[] = {Make(Yaw(30.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3::One())};
    const Transform3f b[] = {Make(Yaw(60.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3::One())};
    const Span<const Transform3f> poses[] = {a, b};
    const float weights[] = {0.0f, 0.0f};
    const uint16 bones[] = {0};
    Transform3f out[1];
    BlendPoses(poses, weights, bones, out);
    CHECK(NearQuat(out[0].rotation, Quat::Identity()));
    CHECK(NearVector(out[0].translation, Vec3::Zero()));
    CHECK(NearVector(out[0].scale, Vec3::Zero()));
}

// mesh 회전 변환: 사슬 세 본, 왕복이 원래 값이다.
TEST(PoseAdditive_MeshRotationRoundTrip) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const Quat r0 = Yaw(30.0f);
    const Quat r1 = AxisAngle(Vec3::Forward(), 0.5f);
    const Quat r2 = AxisAngle(Vec3::Right(), -0.7f);
    Transform3f pose[] = {Make(r0, Vec3(1.0f, 0.0f, 0.0f), Vec3::One()),
                          Make(r1, Vec3(0.0f, 2.0f, 0.0f), Vec3::One()),
                          Make(r2, Vec3(0.0f, 0.0f, 3.0f), Vec3::Splat(2.0f))};
    const Transform3f original[] = {pose[0], pose[1], pose[2]};
    ConvertToMeshRotation(chain.bones, pose, AllThree);
    CHECK(NearQuat(pose[0].rotation, r0));
    CHECK(NearQuat(pose[1].rotation, r0 * r1));
    CHECK(NearQuat(pose[2].rotation, r0 * r1 * r2));
    CHECK(NearVector(pose[2].translation, Vec3(0.0f, 0.0f, 3.0f)));
    ConvertMeshRotationToLocal(chain.bones, pose, AllThree);
    for (uint32 bone = 0; bone < 3; ++bone) {
        CHECK(NearQuat(pose[bone].rotation, original[bone].rotation));
        CHECK(NearVector(pose[bone].scale, original[bone].scale));
    }
}

// 만든 additive를 base에 전체 가중으로 적용하면 target이 돌아온다(local·mesh 공간).
TEST(PoseAdditive_RoundTrip) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const Transform3f base[] = {
        Make(Yaw(20.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3::One()),
        Make(AxisAngle(Vec3::Forward(), 0.3f), Vec3(0.0f, 5.0f, 0.0f), Vec3(1.0f, 2.0f, 1.0f)),
        Make(Yaw(-40.0f), Vec3(0.0f, 0.0f, 5.0f), Vec3::Splat(0.5f))};
    const Transform3f target[] = {
        Make(Yaw(50.0f), Vec3(2.0f, 0.0f, 0.0f), Vec3::One()),
        Make(AxisAngle(Vec3::Right(), 0.8f), Vec3(0.0f, 6.0f, 1.0f), Vec3(2.0f, 2.0f, 1.0f)),
        Make(Yaw(10.0f), Vec3(1.0f, 0.0f, 5.0f), Vec3::Splat(1.5f))};

    // local 공간.
    Transform3f additive[] = {target[0], target[1], target[2]};
    ConvertToAdditive(additive, base, AllThree);
    Transform3f applied[] = {base[0], base[1], base[2]};
    AccumulateAdditive(chain.bones, applied, additive, 1.0f, AdditiveType::LocalSpace, AllThree);
    for (uint32 bone = 0; bone < 3; ++bone) {
        CHECK(NearTransform(applied[bone], target[bone]));
    }

    // mesh 공간: 두 pose를 mesh 회전으로 바꿔 만든다(UE ConvertToAdditive의 mesh 공간 경로).
    Transform3f meshTarget[] = {target[0], target[1], target[2]};
    Transform3f meshBase[] = {base[0], base[1], base[2]};
    ConvertToMeshRotation(chain.bones, meshTarget, AllThree);
    ConvertToMeshRotation(chain.bones, meshBase, AllThree);
    ConvertToAdditive(meshTarget, meshBase, AllThree);
    Transform3f meshApplied[] = {base[0], base[1], base[2]};
    AccumulateAdditive(chain.bones, meshApplied, meshTarget, 1.0f, AdditiveType::MeshSpaceRotation,
                       AllThree);
    for (uint32 bone = 0; bone < 3; ++bone) {
        CHECK(NearTransform(meshApplied[bone], target[bone]));
    }
}

// 부분 가중(항등에서 섞기) 손 계산: yaw 90의 절반은 yaw 45, 반대 부호 additive도 같다.
TEST(PoseAdditive_PartialWeight) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const uint16 bones[] = {0};
    for (const Quat& rotation : {Yaw(90.0f), Negated(Yaw(90.0f))}) {
        Transform3f base[] = {Make(Quat::Identity(), Vec3(1.0f, 0.0f, 0.0f), Vec3::One()),
                              Make(Quat::Identity(), Vec3::Zero(), Vec3::One()),
                              Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
        const Transform3f additive[] = {
            Make(rotation, Vec3(10.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)),
            Make(Quat::Identity(), Vec3::Zero(), Vec3::Zero()),
            Make(Quat::Identity(), Vec3::Zero(), Vec3::Zero())};
        AccumulateAdditive(chain.bones, base, additive, 0.5f, AdditiveType::LocalSpace, bones);
        CHECK(SameRotation(base[0].rotation, Yaw(45.0f)));
        CHECK(NearVector(base[0].translation, Vec3(6.0f, 0.0f, 0.0f)));
        CHECK(NearVector(base[0].scale, Vec3(1.5f, 1.0f, 1.0f)));
    }
}

// 가중 0(의미 없음)이면 누적 없이 정규화만 한다.
TEST(PoseAdditive_ZeroWeightNormalizesOnly) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const Quat yaw = Yaw(30.0f);
    Transform3f base[] = {Make(Quat(yaw.x * 2.0f, yaw.y * 2.0f, yaw.z * 2.0f, yaw.w * 2.0f),
                               Vec3(1.0f, 0.0f, 0.0f), Vec3::One()),
                          Make(Quat::Identity(), Vec3::Zero(), Vec3::One()),
                          Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
    const Transform3f additive[] = {Make(Yaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::One()),
                                    Make(Yaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::One()),
                                    Make(Yaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::One())};
    AccumulateAdditive(chain.bones, base, additive, 1.0e-5f, AdditiveType::LocalSpace, AllThree);
    CHECK(NearQuat(base[0].rotation, yaw));
    CHECK(NearVector(base[0].translation, Vec3(1.0f, 0.0f, 0.0f)));
    CHECK(NearVector(base[1].translation, Vec3::Zero()));
}

// mesh 공간: 부모 yaw 90이 자식 additive 축을 바꾼다. 자식에 mesh Forward 축 90°를 더하면 local
// 회전은 부모⁻¹ × Roll × 부모 = Forward를 부모⁻¹로 돌린 축(−Right... 아래 손 계산) 90°다.
TEST(PoseAdditive_MeshSpaceAxis) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const Quat parent = Yaw(90.0f);
    const Quat roll = AxisAngle(Vec3::Forward(), HalfPi);
    const Transform3f additive[] = {Make(Quat::Identity(), Vec3::Zero(), Vec3::Zero()),
                                    Make(roll, Vec3::Zero(), Vec3::Zero()),
                                    Make(Quat::Identity(), Vec3::Zero(), Vec3::Zero())};
    Transform3f mesh[] = {Make(parent, Vec3::Zero(), Vec3::One()),
                          Make(Quat::Identity(), Vec3(0.0f, 5.0f, 0.0f), Vec3::One()),
                          Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
    Transform3f local[] = {mesh[0], mesh[1], mesh[2]};
    AccumulateAdditive(chain.bones, mesh, additive, 1.0f, AdditiveType::MeshSpaceRotation,
                       AllThree);
    AccumulateAdditive(chain.bones, local, additive, 1.0f, AdditiveType::LocalSpace, AllThree);
    // yaw +90은 Forward(X)를 Y로 돌리므로 부모⁻¹은 X를 −Y로 돌린다: local 회전 = −Y 축 90°.
    CHECK(SameRotation(mesh[1].rotation, AxisAngle(Vec3(0.0f, -1.0f, 0.0f), HalfPi)));
    CHECK(SameRotation(local[1].rotation, roll));
    CHECK(SameRotation(mesh[0].rotation, parent));
    CHECK(NearVector(mesh[1].translation, Vec3(0.0f, 5.0f, 0.0f)));
}

// mesh 공간 부분 가중: 자식에 mesh Forward 축 90°를 절반 더하면 local 회전은 −Y 축 45°다(mesh
// 회전으로 바꾼 뒤 항등에서 섞기).
TEST(PoseAdditive_MeshSpacePartialWeight) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const Transform3f additive[] = {
        Make(Quat::Identity(), Vec3::Zero(), Vec3::Zero()),
        Make(AxisAngle(Vec3::Forward(), HalfPi), Vec3(4.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f)),
        Make(Quat::Identity(), Vec3::Zero(), Vec3::Zero())};
    Transform3f pose[] = {Make(Yaw(90.0f), Vec3::Zero(), Vec3::One()),
                          Make(Quat::Identity(), Vec3(0.0f, 5.0f, 0.0f), Vec3::One()),
                          Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
    AccumulateAdditive(chain.bones, pose, additive, 0.5f, AdditiveType::MeshSpaceRotation,
                       AllThree);
    CHECK(SameRotation(pose[1].rotation, AxisAngle(Vec3(0.0f, -1.0f, 0.0f), HalfPi / 2.0f)));
    CHECK(SameRotation(pose[0].rotation, Yaw(90.0f)));
    CHECK(NearVector(pose[1].translation, Vec3(2.0f, 5.0f, 0.0f)));
    CHECK(NearVector(pose[1].scale, Vec3(2.0f, 1.0f, 1.0f)));
}

// 본마다 가중이 다른 블렌드다. 모든 본의 가중이 같으면 보통의 블렌드와 같고, pose가 하나여도 회전을
// 정규화한다.
TEST(PoseBlend_ByBone) {
    const Transform3f first[] = {Make(Quat::Identity(), Vec3(8.0f, 0.0f, 0.0f), Vec3::One()),
                                 Make(Yaw(90.0f), Vec3(8.0f, 0.0f, 0.0f), Vec3::One()),
                                 Make(Quat::Identity(), Vec3(8.0f, 0.0f, 0.0f), Vec3::One())};
    const Transform3f second[] = {Make(Quat::Identity(), Vec3::Zero(), Vec3(3.0f, 3.0f, 3.0f)),
                                  Make(Negated(Quat::Identity()), Vec3::Zero(), Vec3::One()),
                                  Make(Quat::Identity(), Vec3::Zero(), Vec3::One())};
    const Span<const Transform3f> poses[] = {Span<const Transform3f>(first),
                                             Span<const Transform3f>(second)};
    const float firstWeights[] = {0.25f, 0.5f, 1.0f};
    const float secondWeights[] = {0.75f, 0.5f, 0.0f};
    const Span<const float> weights[] = {Span<const float>(firstWeights),
                                         Span<const float>(secondWeights)};
    const uint16 listed[] = {0, 1};
    Transform3f out[] = {second[0], second[1], second[2]};
    BlendPosesByBone(poses, weights, listed, out);
    CHECK(NearVector(out[0].translation, Vec3(2.0f, 0.0f, 0.0f)) &&
          NearVector(out[0].scale, Vec3(2.5f, 2.5f, 2.5f)));
    CHECK(NearVector(out[1].translation, Vec3(4.0f, 0.0f, 0.0f)) &&
          SameRotation(out[1].rotation, Yaw(45.0f)));
    CHECK(NearVector(out[2].translation, Vec3::Zero()));

    const float same[] = {0.5f, 0.5f, 0.5f};
    const Span<const float> even[] = {Span<const float>(same), Span<const float>(same)};
    const float pair[] = {0.5f, 0.5f};
    Transform3f uniform[] = {second[0], second[1], second[2]};
    BlendPosesByBone(poses, even, AllThree, out);
    BlendPoses(poses, pair, AllThree, uniform);
    for (const uint16 bone : AllThree) {
        CHECK(NearQuat(out[bone].rotation, uniform[bone].rotation) &&
              NearVector(out[bone].translation, uniform[bone].translation) &&
              NearVector(out[bone].scale, uniform[bone].scale));
    }

    BlendPosesByBone(Span<const Span<const Transform3f>>(poses, 1),
                     Span<const Span<const float>>(even, 1), AllThree, out);
    CHECK(NearQuat(out[1].rotation, Yaw(90.0f)));
}

// 본마다 가중이 다른 가산이다. 가중이 모두 같으면 AccumulateAdditive와 같고, 0인 본은 그대로다.
TEST(PoseAdditive_ByBone) {
    ChainSkeleton chain;
    REQUIRE(chain.ready);
    const Transform3f additive[] = {
        Make(Yaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::Zero()),
        Make(Yaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f)),
        Make(Yaw(90.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3::Zero())};
    const Transform3f base[] = {Make(Yaw(30.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3::One()),
                                Make(Quat::Identity(), Vec3(1.0f, 0.0f, 0.0f), Vec3::One()),
                                Make(Quat::Identity(), Vec3(1.0f, 0.0f, 0.0f), Vec3::One())};
    const float weights[] = {0.0f, 0.5f, 1.0f};
    Transform3f pose[] = {base[0], base[1], base[2]};
    AccumulateAdditiveByBone(chain.bones, pose, additive, weights, AdditiveType::LocalSpace,
                             AllThree);
    CHECK(SameRotation(pose[0].rotation, Yaw(30.0f)) &&
          NearVector(pose[0].translation, Vec3(1.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(pose[1].rotation, Yaw(45.0f)) &&
          NearVector(pose[1].translation, Vec3(6.0f, 0.0f, 0.0f)) &&
          NearVector(pose[1].scale, Vec3(2.0f, 1.0f, 1.0f)));
    CHECK(SameRotation(pose[2].rotation, Yaw(90.0f)) &&
          NearVector(pose[2].translation, Vec3(11.0f, 0.0f, 0.0f)));

    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        for (const float weight : {0.25f, 1.0f}) {
            const float even[] = {weight, weight, weight};
            Transform3f byBone[] = {base[0], base[1], base[2]};
            Transform3f uniform[] = {base[0], base[1], base[2]};
            AccumulateAdditiveByBone(chain.bones, byBone, additive, even, type, AllThree);
            AccumulateAdditive(chain.bones, uniform, additive, weight, type, AllThree);
            for (const uint16 bone : AllThree) {
                CHECK(SameRotation(byBone[bone].rotation, uniform[bone].rotation) &&
                      NearVector(byBone[bone].translation, uniform[bone].translation) &&
                      NearVector(byBone[bone].scale, uniform[bone].scale));
            }
        }
    }
}

} // namespace pose_blend_tests_file
} // namespace rocks::test
