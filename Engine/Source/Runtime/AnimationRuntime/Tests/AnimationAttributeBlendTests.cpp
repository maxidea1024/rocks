#include "AnimationAttributeTestSupport.h"
#include <AnimationRuntime/Attributes/AnimationAttributeAccumulator.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AR7a 시험이다(Docs/Design/AnimationRuntime 10.10절): 속성의 섞기, 차이, 보간.
namespace rocks::test {
namespace animation_attribute_blend_tests_file {

constexpr float Tolerance = 1.0e-5f;
constexpr uint16 BoneCount = 6;
constexpr usize MaxSources = 4;
constexpr int32 MaxInt = NumericLimits<int32>::Max();
constexpr int32 MinInt = NumericLimits<int32>::Min();
constexpr auto Blend = AnimationAttributeBlendMode::Blend;
constexpr auto Override = AnimationAttributeBlendMode::Override;

struct Sample {
    AnimationAttributeValue value;
    double weight = 0.0;
};

AnimationAttributeValue BlendSamples(std::initializer_list<Sample> samples, double total,
                                     AnimationAttributeBlendMode mode = Blend) noexcept {
    AnimationAttributeAccumulator blended;
    for (const Sample& sample : samples) {
        blended.Add(sample.value, mode, sample.weight);
    }

    return blended.Finish(total);
}

Transform3f TransformOf(float degrees, const Vec3& translation, const Vec3& scale) noexcept {
    return Transform3f(AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), degrees), translation, scale);
}

// 난수로 만든 값이다. 회전은 서로 반대 부호로도 나온다.
AnimationAttributeValue RandomValue(AnimationAttributeFixture& fixture, RandomStream& random,
                                    AnimationAttributeType type) noexcept {
    const auto number = [&]() noexcept { return random.NextFloatInRange(-10.0f, 10.0f); };
    // 축이 서로 달라 곱의 순서가 뒤집히면 값이 달라진다.
    const Vec3 axes[] = {Vec3(0.6f, 0.0f, 0.8f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.8f, -0.6f, 0.0f)};
    const auto rotation = [&]() noexcept {
        const Quat turned = AttributeRotation(axes[random.NextUInt32Below(3)],
                                              random.NextFloatInRange(-80.0f, 80.0f));
        return random.NextBool() ? turned : Quat(-turned.x, -turned.y, -turned.z, -turned.w);
    };
    switch (type) {
    case AnimationAttributeType::Float:
        break;
    case AnimationAttributeType::Int:
        return random.NextInt32InRange(-100, 100);
    case AnimationAttributeType::Vector:
        return Vec3(number(), number(), number());
    case AnimationAttributeType::Quaternion:
        return rotation();
    case AnimationAttributeType::Transform:
        return Transform3f(rotation(), Vec3(number(), number(), number()),
                           Vec3(random.NextFloatInRange(0.5f, 2.0f),
                                random.NextFloatInRange(0.5f, 2.0f),
                                random.NextFloatInRange(0.5f, 2.0f)));
    case AnimationAttributeType::Text: {
        const char letter = static_cast<char>('a' + random.NextUInt32Below(8));
        return fixture.Text(StringView(&letter, 1));
    }
    }

    return number();
}

bool FillRandom(AnimationAttributeFixture& fixture, RandomStream& random,
                AnimationAttributeSet& out) noexcept {
    out.Clear();
    for (uint16 bone = 0; bone < BoneCount; ++bone) {
        for (usize name = 0; name < AnimationAttributeFixture::NameCount; ++name) {
            const auto type = static_cast<AnimationAttributeType>(
                random.NextUInt32Below(AnimationAttributeTypeCount));
            if (random.NextBool() &&
                !out.TrySet(bone, fixture.ids[name], RandomValue(fixture, random, type),
                            name == 3 ? Override : Blend)) {
                return false;
            }
        }
    }

    return true;
}

