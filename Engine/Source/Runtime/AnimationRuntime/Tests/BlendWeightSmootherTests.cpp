#include <AnimationRuntime/Blend/AnimationBlendBoneEntries.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendWeightSmoother.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AB3 시험이다(Docs/Design/AnimationBlend 5.2절): 가중 완화와 본별 속도. 기준값은 UE의
// 식(CriticallyDampedSmoothing)을 따로 옮겨 구했다.
namespace rocks::test {
namespace blend_weight_smoother_tests_file {

namespace {

constexpr double Step = 1.0 / 64.0;
constexpr float WeightTolerance = 1.0e-5f;

// 표본 count개와 본별 속도를 가진 재생 자료다. 완화가 읽는 값만 채운다.
struct Scene {
    explicit Scene(Allocator& allocator, uint32 count = 3) noexcept
        : data(allocator), smoother(allocator) {
        ready = data.samples.TryResize(count).IsOk();
        data.weightSpeed = 2.0f;
    }

    bool AddBone(float speed) noexcept {
        AnimationBlendBoneSpeed bone;
        bone.speed = speed;
        return data.boneSpeeds.TryPushBack(bone).IsOk();
    }

    bool Start() noexcept {
        return ready && smoother.Initialize(data);
    }

    void Advance(Span<const AnimationBlendWeight> targets, double deltaSeconds = Step) noexcept {
        smoother.Advance(data, targets, deltaSeconds);
    }

    // sample의 전체 가중이다. 없으면 음수다.
    float Weight(uint32 sample) const noexcept {
        for (const AnimationBlendWeight& weight : smoother.Weights()) {
            if (weight.sample == sample) {
                return weight.weight;
            }
        }

        return -1.0f;
    }

    // 순서와 합의 규칙이다.
    bool Consistent() const noexcept {
        const Span<const AnimationBlendWeight> weights = smoother.Weights();
        double sum = 0.0;
        for (usize at = 0; at < weights.Size(); ++at) {
            const AnimationBlendWeight& weight = weights[at];
            if (!(weight.weight >= 0.0f && weight.weight <= 1.0f)) {
                return false;
            }

            if (at > 0 && (weights[at - 1].weight < weight.weight ||
                           (weights[at - 1].weight == weight.weight &&
                            weights[at - 1].sample >= weight.sample))) {
                return false;
            }

            sum += static_cast<double>(weight.weight);
        }

        for (usize bone = 0; bone < data.boneSpeeds.Size(); ++bone) {
            double boneSum = 0.0;
            for (const AnimationBlendWeight& weight : weights) {
                boneSum += static_cast<double>(smoother.BoneWeights(weight.sample)[bone]);
            }

            if (!Near(boneSum, 1.0, 1.0e-6)) {
                return false;
            }
        }

        return Near(sum, 1.0, 1.0e-6);
    }

    AnimationBlendData data;
    AnimationBlendWeightSmoother smoother;
    bool ready = false;
};

constexpr AnimationBlendWeight First[] = {{0, 1.0f}};
constexpr AnimationBlendWeight Second[] = {{1, 1.0f}};
constexpr AnimationBlendWeight Third[] = {{2, 1.0f}};

} // namespace

// 부드러운 완화: UE의 식과 같고, 다 사라진 표본은 빠진다.
TEST(BlendWeightSmoother_EaseInOut) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Start());
    scene.Advance(First);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(0) == 1.0f);

    struct Expected {
        uint32 step;
        float rising;
    };

    const Expected cases[] = {{1, 0.013103f}, {8, 0.394995f}, {20, 0.853528f}, {40, 0.991353f}};
    uint32 step = 0;
    for (const Expected& expected : cases) {
        for (; step < expected.step; ++step) {
            scene.Advance(Second);
            CHECK(scene.Consistent());
        }

        CHECK(Near(scene.Weight(1), expected.rising, WeightTolerance) &&
              Near(scene.Weight(0), 1.0f - expected.rising, WeightTolerance));
    }

    for (uint32 frame = 0; frame < 64; ++frame) {
        scene.Advance(Second);
    }

    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(1) == 1.0f);
}

