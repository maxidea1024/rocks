#include "AnimationAttributeTestSupport.h"

#include <Animation/ClipAttributes.h>
#include <Animation/ClipPlaybackAttribute.h>
#include <Animation/ClipSource.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Base/InitializerList.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AR7b 시험이다(Docs/Design/AnimationRuntime 10.10절): 클립에 든 속성을 메시에 묶고 평가하기, 가산
// 클립의 차이.
namespace rocks::test {
namespace animation_attribute_clip_tests_file {

constexpr float Tolerance = 1.0e-5f;

// 메시 본의 번호다. 스켈레톤에는 메시에 없는 tail이 있고, 가상 본은 메시 본의 뒤에 붙는다.
constexpr uint16 Root = 0;
constexpr uint16 Hand = 1;
constexpr uint16 Virtual = 2;

// 메시: root → hand. 스켈레톤: root → tail, root → hand, 가상 본 "VB hand"(root → hand).
struct ClipAttributeScene : AnimationAttributeFixture {
    ClipAttributeScene() noexcept
        : mesh(allocator), skeleton(allocator), bones(allocator), playback(allocator),
          base(allocator), binding(allocator), baseBinding(allocator), required(allocator),
          values(allocator), scratch(allocator) {
        ready =
            ready && AddBone(mesh.bones, "root", NoParentBone) && AddBone(mesh.bones, "hand", 0) &&
            AddBone(skeleton.bones, "root", NoParentBone) && AddBone(skeleton.bones, "tail", 0) &&
            AddBone(skeleton.bones, "hand", 0) &&
            skeleton.virtualBones.TryPushBack(VirtualBone{Id("root"), Id("hand"), Id("VB hand")})
                .IsOk();
        for (uint32 bone = 0; bone < 3; ++bone) {
            ready = ready && skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation);
        }

        for (ClipPlayback* clip : {&playback, &base}) {
            clip->sampleRate = FrameRate::TryCreate(1, 1).Value();
        }

        playback.sampleCount = 5;
        base.sampleCount = 3;
        PoseSkeletonReport report(allocator);
        ready = ready && BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk() &&
                bones.BoneCount() == 3;
    }

    Name Id(StringView text) noexcept {
        auto name = names.TryIntern(text);
        ready = ready && name.IsOk();
        return name ? name.Value() : Name{};
    }

    bool AddBone(BoneHierarchy& hierarchy, StringView text, int32 parent) noexcept {
        BoneInfo bone(allocator);
        bone.name = Id(text);
        bone.parentIndex = parent;
        return hierarchy.bones.TryPushBack(Move(bone)).IsOk() &&
               hierarchy.referencePose.TryPushBack(Transform()).IsOk();
    }

    // clip에 속성 하나를 더한다. 값은 이어서 채운다.
    ClipPlaybackAttribute& Add(ClipPlayback& clip, StringView bone, StringView name,
                               AnimationAttributeType type, std::initializer_list<float> times,
                               std::initializer_list<float> numbers = {}) noexcept {
        ClipPlaybackAttribute attribute(allocator);
        attribute.bone = Id(bone);
        attribute.name = Id(name);
        attribute.type = type;
        for (const float time : times) {
            ready = ready && attribute.times.TryPushBack(time).IsOk();
        }

        for (const float number : numbers) {
            ready = ready && attribute.numbers.TryPushBack(number).IsOk();
        }

        ready = ready && clip.attributes.TryPushBack(Move(attribute)).IsOk();
        return clip.attributes[clip.attributes.Size() - 1];
    }

    bool AddText(ClipPlaybackAttribute& attribute, StringView text) noexcept {
        // 빈 글은 nullptr이다(ClipPlaybackAttribute).
        const AnimationAttributeValue value =
            text.IsEmpty() ? AnimationAttributeValue(AnimationAttributeText()) : Text(text);
        return attribute.texts.TryPushBack(value.Get<AnimationAttributeText>()).IsOk();
    }

    bool Bind(std::initializer_list<uint16> evaluated) noexcept {
        ClipBindingReport report(allocator);
        Array<uint16> lod(allocator);
        for (const uint16 bone : evaluated) {
            ready = ready && lod.TryPushBack(bone).IsOk();
        }

        RequiredBonesInput input;
        input.lodRequiredBones = lod.View();
        return ready && BuildClipBinding(bones, skeleton, playback, Name{}, binding, report) &&
               BuildClipBinding(bones, skeleton, base, Name{}, baseBinding, report) &&
               BuildRequiredBones(bones, input, required);
    }