// 규칙을 그대로 옮긴 느린 계산이다. 엔진의 계산 함수를 부르지 않는다.
namespace reference {

struct Rotation {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

Rotation Read(const Quat& value) noexcept {
    return {static_cast<double>(value.x), static_cast<double>(value.y),
            static_cast<double>(value.z), static_cast<double>(value.w)};
}

Quat Unit(const Rotation& value) noexcept {
    const double length =
        math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z + value.w * value.w);
    return Quat(static_cast<float>(value.x / length), static_cast<float>(value.y / length),
                static_cast<float>(value.z / length), static_cast<float>(value.w / length));
}

// first를 먼저, second를 나중에 돌린 회전이다.
Rotation Then(const Rotation& first, const Rotation& second) noexcept {
    const Rotation& a = second;
    const Rotation& b = first;
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// 가까운 쪽 부호로 weight만큼 더한다.
void Gather(Rotation& sum, const Rotation& value, double weight) noexcept {
    const double dot = sum.x * value.x + sum.y * value.y + sum.z * value.z + sum.w * value.w;
    const double signedWeight = dot < 0.0 ? -weight : weight;
    sum.x += value.x * signedWeight;
    sum.y += value.y * signedWeight;
    sum.z += value.z * signedWeight;
    sum.w += value.w * signedWeight;
}

int32 Round(double value) noexcept {
    const double rounded = value < 0.0 ? -math::Floor(0.5 - value) : math::Floor(value + 0.5);
    return static_cast<int32>(
        math::Clamp(rounded, static_cast<double>(MinInt), static_cast<double>(MaxInt)));
}

// 값이 없는 pose는 nullptr이다. 가중은 모두 센다.
AnimationAttributeValue Mix(const AnimationAttributeValue* const* values, const double* weights,
                            usize count, AnimationAttributeType type,
                            AnimationAttributeBlendMode mode) noexcept {
    usize top = count;
    double total = 0.0;
    double missing = 0.0;
    for (usize index = 0; index < count; ++index) {
        total += weights[index];
        if (values[index] == nullptr) {
            missing += weights[index];
        } else if (top == count || weights[index] > weights[top]) {
            top = index;
        }
    }

    if (mode == Override || type == AnimationAttributeType::Text) {
        return *values[top];
    }

    double number = 0.0;
    double vector[3] = {};
    double scale[3] = {missing, missing, missing};
    Rotation rotation{0.0, 0.0, 0.0, 0.0};
    for (usize index = 0; index < count; ++index) {
        if (values[index] == nullptr) {
            continue;
        }

        const AnimationAttributeValue& value = *values[index];
        const double weight = weights[index];
        const auto gather = [weight](double* sums, const Vec3& from) noexcept {
            sums[0] += static_cast<double>(from.x) * weight;
            sums[1] += static_cast<double>(from.y) * weight;
            sums[2] += static_cast<double>(from.z) * weight;
        };
        if (const float* real = value.TryGet<float>()) {
            number += static_cast<double>(*real) * weight;
        } else if (const int32* integer = value.TryGet<int32>()) {
            number += static_cast<double>(*integer) * weight;
        } else if (const Vec3* moved = value.TryGet<Vec3>()) {
            gather(vector, *moved);
        } else if (const Quat* turned = value.TryGet<Quat>()) {
            Gather(rotation, Read(*turned), weight);
        } else if (const Transform3f* transform = value.TryGet<Transform3f>()) {
            gather(vector, transform->translation);
            gather(scale, transform->scale);
            Gather(rotation, Read(transform->rotation), weight);
        }
    }

    Gather(rotation, Rotation{}, missing);
    const auto toVector = [](const double* sums) noexcept {
        return Vec3(static_cast<float>(sums[0]), static_cast<float>(sums[1]),
                    static_cast<float>(sums[2]));
    };
    switch (type) {
    case AnimationAttributeType::Int:
        return Round(math::Abs(total - 1.0) <= 1.0e-5 ? number / total : number);
    case AnimationAttributeType::Vector:
        return toVector(vector);
    case AnimationAttributeType::Quaternion:
        return Unit(rotation);
    case AnimationAttributeType::Transform:
        return Transform3f(Unit(rotation), toVector(vector), toVector(scale));
    case AnimationAttributeType::Float:
    case AnimationAttributeType::Text:
        break;
    }

    return static_cast<float>(number);
}

Quat RotationAfter(const Quat& value, const Quat& delta, double weight) noexcept {
    const Rotation turned = Read(delta);
    const double identity = (turned.w < 0.0 ? -1.0 : 1.0) * (1.0 - weight);
    const Rotation partial = Read(Unit(
        {turned.x * weight, turned.y * weight, turned.z * weight, turned.w * weight + identity}));
    return Unit(Then(Read(value), partial));
}

float ScaleAfter(float value, float ratio, double weight) noexcept {
    return static_cast<float>(static_cast<double>(value) *
                              (1.0 + (static_cast<double>(ratio) - 1.0) * weight));
}

// value에 delta를 weight만큼 더한다. 글은 다루지 않는다.
AnimationAttributeValue Add(const AnimationAttributeValue& value,
                            const AnimationAttributeValue& delta, float weight) noexcept {
    const double amount = static_cast<double>(weight);
    if (const int32* integer = value.TryGet<int32>()) {
        return Round(static_cast<double>(*integer) +
                     static_cast<double>(delta.Get<int32>()) * amount);
    }

    if (const Vec3* vector = value.TryGet<Vec3>()) {
        return *vector + delta.Get<Vec3>() * weight;
    }

    if (const Quat* rotation = value.TryGet<Quat>()) {
        return RotationAfter(*rotation, delta.Get<Quat>(), amount);
    }

    if (const Transform3f* transform = value.TryGet<Transform3f>()) {
        const Transform3f& change = delta.Get<Transform3f>();
        return Transform3f(RotationAfter(transform->rotation, change.rotation, amount),
                           transform->translation + change.translation * weight,
                           Vec3(ScaleAfter(transform->scale.x, change.scale.x, amount),
                                ScaleAfter(transform->scale.y, change.scale.y, amount),
                                ScaleAfter(transform->scale.z, change.scale.z, amount)));
    }

    return value.Get<float>() + delta.Get<float>() * weight;
}

} // namespace reference

// 있을 수 있는 모든 열쇠에 visit(열쇠)를 부른다.
template <typename Visit>
void ForEachKey(const AnimationAttributeFixture& fixture, const Visit& visit) noexcept {
    for (uint16 bone = 0; bone < BoneCount; ++bone) {
        for (const Name& name : fixture.ids) {
            for (uint32 type = 0; type < AnimationAttributeTypeCount; ++type) {
                visit(AnimationAttributeKey{bone, name, static_cast<AnimationAttributeType>(type)});
            }
        }
    }
}

AnimationAttributeBlendMode ModeOf(const AnimationAttributeFixture& fixture, Name name) noexcept {
    return name == fixture.ids[3] ? Override : Blend;
}

// 모든 열쇠를 하나씩 찾아 섞는다. weights는 [묶음][본]이다.
bool BlendByLookup(const AnimationAttributeFixture& fixture,
                   const AnimationAttributeSet* const* sources, const float (*weights)[BoneCount],
                   usize count, AnimationAttributeSet& out) noexcept {
    out.Clear();
    bool isStored = true;
    ForEachKey(fixture, [&](const AnimationAttributeKey& key) noexcept {
        const AnimationAttributeValue* values[MaxSources] = {};
        double counted[MaxSources] = {};
        usize used = 0;
        bool hasValue = false;
        for (usize index = 0; index < count; ++index) {
            const float weight = weights[index][key.bone];
            if (weight > 1.0e-5f) {
                values[used] = sources[index]->Find(key);
                counted[used] = static_cast<double>(weight);
                hasValue = hasValue || values[used] != nullptr;
                ++used;
            }
        }

        if (hasValue) {
            const AnimationAttributeBlendMode mode = ModeOf(fixture, key.name);
            isStored =
                isStored && out.TrySet(key.bone, key.name,
                                       reference::Mix(values, counted, used, key.type, mode), mode);
        }
    });
    return isStored;
}

TEST(AnimationAttributeAccumulator_BlendsNumbersByWeight) {
    CHECK(Near(BlendSamples({{2.0f, 0.25}, {6.0f, 0.75}}, 1.0).Get<float>(), 5.0f, Tolerance));
    CHECK(Near(BlendSamples({{2.0f, 0.25}}, 1.0).Get<float>(), 0.5f, Tolerance));
    // 가중의 합이 1이 아니어도 나누지 않는다.
    CHECK(Near(BlendSamples({{2.0f, 1.0}, {6.0f, 1.0}}, 2.0).Get<float>(), 8.0f, Tolerance));
    CHECK(IsNearVector(
        BlendSamples({{Vec3(1.0f, 2.0f, 3.0f), 0.5}, {Vec3(3.0f, 2.0f, 1.0f), 0.5}}, 1.0)
            .Get<Vec3>(),
        Vec3(2.0f, 2.0f, 2.0f), Tolerance));
    // 하나를 가중 1로 더하면 비트까지 그대로다.
    const Quat rotation = AttributeRotation(Vec3(0.6f, 0.0f, 0.8f), 33.0f);
    CHECK(BlendSamples({{rotation, 1.0}}, 1.0).Get<Quat>() == rotation);
}

TEST(AnimationAttributeAccumulator_RoundsIntegersOnce) {
    CHECK(BlendSamples({{int32{1}, 0.5}, {int32{1}, 0.5}}, 1.0).Get<int32>() == 1);
    CHECK(BlendSamples({{int32{1}, 0.3}, {int32{2}, 0.3}, {int32{2}, 0.4}}, 1.0).Get<int32>() == 2);
    CHECK(BlendSamples({{int32{1}, 0.5}}, 1.0).Get<int32>() == 1);
    CHECK(BlendSamples({{int32{-1}, 0.5}}, 1.0).Get<int32>() == -1);
    CHECK(BlendSamples({{int32{1}, 0.49}}, 1.0).Get<int32>() == 0);
    // float 가중의 합은 1과 조금 다르다. 같은 정수끼리는 커도 그대로다.
    const auto weight = [](float value) noexcept { return static_cast<double>(value); };
    const double total = weight(0.1f) + weight(0.2f) + weight(0.7f);
    CHECK(total != 1.0);
    for (const int32 value : {MaxInt, MinInt, MaxInt - 1, 123456789}) {
        CHECK(BlendSamples({{value, weight(0.1f)}, {value, weight(0.2f)}, {value, weight(0.7f)}},
                           total)
                  .Get<int32>() == value);
    }

    // 범위를 넘으면 끝 값이다.
    CHECK(BlendSamples({{MaxInt, 1.0}, {MaxInt, 1.0}}, 2.0).Get<int32>() == MaxInt);
    CHECK(BlendSamples({{MinInt, 1.0}, {MinInt, 1.0}}, 2.0).Get<int32>() == MinInt);
}

TEST(AnimationAttributeAccumulator_BlendsRotationsTheShortWay) {
    const Vec3 axis(0.0f, 0.0f, 1.0f);
    const Quat first = AttributeRotation(axis, 20.0f);
    const Quat second = AttributeRotation(axis, 60.0f);
    const Quat opposite(-second.x, -second.y, -second.z, -second.w);
    const Quat middle = AttributeRotation(axis, 40.0f);
    CHECK(IsNearRotation(BlendSamples({{first, 0.5}, {second, 0.5}}, 1.0).Get<Quat>(), middle,
                         Tolerance));
    CHECK(IsNearRotation(BlendSamples({{first, 0.5}, {opposite, 0.5}}, 1.0).Get<Quat>(), middle,
                         Tolerance));
    // 없는 pose는 단위 회전을 가진 것으로 본다. 부호가 반대여도 같다.
    const Quat half = AttributeRotation(axis, 30.0f);
    CHECK(IsNearRotation(BlendSamples({{second, 0.5}}, 1.0).Get<Quat>(), half, Tolerance));
    CHECK(IsNearRotation(BlendSamples({{opposite, 0.5}}, 1.0).Get<Quat>(), half, Tolerance));
    // 가중의 합이 아주 작아도 길이가 1이다.
    const Quat small = BlendSamples({{second, 2.0e-5}}, 2.0e-5).Get<Quat>();
    CHECK(IsNearRotation(small, second, Tolerance));
}

TEST(AnimationAttributeAccumulator_FillsMissingTransformsWithIdentity) {
    const Transform3f value = TransformOf(60.0f, Vec3(4.0f, 0.0f, 0.0f), Vec3(3.0f, 1.0f, 1.0f));
    const Transform3f half = BlendSamples({{value, 0.5}}, 1.0).Get<Transform3f>();
    CHECK(IsNearVector(half.translation, Vec3(2.0f, 0.0f, 0.0f), Tolerance));
    CHECK(IsNearVector(half.scale, Vec3(2.0f, 1.0f, 1.0f), Tolerance));
    CHECK(
        IsNearRotation(half.rotation, AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), 30.0f), Tolerance));

    // 가진 pose의 가중이 0으로 갈 때 기본값으로 이어진다.
    const Transform3f faint = BlendSamples({{value, 2.0e-5}}, 1.0).Get<Transform3f>();
    CHECK(IsNearVector(faint.scale, Vec3::One(), 1.0e-4f));
    CHECK(IsNearVector(faint.translation, Vec3::Zero(), 1.0e-4f));
    CHECK(IsNearRotation(faint.rotation, Quat::Identity(), 1.0e-4f));
}