// 일정한 속도: 1초에 속도만큼 바뀌고 목표에서 멈춘다.
TEST(BlendWeightSmoother_Constant) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.data.weightEaseInOut = false;
    REQUIRE(scene.Start());
    scene.Advance(First);
    for (uint32 step = 1; step < 32; ++step) {
        scene.Advance(Second);
        CHECK(Near(scene.Weight(1), static_cast<float>(step) / 32.0f, WeightTolerance));
        CHECK(scene.Consistent());
    }

    scene.Advance(Second);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(1) == 1.0f);
}

// 가중과 속도의 상태도 합이 1이 되게 나눈다. 결과만 나누면 둘째 진행부터 값이 다르다.
TEST(BlendWeightSmoother_NormalizesState) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.data.weightEaseInOut = false;
    scene.data.weightSpeed = 1.0f;
    REQUIRE(scene.Start());
    scene.Advance(First, 0.125);
    const AnimationBlendWeight halves[] = {{1, 0.5f}, {2, 0.5f}};
    // 첫 진행: (0.875, 0.125, 0.125) ÷ 1.125.
    scene.Advance(halves, 0.125);
    CHECK(Near(scene.Weight(0), 0.777778f, WeightTolerance));
    // 둘째 진행: (0.652778, 0.236111, 0.236111) ÷ 1.125.
    scene.Advance(halves, 0.125);
    CHECK(Near(scene.Weight(0), 0.580247f, WeightTolerance));
}

// 속도가 0이면 목표 가중 그대로다. 사이의 표본을 지나지 않는다.
TEST(BlendWeightSmoother_Immediate) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.data.weightSpeed = 0.0f;
    REQUIRE(scene.Start());
    scene.Advance(First);
    const AnimationBlendWeight targets[] = {{2, 0.75f}, {1, 0.25f}};
    scene.Advance(targets);
    CHECK(scene.smoother.Weights().Size() == 2 && scene.smoother.Weights()[0].sample == 2);
    CHECK(scene.Weight(2) == 0.75f && scene.Weight(1) == 0.25f);
    CHECK(scene.smoother.BoneWeights(2).IsEmpty());
}

// 첫 진행: 시간이 양수인 진행까지는 목표를 그대로 쓴다. 그 뒤 0초의 진행은 바꾸지 않는다.
TEST(BlendWeightSmoother_Start) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.AddBone(1.0f) && scene.Start());
    CHECK(scene.smoother.Weights().IsEmpty());
    scene.Advance(First, 0.0);
    CHECK(scene.Weight(0) == 1.0f && scene.smoother.BoneWeights(0)[0] == 1.0f);
    scene.Advance(Second, 0.0);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(1) == 1.0f &&
          scene.smoother.BoneWeights(1)[0] == 1.0f);
    scene.Advance(Third);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(2) == 1.0f);
    scene.Advance(First, 0.0);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(2) == 1.0f);
    scene.Advance(First);
    CHECK(scene.smoother.Weights().Size() == 2 && scene.Weight(0) > 0.0f);

    scene.smoother.Reset();
    CHECK(scene.smoother.Weights().IsEmpty());
    // 아주 짧은 진행으로는 시작하지 않는다. 입력 완화와 같은 기준이다.
    scene.Advance(First, 5.0e-5);
    scene.Advance(Second);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(1) == 1.0f);
}

// 사라지던 표본이 돌아오면 남은 가중에서 이어 간다. 가중이 뛰지 않는다.
TEST(BlendWeightSmoother_Return) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Start());
    scene.Advance(First);
    for (uint32 step = 0; step < 8; ++step) {
        scene.Advance(Second);
    }

    const float left = scene.Weight(0);
    CHECK(left > 0.5f && left < 0.7f);
    // 셋째로 갔다가 첫째로 돌아온다.
    scene.Advance(Third);
    CHECK(scene.smoother.Weights().Size() == 3 && scene.Consistent());
    float previous = scene.Weight(0);
    CHECK(Near(previous, left, 0.1f));
    for (uint32 step = 0; step < 60; ++step) {
        scene.Advance(First);
        CHECK(scene.Consistent() && Near(scene.Weight(0), previous, 0.1f));
        previous = scene.Weight(0);
    }

    CHECK(previous > 0.99f);
}