    // 평가한 값이다. 없으면 nullptr이다.
    const AnimationAttributeValue* At(double seconds, uint16 bone, StringView name,
                                      AnimationAttributeType type) noexcept {
        if (!EvaluateClipAttributes(binding, playback, required, seconds, values)) {
            return nullptr;
        }

        return values.Find({bone, Id(name), type});
    }

    AdditiveClipInput Input(AdditiveBasePose basePose, int32 frame = 0) const noexcept {
        AdditiveClipInput input;
        input.type = AdditiveType::LocalSpace;
        input.basePose = basePose;
        input.basePoseFrame = frame;
        input.baseBinding = &baseBinding;
        input.basePlayback = &base;
        return input;
    }

    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    ClipPlayback playback;
    ClipPlayback base;
    ClipBinding binding;
    ClipBinding baseBinding;
    RequiredBones required;
    AnimationAttributeSet values;
    AnimationAttributeSet scratch;
};

TEST(AnimationAttributeClip_ReadsBetweenKeys) {
    ClipAttributeScene scene;
    scene.Add(scene.playback, "hand", "Glow", AnimationAttributeType::Float, {0.5f, 1.5f, 3.5f},
              {1.0f, 3.0f, -1.0f});
    REQUIRE(scene.Bind({Root, Hand}));
    const auto read = [&](double seconds) noexcept {
        const AnimationAttributeValue* value =
            scene.At(seconds, Hand, "Glow", AnimationAttributeType::Float);
        return value != nullptr ? value->Get<float>() : -100.0f;
    };
    // 첫 키의 앞은 첫 키, 끝 키의 뒤는 끝 키다.
    CHECK(read(0.0) == 1.0f);
    CHECK(read(-1.0) == 1.0f);
    CHECK(read(0.5) == 1.0f);
    CHECK(Near(read(0.75), 1.5f, Tolerance));
    CHECK(read(1.5) == 3.0f);
    CHECK(Near(read(2.5), 1.0f, Tolerance));
    CHECK(read(3.5) == -1.0f);
    CHECK(read(100.0) == -1.0f);
}

// 키의 바로 옆에서도 값이 기본값 쪽으로 새지 않는다.
TEST(AnimationAttributeClip_StaysLinearNextToKeys) {
    ClipAttributeScene scene;
    scene.Add(scene.playback, "root", "Far", AnimationAttributeType::Float, {0.0f, 2.0f, 4.0f},
              {1.0e5f, 1.0e5f, 0.0f});
    REQUIRE(scene.Bind({Root}));
    for (const double seconds : {1.0e-5, 1.8e-5, 1.0, 1.99999, 2.0}) {
        const AnimationAttributeValue* value =
            scene.At(seconds, Root, "Far", AnimationAttributeType::Float);
        REQUIRE(value != nullptr);
        CHECK(value->Get<float>() == 1.0e5f);
    }
}

// 키의 시각은 float이다. 클립의 끝을 double 길이로 물어도 끝 키의 값이다.
TEST(AnimationAttributeClip_ReachesTheLastKeyOfEveryLength) {
    ClipAttributeScene scene;
    ClipPlaybackAttribute& step =
        scene.Add(scene.playback, "root", "Step", AnimationAttributeType::Int, {0.0f, 1.0f});
    REQUIRE(step.integers.TryPushBack(3) && step.integers.TryPushBack(8));
    scene.playback.sampleRate = FrameRate::TryCreate(30, 1).Value();
    REQUIRE(scene.Bind({Root}));
    for (uint32 frames = 1; frames <= 300; ++frames) {
        scene.playback.sampleCount = frames + 1;
        const double length = scene.playback.Length();
        scene.playback.attributes[0].times[1] = static_cast<float>(length);
        const AnimationAttributeValue* value =
            scene.At(length, Root, "Step", AnimationAttributeType::Int);
        REQUIRE(value != nullptr);
        CHECK(value->Get<int32>() == 8);
    }
}

TEST(AnimationAttributeClip_ReadsEveryType) {
    ClipAttributeScene scene;
    ClipPlaybackAttribute& step =
        scene.Add(scene.playback, "root", "Step", AnimationAttributeType::Int, {0.0f, 1.0f});
    REQUIRE(step.integers.TryPushBack(3) && step.integers.TryPushBack(8));
    ClipPlaybackAttribute& note =
        scene.Add(scene.playback, "root", "Note", AnimationAttributeType::Text, {0.0f, 1.0f, 2.0f});
    REQUIRE(scene.AddText(note, "left") && scene.AddText(note, "right") && scene.AddText(note, ""));
    scene.Add(scene.playback, "root", "Aim", AnimationAttributeType::Vector, {0.0f, 1.0f},
              {1.0f, 2.0f, 3.0f, 3.0f, 0.0f, 7.0f});
    const Quat turn = AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), 90.0f);
    // 끝 키는 부호가 반대인 같은 회전이다. 가까운 쪽으로 돈다.
    scene.Add(scene.playback, "root", "Turn", AnimationAttributeType::Quaternion, {0.0f, 1.0f},
              {0.0f, 0.0f, 0.0f, 1.0f, -turn.x, -turn.y, -turn.z, -turn.w});
    scene.Add(scene.playback, "root", "Grip", AnimationAttributeType::Transform, {0.0f, 1.0f},
              {1.0f, 2.0f, 3.0f, 0.0f,   0.0f,   0.0f,   1.0f,   1.0f, 1.0f, 2.0f,
               3.0f, 2.0f, 1.0f, turn.x, turn.y, turn.z, turn.w, 2.0f, 1.0f, 4.0f});
    REQUIRE(scene.Bind({Root, Hand}));

    // 정수와 글은 다음 키까지 앞 키의 값이다.
    const auto step0 = scene.At(0.99, Root, "Step", AnimationAttributeType::Int);
    REQUIRE(step0 != nullptr);
    CHECK(step0->Get<int32>() == 3);
    CHECK(scene.At(1.0, Root, "Step", AnimationAttributeType::Int)->Get<int32>() == 8);
    const auto text = [&](double seconds) noexcept {
        return scene.At(seconds, Root, "Note", AnimationAttributeType::Text)
            ->Get<AnimationAttributeText>();
    };
    REQUIRE(text(0.99));
    CHECK(text(0.99)->View() == "left");
    CHECK(text(1.5)->View() == "right");
    CHECK(!text(2.0));

    REQUIRE(
        EvaluateClipAttributes(scene.binding, scene.playback, scene.required, 0.5, scene.values));
    REQUIRE(scene.values.Size() == 5);
    const Quat half = AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), 45.0f);
    CHECK(IsNearVector(
        scene.values.Find({Root, scene.Id("Aim"), AnimationAttributeType::Vector})->Get<Vec3>(),
        Vec3(2.0f, 1.0f, 5.0f), Tolerance));
    CHECK(IsNearRotation(
        scene.values.Find({Root, scene.Id("Turn"), AnimationAttributeType::Quaternion})
            ->Get<Quat>(),
        half, Tolerance));
    const Transform3f& grip =
        scene.values.Find({Root, scene.Id("Grip"), AnimationAttributeType::Transform})
            ->Get<Transform3f>();
    CHECK(IsNearVector(grip.translation, Vec3(2.0f, 2.0f, 2.0f), Tolerance));
    CHECK(IsNearRotation(grip.rotation, half, Tolerance));
    CHECK(IsNearVector(grip.scale, Vec3(1.5f, 1.0f, 3.0f), Tolerance));
}