TEST(AnimationAttributeAccumulator_IgnoresFaintPoses) {
    AnimationAttributeAccumulator blended;
    blended.Add(5.0f, Blend, 0.0);
    blended.Add(5.0f, Blend, -1.0);
    blended.Add(5.0f, Blend, 9.0e-6);
    blended.Add(5.0f, Blend, platform::PlatformMath::QuietNaN<double>());
    CHECK(blended.IsEmpty());
    blended.Add(5.0f, Blend, 1.1e-5);
    CHECK(!blended.IsEmpty());
}

TEST(AnimationAttributeAccumulator_OverridesWithTheHeaviestPose) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(BlendSamples({{int32{3}, 0.4}, {int32{8}, 0.6}}, 1.0, Override).Get<int32>() == 8);
    // 같으면 앞의 것이고, 하나만 가지면 가중이 작아도 그 값이다.
    CHECK(BlendSamples({{int32{3}, 0.5}, {int32{8}, 0.5}}, 1.0, Override).Get<int32>() == 3);
    CHECK(BlendSamples({{int32{3}, 0.1}}, 1.0, Override).Get<int32>() == 3);
    // 글은 방식이 Blend여도 고른다.
    CHECK(IsSameAnimationAttributeValue(
        BlendSamples({{fixture.Text("a"), 0.2}, {fixture.Text("b"), 0.5}, {fixture.Text("c"), 0.3}},
                     1.0),
        fixture.Text("b")));
}