// 한 프레임에 오르는 양이 빼는 값보다 작아도 결국 나타난다. 표본의 상태를 비우면 늘 0에서 다시
// 시작한다.
TEST(BlendWeightSmoother_SlowStart) {
    constexpr double ShortStep = 1.0 / 1024.0;
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.data.weightSpeed = 0.1f;
    REQUIRE(scene.Start());
    scene.Advance(First, ShortStep);
    scene.Advance(Second, ShortStep);
    CHECK(scene.smoother.Weights().Size() == 1 && scene.Weight(0) == 1.0f);
    for (uint32 step = 0; step < 1024; ++step) {
        scene.Advance(Second, ShortStep);
    }

    CHECK(scene.Consistent() && scene.Weight(1) > 0.05f && scene.Weight(1) < 0.3f);
}

// 본별 속도: 항목마다 따로 간다. 전체 가중이 사라져도 본별 가중이 남은 표본은 남는다.
TEST(BlendWeightSmoother_BoneSpeeds) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.data.weightSpeed = 0.0f;
    scene.data.weightEaseInOut = false;
    REQUIRE(scene.AddBone(1.0f) && scene.AddBone(4.0f) && scene.AddBone(0.0f) && scene.Start());
    scene.Advance(First, 0.125);
    scene.Advance(Second, 0.125);
    REQUIRE(scene.smoother.Weights().Size() == 2);
    CHECK(scene.smoother.Weights()[0].sample == 1 && scene.Weight(1) == 1.0f &&
          scene.Weight(0) == 0.0f);
    const Span<const float> rising = scene.smoother.BoneWeights(1);
    const Span<const float> falling = scene.smoother.BoneWeights(0);
    REQUIRE(rising.Size() == 3 && falling.Size() == 3);
    CHECK(rising[0] == 0.125f && rising[1] == 0.5f && rising[2] == 1.0f);
    CHECK(falling[0] == 0.875f && falling[1] == 0.5f && falling[2] == 0.0f);
    CHECK(scene.Consistent());

    // 둘째 항목이 끝나도 첫 항목이 끝날 때까지 표본이 남는다.
    for (uint32 step = 0; step < 6; ++step) {
        scene.Advance(Second, 0.125);
        CHECK(scene.smoother.Weights().Size() == 2 && scene.Consistent());
    }

    CHECK(scene.smoother.BoneWeights(0)[0] == 0.125f && scene.smoother.BoneWeights(0)[1] == 0.0f);
    scene.Advance(Second, 0.125);
    CHECK(scene.smoother.Weights().Size() == 1);
}

// 가중이 같으면 번호 순서다. 많은 표본 사이를 빠르게 오가도 규칙을 지킨다.
TEST(BlendWeightSmoother_ManySamples) {
    constexpr uint32 SampleCount = 64;
    SystemAllocator allocator;
    MathRandom random(CurrentSeed());
    for (const bool easeInOut : {true, false}) {
        Scene scene(allocator, SampleCount);
        scene.data.weightEaseInOut = easeInOut;
        REQUIRE(scene.AddBone(0.5f) && scene.AddBone(20.0f) && scene.Start());
        const AnimationBlendWeight equal[] = {{3, 0.25f}, {9, 0.25f}, {20, 0.25f}, {41, 0.25f}};
        scene.Advance(equal);
        REQUIRE(scene.smoother.Weights().Size() == 4);
        CHECK(scene.smoother.Weights()[0].sample == 3 && scene.smoother.Weights()[3].sample == 41);
        for (uint32 step = 0; step < 400; ++step) {
            const uint32 sample = static_cast<uint32>(random.Next() % (SampleCount - 1));
            const float share = static_cast<float>(random.Range(0.1, 0.9));
            const AnimationBlendWeight targets[] = {{sample, share}, {sample + 1, 1.0f - share}};
            scene.Advance(targets, random.Range(0.0, 0.1));
            CHECK(scene.Consistent());
        }
    }
}