TEST(AnimationAttributeClip_KeepsOnlyEvaluatedBones) {
    ClipAttributeScene scene;
    // 묶음의 순서와 다르게 넣는다.
    for (const char* bone : {"VB hand", "tail", "hand", "root"}) {
        for (const char* name : {"zeta", "alpha"}) {
            scene.Add(scene.playback, StringView(bone), StringView(name),
                      AnimationAttributeType::Float, {0.0f}, {1.0f});
        }
    }

    ClipPlaybackAttribute& count =
        scene.Add(scene.playback, "hand", "alpha", AnimationAttributeType::Int, {0.0f});
    REQUIRE(count.integers.TryPushBack(4));
    REQUIRE(scene.Bind({Root, Hand}));
    // 메시에 없는 tail의 것은 묶지 않는다.
    CHECK(scene.binding.Attributes().Size() == 7);
    // 가상 본은 늘 평가한다.
    REQUIRE(
        EvaluateClipAttributes(scene.binding, scene.playback, scene.required, 0.0, scene.values));
    REQUIRE(scene.values.Size() == 7);

    // 하나씩 넣어 만든 묶음과 같다.
    AnimationAttributeSet expected(scene.allocator);
    for (const uint16 bone : {Virtual, Hand, Root}) {
        REQUIRE(expected.TrySet(bone, scene.Id("zeta"), 1.0f));
        REQUIRE(expected.TrySet(bone, scene.Id("alpha"), 1.0f));
    }

    REQUIRE(expected.TrySet(Hand, scene.Id("alpha"), int32{4}));
    CHECK(IsNearAttributeSet(scene.values, expected, 0.0f));

    // 손을 평가하지 않으면 손의 것이 없다.
    const uint16 rootOnly[] = {Root};
    REQUIRE(BuildBoneChains(scene.bones, rootOnly, scene.required));
    REQUIRE(
        EvaluateClipAttributes(scene.binding, scene.playback, scene.required, 0.0, scene.values));
    REQUIRE(scene.values.Size() == 2);
    CHECK(scene.values.Values()[0].key.bone == Root && scene.values.Values()[1].key.bone == Root);
}