TEST(AnimationAttributeBlender_MatchesLookingUpEveryKey) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(7351);
    AnimationAttributeSet sets[MaxSources] = {
        AnimationAttributeSet(fixture.allocator), AnimationAttributeSet(fixture.allocator),
        AnimationAttributeSet(fixture.allocator), AnimationAttributeSet(fixture.allocator)};
    const AnimationAttributeSet* const sources[MaxSources] = {&sets[0], &sets[1], &sets[2],
                                                              &sets[3]};
    AnimationAttributeBlender blender(fixture.allocator);
    AnimationAttributeSet blended(fixture.allocator);
    AnimationAttributeSet expected(fixture.allocator);
    for (uint32 round = 0; round < 200; ++round) {
        const usize count = 1 + random.NextUInt32Below(MaxSources);
        const bool isPerBone = random.NextBool();
        float weights[MaxSources][BoneCount] = {};
        for (usize index = 0; index < count; ++index) {
            REQUIRE(FillRandom(fixture, random, sets[index]));
            // 문턱의 앞뒤도 넣는다.
            const float faint[] = {0.0f, 0.9e-5f, 1.1e-5f};
            const uint32 choice = random.NextUInt32Below(9);
            const float shared = choice < 3 ? faint[choice] : random.NextFloat01();
            for (float& weight : weights[index]) {
                weight = isPerBone ? random.NextFloat01() : shared;
            }
        }

        blender.Begin();
        for (usize index = 0; index < count; ++index) {
            if (isPerBone) {
                REQUIRE(blender.TryAdd(sets[index],
                                       [&](uint16 bone) noexcept { return weights[index][bone]; }));
            } else {
                REQUIRE(blender.TryAdd(sets[index], weights[index][0]));
            }
        }

        if (isPerBone) {
            REQUIRE(blender.TryFinish(
                [&](uint16 bone) noexcept {
                    double total = 0.0;
                    for (usize index = 0; index < count; ++index) {
                        total += AnimationAttributeBlender::CountedWeight(weights[index][bone]);
                    }

                    return total;
                },
                blended));
        } else {
            REQUIRE(blender.TryFinish(blended));
        }

        REQUIRE(BlendByLookup(fixture, sources, weights, count, expected));
        CHECK(IsNearAttributeSet(blended, expected, Tolerance));
    }
}

TEST(AnimationAttributeBlend_MatchesLookingUpEveryKey) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(91);
    AnimationAttributeSet first(fixture.allocator);
    AnimationAttributeSet second(fixture.allocator);
    AnimationAttributeSet expected(fixture.allocator);
    const AnimationAttributeSet* const sources[] = {&first, &second};
    for (uint32 round = 0; round < 200; ++round) {
        REQUIRE(FillRandom(fixture, random, first));
        REQUIRE(FillRandom(fixture, random, second));
        const float alpha = random.NextFloatInRange(0.001f, 0.999f);
        float weights[2][BoneCount] = {};
        for (uint16 bone = 0; bone < BoneCount; ++bone) {
            weights[0][bone] = 1.0f - alpha;
            weights[1][bone] = alpha;
        }

        REQUIRE(BlendByLookup(fixture, sources, weights, 2, expected));
        REQUIRE(BlendAnimationAttributes(first, second, alpha));
        CHECK(IsNearAttributeSet(first, expected, Tolerance));
    }
}