// 검증을 통과하는 극단값에서도 가중의 규칙을 지킨다.
TEST(BlendWeightSmoother_ExtremeSpeeds) {
    SystemAllocator allocator;
    for (const bool easeInOut : {true, false}) {
        for (const float speed : {1.0e-40f, 1.0e-6f, 1.0e38f, 3.0e38f}) {
            Scene scene(allocator);
            scene.data.weightEaseInOut = easeInOut;
            scene.data.weightSpeed = speed;
            REQUIRE(scene.AddBone(speed) && scene.AddBone(1.0f) && scene.Start());
            scene.Advance(First);
            for (const double delta : {Step, 1.0e-6, 1.0e6}) {
                scene.Advance(Second, delta);
                CHECK(scene.Consistent());
                scene.Advance(Third, delta);
                CHECK(scene.Consistent());
            }
        }
    }
}

// 할당은 Initialize에서만 하고, 실패하면 앞의 상태가 남는다.
TEST(BlendWeightSmoother_Allocation) {
    constexpr uint64 AllocationCount = 4;
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.ready && scene.AddBone(1.0f));
    AnimationBlendWeightSmoother smoother(failing);
    REQUIRE(smoother.Initialize(scene.data));
    smoother.Advance(scene.data, First, Step);
    for (uint64 attempt = 1; attempt <= AllocationCount; ++attempt) {
        failing.FailOnAttempt(attempt);
        CHECK(!smoother.Initialize(scene.data));
        failing.DisableFailure();
        CHECK(smoother.Weights().Size() == 1 && smoother.Weights()[0].sample == 0);
    }

    failing.FailFromAttempt(1);
    smoother.Advance(scene.data, Second, Step);
    smoother.Advance(scene.data, Third, Step);
    CHECK(smoother.Weights().Size() == 3 && failing.Attempts() == 0);
    failing.DisableFailure();
}

// 본 항목: 그 본과 자손에 쓰고, 더 가까운 항목이 이긴다. 메시에 없는 본은 건너뛴다.
TEST(BlendBoneEntries_Descendants) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize(NamePoolConfig{}));
    const auto name = [&](StringView text) noexcept {
        auto interned = names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    };

    struct Bone {
        const char* name;
        int32 parent;
    };

    // root → (spine → (head → jaw), arm), leg
    const Bone hierarchy[] = {
        {"root", NoParentBone}, {"spine", 0}, {"head", 1}, {"jaw", 2}, {"arm", 1}, {"leg", 0}};
    SkeletalMesh mesh(allocator);
    Skeleton skeleton(allocator);
    for (const Bone& source : hierarchy) {
        for (BoneHierarchy* target : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name(source.name);
            bone.parentIndex = source.parent;
            REQUIRE(target->bones.TryPushBack(Move(bone)) &&
                    target->referencePose.TryPushBack(Transform::Identity()));
        }

        REQUIRE(skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation));
    }

    PoseSkeleton bones(allocator);
    PoseSkeletonReport report(allocator);
    REQUIRE(BuildPoseSkeleton(mesh, skeleton, bones, report));

    // 자손의 항목이 먼저 적혀 있어도 순서와 상관없다.
    AnimationBlendBoneSpeed speeds[3];
    speeds[0].bone = name("head");
    speeds[1].bone = name("missing");
    speeds[2].bone = name("spine");
    Array<int32> entries(allocator);
    REQUIRE(BuildAnimationBlendBoneEntries(bones, speeds, entries));
    REQUIRE(entries.Size() == 6);
    const int32 expected[] = {NoAnimationBlendBoneEntry, 2, 0, 0, 2, NoAnimationBlendBoneEntry};
    for (usize bone = 0; bone < entries.Size(); ++bone) {
        CHECK(entries[bone] == expected[bone]);
    }

    NFailAllocator failing(allocator);
    Array<int32> kept(failing);
    REQUIRE(kept.TryPushBack(7));
    failing.FailOnAttempt(1);
    CHECK(!BuildAnimationBlendBoneEntries(bones, speeds, kept));
    failing.DisableFailure();
    CHECK(kept.Size() == 1 && kept[0] == 7);
    REQUIRE(BuildAnimationBlendBoneEntries(bones, {}, kept));
    CHECK(kept.Size() == 6 && kept[2] == NoAnimationBlendBoneEntry);
}

} // namespace blend_weight_smoother_tests_file
} // namespace rocks::test