TEST(AnimationAttributeClip_SubtractsTheBase) {
    ClipAttributeScene scene;
    // 대상은 0초에 0, 4초에 8이다. 기준은 0초에 0, 2초에 2다.
    scene.Add(scene.playback, "root", "Glow", AnimationAttributeType::Float, {0.0f, 4.0f},
              {0.0f, 8.0f});
    scene.Add(scene.playback, "root", "Own", AnimationAttributeType::Float, {0.0f}, {5.0f});
    ClipPlaybackAttribute& note =
        scene.Add(scene.playback, "root", "Note", AnimationAttributeType::Text, {0.0f});
    REQUIRE(scene.AddText(note, "mine"));
    scene.Add(scene.base, "root", "Glow", AnimationAttributeType::Float, {0.0f, 2.0f},
              {0.0f, 2.0f});
    scene.Add(scene.base, "root", "Other", AnimationAttributeType::Float, {0.0f}, {9.0f});
    REQUIRE(scene.Bind({Root, Hand}));
    const auto evaluate = [&](const AdditiveClipInput& input, double seconds) noexcept {
        REQUIRE(EvaluateAdditiveClipAttributes(scene.binding, scene.playback, scene.required,
                                               seconds, input, scene.values, scene.scratch));
    };
    const auto glow = [&](const AdditiveClipInput& input, double seconds) noexcept {
        evaluate(input, seconds);
        const AnimationAttributeValue* value =
            scene.values.Find({Root, scene.Id("Glow"), AnimationAttributeType::Float});
        return value != nullptr ? value->Get<float>() : -100.0f;
    };
    // 기준 자세에는 속성이 없으므로 값 그대로다.
    CHECK(Near(glow(scene.Input(AdditiveBasePose::RefPose), 2.0), 4.0f, Tolerance));
    // 대상의 절반이면 기준의 절반인 1초다.
    CHECK(Near(glow(scene.Input(AdditiveBasePose::Scaled), 2.0), 4.0f - 1.0f, Tolerance));
    // pose와 같은 기준 시각을 쓴다(UE의 키 수 비율).
    CHECK(Near(glow(scene.Input(AdditiveBasePose::Frame, 0), 2.0), 4.0f, Tolerance));
    CHECK(Near(glow(scene.Input(AdditiveBasePose::Frame, 2), 2.0), 4.0f - 4.0f / 3.0f, Tolerance));
    CHECK(Near(glow(scene.Input(AdditiveBasePose::LocalFrame, 0), 3.0), 6.0f, Tolerance));
    // 프레임 / 키 수의 비율이다. 4 / 5 × 4초 = 3.2초에 6.4다.
    CHECK(Near(glow(scene.Input(AdditiveBasePose::LocalFrame, 4), 3.0), 6.0f - 6.4f, Tolerance));

    // 클립에 있는 것만 나온다. 기준에 없으면 값 그대로이고 글도 그대로다.
    evaluate(scene.Input(AdditiveBasePose::Frame, 0), 2.0);
    REQUIRE(scene.values.Size() == 3);
    CHECK(scene.values.Find({Root, scene.Id("Own"), AnimationAttributeType::Float})->Get<float>() ==
          5.0f);
    CHECK(scene.values.Find({Root, scene.Id("Note"), AnimationAttributeType::Text})
              ->Get<AnimationAttributeText>()
              ->View() == "mine");

    // 유효하지 않으면 비운다.
    evaluate(scene.Input(AdditiveBasePose::Frame, -1), 2.0);
    CHECK(scene.values.IsEmpty());
    AdditiveClipInput missing = scene.Input(AdditiveBasePose::Scaled);
    missing.basePlayback = nullptr;
    evaluate(missing, 2.0);
    CHECK(scene.values.IsEmpty());
}