TEST(AnimationAttributeBlend_KeepsTheEndsExactly) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(5);
    AnimationAttributeSet first(fixture.allocator);
    AnimationAttributeSet second(fixture.allocator);
    AnimationAttributeSet result(fixture.allocator);
    REQUIRE(FillRandom(fixture, random, first));
    REQUIRE(FillRandom(fixture, random, second));
    for (const float alpha : {0.0f, 1.0e-5f, -1.0f, platform::PlatformMath::QuietNaN<float>()}) {
        REQUIRE(result.TryAssign(first));
        REQUIRE(BlendAnimationAttributes(result, second, alpha));
        CHECK(IsNearAttributeSet(result, first, 0.0f));
        REQUIRE(InterpolateAnimationAttributes(result, second, alpha));
        CHECK(IsNearAttributeSet(result, first, 0.0f));
    }

    for (const float alpha : {1.0f, 1.0f - 1.0e-6f, 3.0f}) {
        REQUIRE(result.TryAssign(first));
        REQUIRE(BlendAnimationAttributes(result, second, alpha));
        CHECK(IsNearAttributeSet(result, second, 0.0f));
        REQUIRE(result.TryAssign(first));
        REQUIRE(InterpolateAnimationAttributes(result, second, alpha));
        CHECK(IsNearAttributeSet(result, second, 0.0f));
    }
}

TEST(AnimationAttributeAdditive_TurnsAfterTheBase) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationAttributeKey key = {300, fixture.ids[0], AnimationAttributeType::Quaternion};
    const Quat base = AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), 90.0f);
    const Quat delta = AttributeRotation(Vec3(1.0f, 0.0f, 0.0f), 60.0f);
    const Quat value =
        reference::Unit(reference::Then(reference::Read(base), reference::Read(delta)));
    AnimationAttributeSet changed(fixture.allocator);
    AnimationAttributeSet from(fixture.allocator);
    REQUIRE(changed.TrySet(key.bone, key.name, value));
    REQUIRE(from.TrySet(key.bone, key.name, base));
    // 255를 넘는 본도 44번(300 − 256)과 다르다.
    REQUIRE(from.TrySet(44, key.name, delta));
    REQUIRE(ConvertAnimationAttributesToAdditive(changed, from));
    REQUIRE(changed.Size() == 2);
    CHECK(IsNearRotation(changed.Find(key)->Get<Quat>(), delta, Tolerance));
    CHECK(IsNearRotation(
        changed.Find({44, key.name, AnimationAttributeType::Quaternion})->Get<Quat>(),
        delta.Conjugate(), Tolerance));
}

TEST(AnimationAttributeAdditive_MatchesLookingUpEveryKey) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(23);
    AnimationAttributeSet start(fixture.allocator);
    AnimationAttributeSet delta(fixture.allocator);
    AnimationAttributeSet result(fixture.allocator);
    AnimationAttributeSet expected(fixture.allocator);
    for (uint32 round = 0; round < 200; ++round) {
        REQUIRE(FillRandom(fixture, random, start));
        REQUIRE(FillRandom(fixture, random, delta));
        const bool isPerBone = random.NextBool();
        float weights[BoneCount] = {};
        const float shared = random.NextFloatInRange(0.01f, 0.99f);
        for (float& weight : weights) {
            weight = !isPerBone                       ? shared
                     : random.NextUInt32Below(3) == 0 ? 0.0f
                                                      : random.NextFloat01();
        }

        expected.Clear();
        bool isStored = true;
        ForEachKey(fixture, [&](const AnimationAttributeKey& key) noexcept {
            const AnimationAttributeValue* own = start.Find(key);
            const AnimationAttributeValue* change = delta.Find(key);
            const float weight = weights[key.bone];
            if (change != nullptr && !(weight > 1.0e-5f)) {
                change = nullptr;
            }

            if (own == nullptr && change == nullptr) {
                return;
            }

            AnimationAttributeValue value =
                own != nullptr ? *own : DefaultAnimationAttributeValue(key.type);
            if (change != nullptr && key.type == AnimationAttributeType::Text) {
                value = own == nullptr || weight > 0.5f ? *change : *own;
            } else if (change != nullptr) {
                value = reference::Add(value, *change, weight);
            }

            isStored =
                isStored && expected.TrySet(key.bone, key.name, value, ModeOf(fixture, key.name));
        });
        REQUIRE(isStored);
        REQUIRE(result.TryAssign(start));
        if (isPerBone) {
            REQUIRE(AccumulateAdditiveAnimationAttributesByBone(result, delta, weights));
        } else {
            REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, shared));
        }

        CHECK(IsNearAttributeSet(result, expected, 2.0e-5f));
    }
}

TEST(AnimationAttributeAdditive_StopsAtTheEdges) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    const Name name = fixture.ids[0];
    AnimationAttributeSet delta(fixture.allocator);
    AnimationAttributeSet base(fixture.allocator);
    REQUIRE(delta.TrySet(0, name, MaxInt));
    REQUIRE(base.TrySet(0, name, MinInt));
    REQUIRE(delta.TrySet(1, name, TransformOf(30.0f, Vec3(1.0f, 0.0f, 0.0f), Vec3::One())));
    REQUIRE(base.TrySet(1, name, TransformOf(0.0f, Vec3::Zero(), Vec3(0.0f, 1.0f, 1.0f))));
    REQUIRE(ConvertAnimationAttributesToAdditive(delta, base));
    CHECK(delta.Values()[0].value.Get<int32>() == MaxInt);
    CHECK(IsNearVector(delta.Values()[1].value.Get<Transform3f>().scale, Vec3(0.0f, 1.0f, 1.0f),
                       Tolerance));

    // 1을 넘는 가중은 이동을 더 옮기지만 회전은 차이만큼에서 멈춘다.
    AnimationAttributeSet result(fixture.allocator);
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 2.0f));
    CHECK(result.Values()[0].value.Get<int32>() == MaxInt);
    const Transform3f& moved = result.Values()[1].value.Get<Transform3f>();
    CHECK(IsNearVector(moved.translation, Vec3(2.0f, 0.0f, 0.0f), Tolerance));
    CHECK(IsNearRotation(moved.rotation, AttributeRotation(Vec3(0.0f, 0.0f, 1.0f), 30.0f),
                         Tolerance));
}

TEST(AnimationAttributeAdditive_ReturnsToTheStart) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(17);
    AnimationAttributeSet value(fixture.allocator);
    AnimationAttributeSet base(fixture.allocator);
    AnimationAttributeSet delta(fixture.allocator);
    AnimationAttributeSet result(fixture.allocator);
    for (uint32 round = 0; round < 200; ++round) {
        REQUIRE(FillRandom(fixture, random, value));
        REQUIRE(FillRandom(fixture, random, base));
        REQUIRE(delta.TryAssign(value));
        REQUIRE(ConvertAnimationAttributesToAdditive(delta, base));
        REQUIRE(result.TryAssign(base));
        REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 1.0f));
        for (const AnimationAttribute& attribute : value.Values()) {
            const AnimationAttributeValue* found = result.Find(attribute.key);
            REQUIRE(found != nullptr);
            CHECK(IsNearAttribute(*found, attribute.value, 1.0e-4f));
        }

        // 기준에만 있던 것은 기본값이 된다. 글은 차이가 없으므로 그대로다.
        for (const AnimationAttribute& attribute : base.Values()) {
            if (value.Find(attribute.key) == nullptr) {
                const AnimationAttributeValue* found = result.Find(attribute.key);
                REQUIRE(found != nullptr);
                CHECK(IsNearAttribute(*found,
                                      attribute.key.type == AnimationAttributeType::Text
                                          ? attribute.value
                                          : DefaultAnimationAttributeValue(attribute.key.type),
                                      1.0e-4f));
            }
        }
    }
}

TEST(AnimationAttributeAdditive_KeepsOnlyTheClipsOwn) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    AnimationAttributeSet clip(fixture.allocator);
    AnimationAttributeSet base(fixture.allocator);
    REQUIRE(clip.TrySet(0, fixture.ids[0], 5.0f));
    REQUIRE(clip.TrySet(1, fixture.ids[0], 7.0f));
    REQUIRE(clip.TrySet(2, fixture.ids[0], fixture.Text("own")));
    REQUIRE(base.TrySet(0, fixture.ids[0], 2.0f));
    REQUIRE(base.TrySet(2, fixture.ids[0], fixture.Text("base")));
    REQUIRE(base.TrySet(3, fixture.ids[0], 9.0f));
    ConvertClipAnimationAttributesToAdditive(clip, base);
    REQUIRE(clip.Size() == 3);
    CHECK(clip.Values()[0].value.Get<float>() == 3.0f);
    CHECK(clip.Values()[1].value.Get<float>() == 7.0f);
    CHECK(IsSameAnimationAttributeValue(clip.Values()[2].value, fixture.Text("own")));
}

TEST(AnimationAttributeAdditive_ScalesByRatio) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    const Name name = fixture.ids[2];
    AnimationAttributeSet delta(fixture.allocator);
    AnimationAttributeSet base(fixture.allocator);
    REQUIRE(
        delta.TrySet(0, name, TransformOf(50.0f, Vec3(5.0f, 0.0f, 0.0f), Vec3(6.0f, 1.0f, 1.0f))));
    REQUIRE(
        base.TrySet(0, name, TransformOf(10.0f, Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 1.0f, 1.0f))));
    REQUIRE(ConvertAnimationAttributesToAdditive(delta, base));
    const AnimationAttributeKey key = {0, name, AnimationAttributeType::Transform};
    CHECK(IsNearAttribute(*delta.Find(key),
                          TransformOf(40.0f, Vec3(4.0f, 0.0f, 0.0f), Vec3(3.0f, 1.0f, 1.0f)),
                          Tolerance));

    // 반만 더하면 크기는 1과 3의 가운데인 2를 곱한다.
    AnimationAttributeSet result(fixture.allocator);
    REQUIRE(result.TryAssign(base));
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 0.5f));
    CHECK(IsNearAttribute(*result.Find(key),
                          TransformOf(30.0f, Vec3(3.0f, 0.0f, 0.0f), Vec3(4.0f, 1.0f, 1.0f)),
                          Tolerance));

    // 없던 속성에 더하면 기본값에 더한 것이다.
    result.Clear();
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 0.5f));
    CHECK(IsNearAttribute(*result.Find(key),
                          TransformOf(20.0f, Vec3(2.0f, 0.0f, 0.0f), Vec3(2.0f, 1.0f, 1.0f)),
                          Tolerance));
}