// 이어지는 같은 값을 줄여도 평가한 값은 같다.
TEST(AnimationAttributeClip_FoldedKeysReadTheSame) {
    ClipAttributeScene scene;
    RandomStream random(5);
    const Quat turns[] = {AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), 20.0f),
                          AttributeRotation(Vec3(1.0f, 0.0f, 0.0f), 110.0f)};
    const AnimationAttributeType types[] = {
        AnimationAttributeType::Float,     AnimationAttributeType::Int,
        AnimationAttributeType::Vector,    AnimationAttributeType::Quaternion,
        AnimationAttributeType::Transform, AnimationAttributeType::Text};
    uint32 dropped = 0;
    for (uint32 round = 0; round < 40; ++round) {
        scene.playback.attributes.Clear();
        for (const AnimationAttributeType type : types) {
            ClipPlaybackAttribute& attribute = scene.Add(scene.playback, "root", "Glow", type, {});
            const uint32 count = 1 + random.NextUInt32Below(8);
            for (uint32 key = 0; key < count; ++key) {
                // 값이 둘뿐이라 자주 이어진다.
                const uint32 choice = random.NextUInt32Below(2);
                const float number = choice == 0 ? 0.1f : 0.7f;
                const Quat& turn = turns[choice];
                bool isAdded = attribute.times.TryPushBack(0.45f * static_cast<float>(key)).IsOk();
                const auto push = [&](std::initializer_list<float> values) noexcept {
                    for (const float value : values) {
                        isAdded = isAdded && attribute.numbers.TryPushBack(value).IsOk();
                    }
                };
                switch (type) {
                case AnimationAttributeType::Float:
                    push({number});
                    break;
                case AnimationAttributeType::Int:
                    isAdded = isAdded && attribute.integers.TryPushBack(7 + int32(choice)).IsOk();
                    break;
                case AnimationAttributeType::Vector:
                    push({number, 1.0f, -number});
                    break;
                case AnimationAttributeType::Quaternion:
                    push({turn.x, turn.y, turn.z, turn.w});
                    break;
                case AnimationAttributeType::Transform:
                    push({number, 0.0f, 1.0f, turn.x, turn.y, turn.z, turn.w, 1.0f, number, 1.0f});
                    break;
                case AnimationAttributeType::Text:
                    isAdded = isAdded && scene.AddText(attribute, choice == 0 ? "a" : "");
                    break;
                }

                REQUIRE(isAdded);
            }
        }

        // 줄이기 전의 것을 기준 클립에 남긴다.
        scene.base.attributes.Clear();
        Array<ClipAttributeTrack> tracks(scene.allocator);
        REQUIRE(WriteClipPlaybackAttributes(scene.playback.attributes.View(), tracks));
        REQUIRE(ReadClipPlaybackAttributes(tracks.View(), scene.base.attributes));
        for (ClipPlaybackAttribute& attribute : scene.playback.attributes) {
            const usize before = attribute.times.Size();
            FoldClipAttributeKeys(attribute);
            dropped += static_cast<uint32>(before - attribute.times.Size());
        }

        REQUIRE(scene.Bind({Root}));
        for (uint32 step = 0; step < 40; ++step) {
            const double seconds = 0.09 * static_cast<double>(step);
            REQUIRE(EvaluateClipAttributes(scene.binding, scene.playback, scene.required, seconds,
                                           scene.values));
            REQUIRE(EvaluateClipAttributes(scene.baseBinding, scene.base, scene.required, seconds,
                                           scene.scratch));
            REQUIRE(scene.values.Size() == 6);
            CHECK(IsNearAttributeSet(scene.values, scene.scratch, Tolerance));
        }
    }

    CHECK(dropped > 0);
}