TEST(AnimationAttributeAdditive_ChoosesTexts) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationAttributeKey key = {0, fixture.ids[4], AnimationAttributeType::Text};
    AnimationAttributeSet delta(fixture.allocator);
    AnimationAttributeSet result(fixture.allocator);
    REQUIRE(delta.TrySet(0, key.name, fixture.Text("delta")));
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 1.0e-5f));
    CHECK(result.IsEmpty());
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 0.1f));
    CHECK(IsSameAnimationAttributeValue(*result.Find(key), fixture.Text("delta")));
    REQUIRE(result.TrySet(0, key.name, fixture.Text("own")));
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 0.5f));
    CHECK(IsSameAnimationAttributeValue(*result.Find(key), fixture.Text("own")));
    REQUIRE(AccumulateAdditiveAnimationAttributes(result, delta, 0.51f));
    CHECK(IsSameAnimationAttributeValue(*result.Find(key), fixture.Text("delta")));
}

TEST(AnimationAttributeAdditive_TakesTheWeightOfEachBone) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    AnimationAttributeSet delta(fixture.allocator);
    AnimationAttributeSet result(fixture.allocator);
    for (uint16 bone = 0; bone < 4; ++bone) {
        REQUIRE(delta.TrySet(bone, fixture.ids[0], 10.0f));
    }

    REQUIRE(result.TrySet(0, fixture.ids[0], 1.0f));
    REQUIRE(result.TrySet(2, fixture.ids[0], 1.0f));
    REQUIRE(result.TrySet(5, fixture.ids[1], 4.0f));
    const float weights[] = {0.0f, 0.0f, 0.5f, 0.25f, 0.0f, 0.0f};
    REQUIRE(AccumulateAdditiveAnimationAttributesByBone(result, delta, weights));
    // 본 1은 없었고 가중도 0이므로 생기지 않는다.
    REQUIRE(result.Size() == 4);
    CHECK(result.Values()[0].key.bone == 0 && result.Values()[0].value.Get<float>() == 1.0f);
    CHECK(result.Values()[1].key.bone == 2 && result.Values()[1].value.Get<float>() == 6.0f);
    CHECK(result.Values()[2].key.bone == 3 && result.Values()[2].value.Get<float>() == 2.5f);
    CHECK(result.Values()[3].key.bone == 5 && result.Values()[3].value.Get<float>() == 4.0f);
}

TEST(AnimationAttributeInterpolation_MovesTowardTheGoal) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    const Name name = fixture.ids[0];
    AnimationAttributeSet start(fixture.allocator);
    AnimationAttributeSet goal(fixture.allocator);
    // 방식이 Override여도 실수는 이어서 움직인다.
    REQUIRE(start.TrySet(0, name, 0.0f, Override));
    REQUIRE(goal.TrySet(0, name, 8.0f, Override));
    REQUIRE(start.TrySet(1, name, int32{2}));
    REQUIRE(goal.TrySet(1, name, int32{9}));
    REQUIRE(start.TrySet(2, name, fixture.Text("old")));
    REQUIRE(goal.TrySet(3, name, fixture.Text("new")));
    REQUIRE(start.TrySet(4, name, 4.0f));
    REQUIRE(goal.TrySet(5, name, 4.0f));

    AnimationAttributeSet result(fixture.allocator);
    REQUIRE(result.TryAssign(start));
    REQUIRE(InterpolateAnimationAttributes(result, goal, 0.25f));
    REQUIRE(result.Size() == 5);
    CHECK(Near(result.Values()[0].value.Get<float>(), 2.0f, Tolerance));
    CHECK(result.Values()[1].value.Get<int32>() == 2);
    CHECK(IsSameAnimationAttributeValue(result.Values()[2].value, fixture.Text("old")));
    CHECK(result.Values()[3].key.bone == 4);
    CHECK(Near(result.Values()[3].value.Get<float>(), 3.0f, Tolerance));
    CHECK(Near(result.Values()[4].value.Get<float>(), 1.0f, Tolerance));

    REQUIRE(result.TryAssign(start));
    REQUIRE(InterpolateAnimationAttributes(result, goal, 0.75f));
    REQUIRE(result.Size() == 5);
    CHECK(Near(result.Values()[0].value.Get<float>(), 6.0f, Tolerance));
    CHECK(result.Values()[1].value.Get<int32>() == 9);
    CHECK(result.Values()[2].key.bone == 3);
    CHECK(IsSameAnimationAttributeValue(result.Values()[2].value, fixture.Text("new")));
    CHECK(Near(result.Values()[3].value.Get<float>(), 1.0f, Tolerance));
    CHECK(Near(result.Values()[4].value.Get<float>(), 3.0f, Tolerance));
}

TEST(AnimationAttributeInterpolation_MatchesLookingUpEveryKey) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(41);
    AnimationAttributeSet start(fixture.allocator);
    AnimationAttributeSet goal(fixture.allocator);
    AnimationAttributeSet expected(fixture.allocator);
    for (uint32 round = 0; round < 200; ++round) {
        REQUIRE(FillRandom(fixture, random, start));
        REQUIRE(FillRandom(fixture, random, goal));
        const float alpha = random.NextFloatInRange(0.01f, 0.99f);
        const bool isPastHalf = alpha > 0.5f;
        expected.Clear();
        bool isStored = true;
        ForEachKey(fixture, [&](const AnimationAttributeKey& key) noexcept {
            const AnimationAttributeValue* values[] = {start.Find(key), goal.Find(key)};
            const AnimationAttributeValue* const chosen = values[isPastHalf ? 1 : 0];
            if (values[0] == nullptr && values[1] == nullptr) {
                return;
            }

            AnimationAttributeValue value = DefaultAnimationAttributeValue(key.type);
            if (key.type == AnimationAttributeType::Text ||
                key.type == AnimationAttributeType::Int) {
                if (chosen == nullptr && key.type == AnimationAttributeType::Text) {
                    return;
                }

                value = chosen != nullptr ? *chosen : value;
            } else {
                const double weights[] = {1.0 - static_cast<double>(alpha),
                                          static_cast<double>(alpha)};
                value = reference::Mix(values, weights, 2, key.type, Blend);
            }

            isStored =
                isStored && expected.TrySet(key.bone, key.name, value, ModeOf(fixture, key.name));
        });
        REQUIRE(isStored);
        REQUIRE(InterpolateAnimationAttributes(start, goal, alpha));
        CHECK(IsNearAttributeSet(start, expected, Tolerance));
    }
}

TEST(AnimationAttributeBlender_IgnoresFaintPosesInTheTotal) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    AnimationAttributeSet source(fixture.allocator);
    REQUIRE(source.TrySet(0, fixture.ids[0], int32{100000000}));
    AnimationAttributeBlender blender(fixture.allocator);
    AnimationAttributeSet result(fixture.allocator);
    REQUIRE(blender.TryAdd(source, 0.999995f));
    REQUIRE(blender.TryAdd(source, 0.000005f));
    REQUIRE(blender.TryFinish(result));
    CHECK(result.Values()[0].value.Get<int32>() == 100000000);

    // 다시 시작하면 앞의 합을 버린다. 함수가 돌려주는 합은 float이어도 된다.
    blender.Begin();
    REQUIRE(blender.TryAdd(source, 0.5f));
    REQUIRE(blender.TryFinish(result));
    CHECK(result.Values()[0].value.Get<int32>() == 50000000);
    REQUIRE(blender.TryFinish([](uint16) noexcept { return 1.0f; }, result));
    CHECK(result.Values()[0].value.Get<int32>() == 50000000);
}

TEST(AnimationAttributeBlend_StaysWhenAllocationFails) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    NFailAllocator failing(fixture.allocator);
    AnimationAttributeSet target(failing);
    AnimationAttributeSet start(fixture.allocator);
    AnimationAttributeSet other(fixture.allocator);
    REQUIRE(start.TrySet(0, fixture.ids[0], 1.0f));
    REQUIRE(target.TryAssign(start));
    for (uint16 bone = 0; bone < 64; ++bone) {
        REQUIRE(other.TrySet(bone, fixture.ids[1], 1.0f));
    }

    failing.FailFromAttempt(1);
    CHECK(!BlendAnimationAttributes(target, other, 0.5f));
    CHECK(!BlendAnimationAttributes(target, other, 1.0f));
    CHECK(!ConvertAnimationAttributesToAdditive(target, other));
    CHECK(!AccumulateAdditiveAnimationAttributes(target, other, 0.5f));
    CHECK(!InterpolateAnimationAttributes(target, other, 0.5f));
    CHECK(IsNearAttributeSet(target, start, 0.0f));

    AnimationAttributeBlender blender(failing);
    failing.DisableFailure();
    REQUIRE(blender.TryAdd(start, 1.0f));
    failing.FailFromAttempt(1);
    CHECK(!blender.TryAdd(other, 1.0f));
    failing.DisableFailure();
    // 실패한 것은 더해지지 않았다.
    REQUIRE(blender.TryFinish(target));
    CHECK(IsNearAttributeSet(target, start, 0.0f));
    REQUIRE(blender.TryAdd(other, 1.0f));
    failing.FailFromAttempt(1);
    CHECK(!blender.TryFinish(target));
    CHECK(IsNearAttributeSet(target, start, 0.0f));
}

TEST(AnimationAttributeBlend_DoesNotAllocateAgain) {
    AnimationAttributeFixture fixture;
    REQUIRE(fixture.ready);
    RandomStream random(3);
    NFailAllocator counting(fixture.allocator);
    AnimationAttributeSet first(fixture.allocator);
    AnimationAttributeSet second(fixture.allocator);
    REQUIRE(FillRandom(fixture, random, first));
    REQUIRE(FillRandom(fixture, random, second));
    AnimationAttributeBlender blender(counting);
    AnimationAttributeSet result(counting);
    uint64 afterFirst = 0;
    counting.DisableFailure();
    for (uint32 frame = 0; frame < 4; ++frame) {
        blender.Begin();
        REQUIRE(blender.TryAdd(first, 0.5f));
        REQUIRE(blender.TryAdd(second, 0.5f));
        REQUIRE(blender.TryFinish(result));
        REQUIRE(result.TryAssign(first));
        REQUIRE(BlendAnimationAttributes(result, second, 0.5f));
        REQUIRE(ConvertAnimationAttributesToAdditive(result, second));
        REQUIRE(AccumulateAdditiveAnimationAttributes(result, first, 0.5f));
        REQUIRE(InterpolateAnimationAttributes(result, first, 0.5f));
        if (frame == 0) {
            afterFirst = counting.Attempts();
        }
    }

    CHECK(afterFirst > 0);
    CHECK(counting.Attempts() == afterFirst);
}

} // namespace animation_attribute_blend_tests_file
} // namespace rocks::test