TEST(AnimationAttributeClip_AllocatesOnlyOnce) {
    ClipAttributeScene scene;
    for (const char* name : {"alpha", "zeta", "grip"}) {
        scene.Add(scene.playback, "root", StringView(name), AnimationAttributeType::Float, {0.0f},
                  {1.0f});
        scene.Add(scene.base, "root", StringView(name), AnimationAttributeType::Float, {0.0f},
                  {1.0f});
    }

    REQUIRE(scene.Bind({Root, Hand}));
    NFailAllocator failing(scene.allocator);
    AnimationAttributeSet values(failing);
    AnimationAttributeSet scratch(failing);
    const AdditiveClipInput input = scene.Input(AdditiveBasePose::Frame);
    const auto evaluate = [&]() noexcept {
        return EvaluateAdditiveClipAttributes(scene.binding, scene.playback, scene.required, 0.0,
                                              input, values, scratch);
    };
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        AnimationAttributeSet empty(failing);
        AnimationAttributeSet emptyScratch(failing);
        failing.FailOnAttempt(attempt);
        CHECK(EvaluateAdditiveClipAttributes(scene.binding, scene.playback, scene.required, 0.0,
                                             input, empty, emptyScratch)
                  .Error() == ErrorCode::OutOfMemory);
    }

    failing.DisableFailure();
    REQUIRE(evaluate());
    failing.FailFromAttempt(1);
    CHECK(evaluate());
    CHECK(values.Size() == 3);
}

// 재생 자료의 클립은 가산이면 차이를, 아니면 값을 낸다.
TEST(AnimationAttributeClip_FollowsTheSharedClip) {
    ClipAttributeScene scene;
    scene.Add(scene.playback, "root", "Glow", AnimationAttributeType::Float, {0.0f}, {5.0f});
    scene.Add(scene.base, "root", "Glow", AnimationAttributeType::Float, {0.0f}, {2.0f});
    REQUIRE(scene.Bind({Root}));
    AnimationClipData additive(scene.allocator);
    additive.additiveType = AdditiveType::LocalSpace;
    additive.additiveBasePose = AdditiveBasePose::Frame;
    additive.playback = Move(scene.playback);
    AnimationClipData plain(scene.allocator);
    plain.playback = Move(scene.base);
    auto first = SharedPtr<AnimationClipData>::TryMake(scene.allocator, Move(additive));
    auto second = SharedPtr<AnimationClipData>::TryMake(scene.allocator, Move(plain));
    REQUIRE(first && second);
    SharedAnimationClip clips[2];
    clips[0].data = Move(first).Value();
    clips[0].baseClip = 1;
    clips[1].data = Move(second).Value();
    Array<ClipBinding> bindings(scene.allocator);
    REQUIRE(bindings.TryPushBack(Move(scene.binding)));
    REQUIRE(bindings.TryPushBack(Move(scene.baseBinding)));
    const float expected[] = {3.0f, 2.0f};
    for (uint32 clip = 0; clip < 2; ++clip) {
        REQUIRE(EvaluateSharedAnimationClipAttributes(scene.required, clips, bindings.View(), clip,
                                                      0.0, nullptr, scene.values, scene.scratch));
        REQUIRE(scene.values.Size() == 1);
        CHECK(scene.values.Values()[0].value.Get<float>() == expected[clip]);
    }
}

TEST(AnimationAttributeClip_BindingReportsAllocationFailures) {
    ClipAttributeScene scene;
    scene.Add(scene.playback, "root", "Glow", AnimationAttributeType::Float, {0.0f}, {1.0f});
    REQUIRE(scene.Bind({Root}));
    REQUIRE(scene.binding.Attributes().Size() == 1);
    NFailAllocator failing(scene.allocator);
    ClipBinding binding(failing);
    ClipBindingReport report(scene.allocator);
    uint64 attempt = 1;
    for (; attempt < 20; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto built =
            BuildClipBinding(scene.bones, scene.skeleton, scene.playback, Name{}, binding, report);
        if (built) {
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(binding.Attributes().IsEmpty());
    }

    // 비율과 속성의 자리 둘이다.
    CHECK(attempt == 3);
    CHECK(binding.Attributes().Size() == 1);
}

} // namespace animation_attribute_clip_tests_file
} // namespace rocks::test
