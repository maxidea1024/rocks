// 볼륨 라이트맵의 후처리 시험(Docs/Design/Ignis 14.18.7·14.18.10절): 울림 줄이기, 채우기의 손
// 계산과 차례, 단계 사이의 보간, 묻힌 벽돌과 오차 거두기, 맞닿은 벽돌의 이음매를 본다.
#include "BakeSerialSplitter.h"
#include "BakeVolumeTestTree.h"
#include "BakedVolumeView.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeVolumeSh.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Volume/DeringBakeVolumeSample.h>
#include <IgnisCore/Volume/FinishBakeVolume.h>
#include <IgnisCore/Volume/VolumeLightmapEncode.h>
#include <Platform/Memory.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <StaticLighting/Volume/VolumeLightmapDecode.h>
#include <stdio.h>

namespace rocks::ignis::test::finish_bake_volume_tests_file {

namespace {

VolumeLightmapSample SampleOf(const BakeVolumeSh& sh) noexcept {
    VolumeLightmapSample out;
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        out.shCoefficients[index] = sh.coefficients[index];
    }

    return out;
}

// 법선 normal인 면의 조도다(cos 로브의 띠 계수 π, 2π / 3, π / 4).
double IrradianceOf(const VolumeLightmapSample& sample, const Vec3& normal) noexcept {
    const BakeVolumeShBasis basis = BakeVolumeShBasisOf(normal);
    double sum = 0.0;
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        const double lobe = index == 0 ? BakePi : (index < 4 ? BakePi * 2.0 / 3.0 : BakePi / 4.0);
        sum += lobe * BakeLuma(sample.shCoefficients[index]) * basis.values[index];
    }

    return sum;
}

double LowestIrradiance(const VolumeLightmapSample& sample) noexcept {
    double lowest = 1.0e30;
    constexpr int32 Steps = 24;
    for (int32 x = -Steps; x <= Steps; ++x) {
        for (int32 y = -Steps; y <= Steps; ++y) {
            for (int32 z = -Steps; z <= Steps; ++z) {
                const Vec3 at(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                if (math::Max(math::Max(math::Abs(x), math::Abs(y)), math::Abs(z)) == Steps) {
                    lowest =
                        math::Min(lowest, IrradianceOf(sample, at.NormalizedOr(Vec3::UnitZ())));
                }
            }
        }
    }

    return lowest;
}

bool SameSample(const VolumeLightmapSample& left, const VolumeLightmapSample& right) noexcept {
    return platform::MemoryCompare(&left, &right, sizeof(VolumeLightmapSample)) == 0;
}

VolumeLightmapSample Value(float value) noexcept {
    VolumeLightmapSample out;
    for (Vec3& coefficient : out.shCoefficients) {
        coefficient = Vec3(value, value * 2.0f, value * 3.0f);
    }

    out.skyBentNormal = Vec3(value, -value, value);
    out.directionalLightShadowing = value;
    return out;
}

bool IsNear(const VolumeLightmapSample& sample, double value) noexcept {
    const double tolerance = 1.0e-5 * (1.0 + math::Abs(value));
    bool isNear = math::Abs(sample.directionalLightShadowing - value) < tolerance &&
                  math::Abs(sample.skyBentNormal.y + value) < tolerance;
    for (const Vec3& coefficient : sample.shCoefficients) {
        isNear = isNear && math::Abs(coefficient.x - value) < tolerance &&
                 math::Abs(coefficient.z - value * 3.0) < tolerance * 3.0;
    }

    return isNear;
}

// 자리의 일차 함수다. 삼선형 보간이 그대로 되살린다.
double LinearAt(const IntVec3& at) noexcept {
    return 1.0 + 0.01 * at.x + 0.02 * at.y - 0.005 * at.z;
}

// 모든 표본을 valueOf(벽돌, 표본점)로 채운다.
template <class Function>
void SetAll(BakeVolumeField& field, const Function& valueOf) noexcept {
    for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
        for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
            field.SetSample(brick, point, valueOf(brick, point));
            field.SetValid(brick, point);
        }
    }
}

uint32 FindBrick(const BakeVolumeField& field, uint32 step, const IntVec3& cell) noexcept {
    for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
        if (field.Bricks()[brick].step == step && field.Bricks()[brick].cell == cell) {
            return brick;
        }
    }

    CHECK(false);
    return 0;
}

uint8 RandomByte(RandomStream& random) noexcept {
    return static_cast<uint8>(random.NextUInt32Below(256));
}

// 인코딩의 범위 안에 고르게 흩어진 값이다.
VolumeLightmapSample RandomSample(RandomStream& random) noexcept {
    VolumeLightmapTexel texel;
    const float r = random.NextFloatInRange(0.1f, 8.0f);
    const float g = random.NextFloatInRange(0.1f, 8.0f);
    const float b = random.NextFloatInRange(0.1f, 8.0f);
    texel.ambient = Float3Packed::FromVector(Vec3(r, g, b));
    for (Color& color : texel.shCoefficients) {
        color.r = RandomByte(random);
        color.g = RandomByte(random);
        color.b = RandomByte(random);
        color.a = RandomByte(random);
    }

    texel.skyBentNormal.r = RandomByte(random);
    texel.skyBentNormal.g = RandomByte(random);
    texel.skyBentNormal.b = RandomByte(random);
    texel.directionalLightShadowing = RandomByte(random);
    return DecodeVolumeLightmapTexel(texel);
}

// 단계 0 벽돌을 차례로 온전한 것, 표본의 반이 무효인 것, 모두 무효인 것, 부모와 같은 것으로 둔다.
void SetWithGaps(BakeVolumeField& field, RandomStream& random) noexcept {
    uint32 kind = 0;
    for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
        const bool isFinest = field.Bricks()[brick].step == 0;
        kind = isFinest ? (kind + 1) % 4 : 0;
        for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
            const bool isHole = kind == 2 || (kind == 1 && random.NextUInt32Below(2) == 0);
            if (!isHole) {
                field.SetSample(brick, point,
                                kind == 3 ? field.SampleAt(1, field.Bricks()[brick].SampleAt(point))
                                          : RandomSample(random));
                field.SetValid(brick, point);
            }
        }
    }
}

// 두 값의 차이가 저장 값의 두 칸 안인지다. slack은 두 자리가 조금 떨어진 만큼이다.
bool IsWithinTwoSteps(const VolumeLightmapSample& left,
                      const VolumeLightmapSample& right) noexcept {
    constexpr double Slack = 1.0e-3;
    constexpr double Unorm = 2.0 / 255.0 + Slack;
    // 부호 있는 값은 범위가 두 배다.
    constexpr double Signed = 2.0 * Unorm;
    // R11G11B10의 B는 가수가 5 bit다.
    constexpr double Relative = 2.0 / 32.0 + Slack;
    const auto isColorNear = [](const Vec3& a, const Vec3& b, double scale,
                                const Vec3& ambient) noexcept {
        return math::Abs(a.x - b.x) <= scale * ambient.x &&
               math::Abs(a.y - b.y) <= scale * ambient.y &&
               math::Abs(a.z - b.z) <= scale * ambient.z;
    };
    const Vec3 ambient = left.shCoefficients[0];
    bool isNear = isColorNear(ambient, right.shCoefficients[0], Relative, ambient);
    for (uint32 index = 1; index < VolumeLightmapShCoefficientCount; ++index) {
        // 계수는 저장 값 × ambient라 ambient의 오차도 든다.
        const double range = VolumeLightmapShDenormalizationScale(index);
        isNear = isNear && isColorNear(left.shCoefficients[index], right.shCoefficients[index],
                                       (Signed + Relative) * range, ambient);
    }

    return isNear &&
           isColorNear(left.skyBentNormal, right.skyBentNormal, Signed, Vec3(1.0f, 1.0f, 1.0f)) &&
           math::Abs(left.directionalLightShadowing - right.directionalLightShadowing) <= Unorm;
}

} // namespace

// 한 방향의 빛은 반대쪽 조도가 음수가 되지 않을 만큼만 줄인다. 음수가 없으면 그대로 둔다.
TEST(DeringBakeVolumeSample_RemovesOnlyNegativeIrradiance) {
    RandomStream random(5);
    for (uint32 item = 0; item < 16; ++item) {
        const float x = random.NextFloatInRange(-1.0f, 1.0f);
        const float y = random.NextFloatInRange(-1.0f, 1.0f);
        const float z = random.NextFloatInRange(-1.0f, 1.0f);
        const Vec3 direction = Vec3(x, y, z).NormalizedOr(Vec3::UnitX());
        BakeVolumeSh sun;
        sun.AddRadiance(direction, Vec3(3.0f, 2.0f, 1.0f));
        sun.coefficients[0] += Vec3(0.01f, 0.01f, 0.01f);
        const VolumeLightmapSample before = SampleOf(sun);
        CHECK(LowestIrradiance(before) < -0.05);
        VolumeLightmapSample after = before;
        after.skyBentNormal = Vec3(0.25f, 0.5f, 0.75f);
        after.directionalLightShadowing = 0.5f;
        DeringBakeVolumeSample(after);
        // 정한 64방향에서 0이므로 그 사이에서는 조금 낮을 수 있다.
        const double strongest = IrradianceOf(before, direction);
        const double lowest = LowestIrradiance(after);
        CHECK((lowest > -0.01 * strongest && lowest < 0.001 * strongest));
        CHECK(after.shCoefficients[0].x == before.shCoefficients[0].x);
        CHECK((after.skyBentNormal.y == 0.5f && after.directionalLightShadowing == 0.5f));

        // 띠 1과 2, 색 채널 셋에 한 배율이다.
        const auto axis = static_cast<uint32>(math::Abs(z) > 0.3f ? 2 : 3);
        const float scale = after.shCoefficients[axis].x / before.shCoefficients[axis].x;
        CHECK((scale > 0.5f && scale < 0.99f));
        for (uint32 index = 1; index < VolumeLightmapShCoefficientCount; ++index) {
            const Vec3 error = after.shCoefficients[index] - before.shCoefficients[index] * scale;
            CHECK(error.MaxAbsComponent() < 1.0e-4f);
        }

        // 밝기를 배로 해도 비율이 같다.
        VolumeLightmapSample bright = before;
        for (Vec3& coefficient : bright.shCoefficients) {
            coefficient = coefficient * 1024.0f;
        }

        DeringBakeVolumeSample(bright);
        for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
            CHECK(bright.shCoefficients[index].y == after.shCoefficients[index].y * 1024.0f);
        }
    }

    // 고른 빛이 충분하면 어느 bit도 바뀌지 않는다.
    BakeVolumeSh soft;
    soft.AddRadiance(Vec3::UnitX(), Vec3(1.0f, 1.0f, 1.0f));
    soft.coefficients[0] += Vec3(2.0f, 2.0f, 2.0f);
    const VolumeLightmapSample gentle = SampleOf(soft);
    CHECK(LowestIrradiance(gentle) > 0.0);
    VolumeLightmapSample same = gentle;
    DeringBakeVolumeSample(same);
    CHECK(SameSample(same, gentle));
    const VolumeLightmapSample dark;
    same = dark;
    DeringBakeVolumeSample(same);
    CHECK(SameSample(same, dark));

    // 띠 0이 없으면 방향을 버린다. 잡음 없는 입력에서는 나오지 않는다.
    VolumeLightmapSample broken = gentle;
    broken.shCoefficients[0] = Vec3();
    DeringBakeVolumeSample(broken);
    CHECK((broken.shCoefficients[3].x == 0.0f && broken.shCoefficients[8].x == 0.0f));
}

// 고른 빛이 조금씩 줄어도 밝은 쪽의 조도가 갑자기 바뀌지 않는다. 이웃한 표본 사이의 경계가 보이지
// 않게 한다.
TEST(DeringBakeVolumeSample_ChangesSmoothly) {
    constexpr uint32 Steps = 400;
    constexpr float Brightest = 0.4f;
    const Vec3 direction = Vec3(0.3f, -0.5f, 0.8f).NormalizedOr(Vec3::UnitX());
    double previous = 0.0;
    double largestStep = 0.0;
    double lowestShare = 1.0;
    for (uint32 step = 0; step <= Steps; ++step) {
        BakeVolumeSh sun;
        sun.AddRadiance(direction, Vec3(1.0f, 1.0f, 1.0f));
        const float even = Brightest * (1.0f - static_cast<float>(step) / Steps);
        sun.coefficients[0] += Vec3(even, even, even);
        VolumeLightmapSample sample = SampleOf(sun);
        const double before = IrradianceOf(sample, direction);
        DeringBakeVolumeSample(sample);
        const double after = IrradianceOf(sample, direction);
        largestStep = step == 0 ? 0.0 : math::Max(largestStep, math::Abs(after - previous));
        lowestShare = math::Min(lowestShare, after / before);
        previous = after;
    }

    CHECK(largestStep < 0.005 * previous);
    // 줄이지 않은 자리와 줄인 자리를 모두 지났다.
    CHECK((lowestShare < 0.98 && lowestShare > 0.6));
}

// 누적 값을 벽돌 순서로 넣는다. 묻힌 점은 무효로 남고, 나머지는 울림을 줄인 값이다.
TEST(BakeVolumeField_SetPointsResolvesAndDerings) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    tree.Add(1, IntVec3(4, 0, 0));
    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    BakeVolumeAccumulator points[BakeVolumeBrickPoints];
    BakeVolumePathSample lit;
    lit.direct.AddRadiance(Vec3::UnitX(), Vec3(1.0f, 1.0f, 1.0f));
    BakeVolumePathSample buried = lit;
    buried.backface = BakeBackfaceHit::First;
    for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
        points[point].hemispheres[0].Add(point == 9 ? buried : lit);
        points[point].hemispheres[1].Add(BakeVolumePathSample{});
    }

    field.SetPoints(1, points);
    CHECK((!field.IsValid(0, 0) && field.IsValid(1, 0) && !field.IsValid(1, 9)));
    VolumeLightmapSample expected = points[0].Resolve();
    CHECK(LowestIrradiance(expected) < 0.0);
    DeringBakeVolumeSample(expected);
    CHECK(SameSample(field.Sample(1, 8), expected));
}

// 이웃 평균의 가중과 차례를 손으로 푼 값과 견준다. 벽돌 하나에 유효한 표본이 둘 있다.
TEST(FillBakeVolume_MatchesHandComputedPasses) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    const auto pointOf = [](uint32 x, uint32 y, uint32 z) noexcept { return x + y * 4 + z * 16; };
    constexpr double A = 2.0;
    constexpr double B = 5.0;
    field.SetSample(0, pointOf(0, 0, 0), Value(static_cast<float>(A)));
    field.SetValid(0, pointOf(0, 0, 0));
    field.SetSample(0, pointOf(2, 1, 0), Value(static_cast<float>(B)));
    field.SetValid(0, pointOf(2, 1, 0));
    BakeSerialSplitter splitter;
    REQUIRE(FillBakeVolume(field, splitter) == ErrorCode::None);
    const auto at = [&](uint32 x, uint32 y, uint32 z) noexcept {
        return field.Sample(0, pointOf(x, y, z));
    };
    CHECK(IsNear(at(0, 0, 0), A));
    CHECK(IsNear(at(2, 1, 0), B));
    CHECK(IsNear(at(1, 0, 0), (A + B / 2.0) / 1.5));
    CHECK(IsNear(at(1, 1, 0), (A / 2.0 + B) / 1.5));
    CHECK(IsNear(at(0, 1, 0), A));
    CHECK(IsNear(at(3, 0, 0), B));
    const double middle = (A / 3.0 + B / 2.0) / (5.0 / 6.0);
    CHECK(IsNear(at(1, 1, 1), middle));
    // 두 번째 차례다. 첫 차례에 채운 여섯 이웃만 읽는다.
    const double second = (A + (A / 2.0 + B) / 1.5 / 2.0 + B + A / 2.0 + middle / 3.0 + B / 2.0) /
                          (1.0 + 0.5 + 1.0 + 0.5 + 1.0 / 3.0 + 0.5);
    CHECK(IsNear(at(0, 2, 0), second));
    for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
        CHECK(field.IsValid(0, point));
        const float value = field.Sample(0, point).directionalLightShadowing;
        CHECK((value >= A - 1.0e-5 && value <= B + 1.0e-5));
    }

    // 유효한 표본이 없으면 모두 0이다.
    BakeVolumeField empty(allocator);
    REQUIRE(tree.Prepare(empty));
    REQUIRE(FillBakeVolume(empty, splitter) == ErrorCode::None);
    for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
        CHECK((empty.IsValid(0, point) && IsNear(empty.Sample(0, point), 0.0)));
    }
}

// 같은 단계의 다른 벽돌에서도 읽고, 더 거친 벽돌은 네 차례 뒤에만 읽는다.
TEST(FillBakeVolume_ReadsNeighborBricksThenTheParent) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    tree.Add(1, IntVec3(4, 4, 4));
    // 이어진 단계 0 벽돌 셋이다. 첫 벽돌에만 유효한 값이 있다.
    for (int32 x = 4; x < 7; ++x) {
        tree.Add(0, IntVec3(x, 4, 4));
    }

    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    constexpr float Near = 0.5f;
    SetAll(field, [&](uint32 brick, uint32 point) noexcept {
        return field.Bricks()[brick].step == 0
                   ? Value(Near)
                   : Value(static_cast<float>(LinearAt(field.Bricks()[brick].SampleAt(point))));
    });
    BakeVolumeField holes(allocator);
    REQUIRE(tree.Prepare(holes));
    for (uint32 brick = 0; brick < holes.Bricks().Size(); ++brick) {
        const BakeVolumeBrick& info = holes.Bricks()[brick];
        for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
            if (info.step != 0 || info.cell.x == 4) {
                holes.SetSample(brick, point, field.Sample(brick, point));
                holes.SetValid(brick, point);
            }
        }
    }

    BakeSerialSplitter splitter;
    REQUIRE(FillBakeVolume(holes, splitter) == ErrorCode::None);
    const uint32 second = FindBrick(holes, 0, IntVec3(5, 4, 4));
    const uint32 third = FindBrick(holes, 0, IntVec3(6, 4, 4));
    for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
        // 네 차례면 꼭 옆 벽돌 하나를 채운다.
        CHECK(IsNear(holes.Sample(second, point), Near));
        CHECK(IsNear(holes.Sample(third, point), LinearAt(holes.Bricks()[third].SampleAt(point))));
    }
}

// 없는 자리는 거친 벽돌에서 보간한다. 일차 함수는 어느 단계에서 읽어도 그대로다. 부모의 마지막 칸도
// 옆 벽돌의 표본으로 보간한다.
TEST(BakeVolumeField_SampleAtInterpolatesAcrossSteps) {
    SystemAllocator allocator;
    RandomStream random(17);
    BakeVolumeTestTree tree(IntVec3(2, 1, 2), allocator);
    tree.AddRandom(random);
    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    SetAll(field, [&](uint32 brick, uint32 point) noexcept {
        return Value(static_cast<float>(LinearAt(field.Bricks()[brick].SampleAt(point))));
    });
    const IntVec3 extent = field.Grid().IndexCells() * BakeVolumeBrickSize;
    constexpr int32 TopSpacing = BakeVolumeBrickCells(BakeVolumeCoarsestStep);
    for (uint32 step = 0; step < BakeVolumeStepCount; ++step) {
        for (uint32 item = 0; item < 4000; ++item) {
            // 위쪽 끝 한 칸은 평평하므로 뺀다.
            const int32 x = random.NextInt32InRange(0, extent.x - TopSpacing);
            const int32 y = random.NextInt32InRange(0, extent.y - TopSpacing);
            const int32 z = random.NextInt32InRange(0, extent.z - TopSpacing);
            const IntVec3 at(x, y, z);
            CHECK(IsNear(field.SampleAt(step, at), LinearAt(at)));
        }
    }

    // 볼륨 밖은 그 단계의 가장자리 표본이다.
    const VolumeLightmapSample corner = field.SampleAt(2, extent);
    CHECK(IsNear(corner, LinearAt(extent - IntVec3(TopSpacing, TopSpacing, TopSpacing))));
    CHECK(IsNear(field.SampleAt(0, IntVec3(-3, -1, -9)), LinearAt(IntVec3(0, 0, 0))));
}

// 표본이 모두 무효인 벽돌은 자식이 없을 때만 뺀다. 자식은 뺀 것과 고르지 않은 것도 센다.
TEST(FinishBakeVolume_RemovesBuriedBricks) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    tree.Add(1, IntVec3(0, 0, 0));
    tree.Add(1, IntVec3(4, 0, 0));
    tree.Add(1, IntVec3(8, 0, 0));
    tree.Add(0, IntVec3(5, 1, 0));
    tree.Add(0, IntVec3(8, 0, 0));
    // 마지막 단계 0 벽돌은 고르지 않는다.
    const uint32 selected[] = {0, 1, 2, 3, 4};
    BakeVolumeField field(allocator);
    REQUIRE(field.Prepare(tree.Tree(), selected) == ErrorCode::None);
    CHECK(RemoveBuriedBakeVolumeBricks(field) == 2);
    const bool isRemoved[] = {false, true, false, false, true};
    for (uint32 brick = 0; brick < 5; ++brick) {
        CHECK(field.IsRemoved(brick) == isRemoved[brick]);
    }

    BakeVolumeField open(allocator);
    REQUIRE(open.Prepare(tree.Tree(), selected) == ErrorCode::None);
    for (uint32 brick = 0; brick < 5; ++brick) {
        open.SetValid(brick, 63);
    }

    CHECK(RemoveBuriedBakeVolumeBricks(open) == 0);
}

// 세 층의 어느 채널이든 부모와 0.01 넘게 다르면 남긴다.
TEST(FinishBakeVolume_TrimsBricksLikeTheirParent) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    tree.Add(1, IntVec3(4, 4, 4));
    // 부모의 마지막 칸이다. 옆의 거친 벽돌까지 보간해야 부모와 같다.
    const IntVec3 cell(7, 7, 7);
    tree.Add(0, cell);
    using Change = void (*)(VolumeLightmapSample&, float) noexcept;
    const Change changes[] = {
        [](VolumeLightmapSample& sample, float by) noexcept { sample.shCoefficients[0].y += by; },
        [](VolumeLightmapSample& sample, float by) noexcept { sample.skyBentNormal.x += by; },
        [](VolumeLightmapSample& sample, float by) noexcept {
            sample.directionalLightShadowing += by;
        }};
    const float amounts[] = {0.0f, 0.0095f, 0.0105f};
    BakeSerialSplitter splitter;
    for (const Change change : changes) {
        for (const float amount : amounts) {
            BakeVolumeField field(allocator);
            REQUIRE(tree.Prepare(field));
            SetAll(field, [&](uint32 brick, uint32 point) noexcept {
                VolumeLightmapSample sample =
                    Value(static_cast<float>(LinearAt(field.Bricks()[brick].SampleAt(point))));
                if (field.Bricks()[brick].step == 0) {
                    change(sample, amount);
                }

                return sample;
            });
            auto trimmed = TrimBakeVolumeByError(field, splitter);
            REQUIRE(trimmed);
            CHECK(trimmed.Value() == (amount < 0.01f ? 1u : 0u));
        }
    }

    // 한 표본만 다르면 √64로 나뉜다. 계수 1 이상은 보지 않는다.
    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    SetAll(field, [&](uint32 brick, uint32 point) noexcept {
        VolumeLightmapSample sample = Value(1.0f);
        if (field.Bricks()[brick].step == 0) {
            sample.shCoefficients[0].x += point == 5 ? 0.07f : 0.0f;
            sample.shCoefficients[4].x += 1.0f;
        }

        return sample;
    });
    auto baked = FinishBakeVolume(field, true, splitter);
    REQUIRE(baked);
    CHECK((baked.Value().trimmedBricks == 1 && baked.Value().bricks.Size() == 2));
    // 거둔 자리는 부모를 읽는다.
    const BakedVolumeView view(baked.Value(), allocator);
    REQUIRE(view.IsReady());
    const Vec3d inside = field.Grid().PointAt(cell * BakeVolumeBrickSize) + Vec3d(30.0, 30.0, 30.0);
    CHECK(math::Abs(SampleVolumeLightmap(view.View(), inside).shCoefficients[4].x - 1.0f) < 0.02f);
}

// 거친 벽돌의 byte는 고운 벽돌의 표본에 달리지 않는다. 주 Level만 구울 때 다른 Level의 단계 0
// 벽돌은 표본이 없다.
TEST(FinishBakeVolume_CoarseBricksIgnoreFinerSamples) {
    SystemAllocator allocator;
    BakeSerialSplitter splitter;
    BakeVolumeTestTree tree(IntVec3(2, 1, 1), allocator);
    RandomStream shape(23);
    tree.AddRandom(shape);
    Optional<BakedVolume> bakes[2];
    for (uint32 run = 0; run < 2; ++run) {
        BakeVolumeField field(allocator);
        REQUIRE(tree.Prepare(field));
        RandomStream coarse(41);
        RandomStream fine(run + 1);
        SetAll(field, [&](uint32 brick, uint32) noexcept {
            return RandomSample(field.Bricks()[brick].step == 0 ? fine : coarse);
        });
        auto baked = FinishBakeVolume(field, true, splitter);
        REQUIRE(baked);
        bakes[run].Emplace(static_cast<BakedVolume&&>(baked.Value()));
    }

    const BakedVolume& left = bakes[0].Value();
    const BakedVolume& right = bakes[1].Value();
    REQUIRE((left.bricks == right.bricks && left.bricks[left.bricks.Size() - 1].step == 0));
    CHECK(left.texels != right.texels);
    for (usize brick = 0; brick < left.bricks.Size(); ++brick) {
        if (left.bricks[brick].step == 0) {
            continue;
        }

        const usize first = brick * BakedVolumeBrickTexels;
        for (usize texel = first; texel < first + BakedVolumeBrickTexels; ++texel) {
            CHECK(left.texels[texel] == right.texels[texel]);
        }
    }
}

// 무작위 나무에서 벽돌의 면과 변과 꼭짓점 둘레 여덟 방향의 값이 저장 값 두 칸 안으로 같다.
TEST(FinishBakeVolume_BricksMeetWithoutSeams) {
    SystemAllocator allocator;
    BakeSerialSplitter splitter;
    for (uint32 seed = 1; seed <= 4; ++seed) {
        // 마지막은 묻힌 벽돌과 무효 표본과 거두는 벽돌이 섞인 볼륨이다.
        const bool hasGaps = seed == 4;
        RandomStream random(seed);
        BakeVolumeTestTree tree(IntVec3(2, 1, 1), allocator);
        tree.AddRandom(random);
        BakeVolumeField field(allocator);
        REQUIRE(tree.Prepare(field));
        if (hasGaps) {
            SetWithGaps(field, random);
        } else {
            SetAll(field, [&](uint32, uint32) noexcept { return RandomSample(random); });
        }

        auto baked = FinishBakeVolume(field, true, splitter);
        REQUIRE(baked);
        const BakedVolume& volume = baked.Value();
        CHECK((volume.invalidSamples > 0) == hasGaps);
        CHECK((volume.trimmedBricks > 0) == hasGaps);
        CHECK((volume.buriedBricks > 0) == hasGaps);
        REQUIRE(volume.bricks.Size() + volume.trimmedBricks + volume.buriedBricks ==
                tree.Tree().bricks.Size());
        const BakedVolumeView view(volume, allocator);
        REQUIRE(view.IsReady());
        uint32 finer = 0;
        for (const BakeVolumeBrick& brick : volume.bricks) {
            finer += brick.step == 0 ? 1 : 0;
            const double edge = volume.cellSize * BakeVolumeBrickSize;
            const double size = edge * BakeVolumeBrickCells(brick.step);
            const Vec3d low = volume.WorldMinimum() +
                              Vec3d(brick.cell.x * edge, brick.cell.y * edge, brick.cell.z * edge);
            for (uint32 kind = 0; kind < 26; ++kind) {
                // 축마다 낮은 끝, 높은 끝, 그 사이의 무작위 자리다.
                const uint32 places[] = {kind % 3, kind / 3 % 3, kind / 9};
                double offsets[3];
                for (uint32 axis = 0; axis < 3; ++axis) {
                    const double inside = random.NextDouble01();
                    offsets[axis] = places[axis] == 0 ? 0.0 : (places[axis] == 1 ? 1.0 : inside);
                }

                const Vec3d at =
                    low + Vec3d(offsets[0] * size, offsets[1] * size, offsets[2] * size);
                const double nudge = 1.0e-5 * volume.cellSize;
                VolumeLightmapSample first;
                bool isSame = true;
                for (uint32 corner = 0; corner < 8; ++corner) {
                    const Vec3d side((corner & 1u) != 0 ? nudge : -nudge,
                                     (corner & 2u) != 0 ? nudge : -nudge,
                                     (corner & 4u) != 0 ? nudge : -nudge);
                    const VolumeLightmapSample found = SampleVolumeLightmap(view.View(), at + side);
                    first = corner == 0 ? found : first;
                    isSame = isSame && IsWithinTwoSteps(first, found);
                }

                CHECK(isSame);
            }
        }

        CHECK(finer > 20);
        // 볼륨의 낮은 쪽 바깥은 가장자리 값이다. 높은 쪽 가장자리의 texel은 한 칸 안쪽과 같다.
        const VolumeLightmapSample edge = SampleVolumeLightmap(view.View(), volume.WorldMinimum());
        CHECK(SameSample(edge, SampleVolumeLightmap(view.View(), volume.WorldMinimum() -
                                                                     Vec3d(500.0, 20.0, 1.0))));
        uint32 borders = 0;
        for (usize brick = 0; brick < volume.bricks.Size(); ++brick) {
            const BakeVolumeBrick& info = volume.bricks[brick];
            if (info.cell.x + BakeVolumeBrickCells(info.step) != volume.indexCells.x) {
                continue;
            }

            for (uint32 row = 0; row < BakedVolumeBrickTexels / 5; ++row) {
                // 거친 이웃에 맞춘 가장자리 줄은 뺀다.
                const uint32 y = row % 5;
                const uint32 z = row / 5;
                if (y == 0 || y == 4 || z == 0 || z == 4) {
                    continue;
                }

                const VolumeLightmapTexel* texel =
                    volume.texels.Data() + brick * BakedVolumeBrickTexels + row * 5;
                CHECK(texel[4].ambient == texel[3].ambient);
                CHECK(texel[4].directionalLightShadowing == texel[3].directionalLightShadowing);
                ++borders;
            }
        }

        CHECK(borders > 0);
    }
}

// 안쪽 texel은 표본 그대로다. 더 고운 벽돌이 덮은 자리는 그 표본이고, 조각의 순서는 상관없다.
TEST(FinishBakeVolume_KeepsSamplesAndIgnoresOrder) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    tree.Add(1, IntVec3(4, 4, 4));
    tree.Add(0, IntVec3(5, 5, 5));
    tree.Add(0, IntVec3(6, 5, 5));
    RandomStream random(23);
    BakeVolumeField field(allocator);
    BakeVolumeField other(allocator);
    REQUIRE((tree.Prepare(field) && tree.Prepare(other)));
    SetAll(field, [&](uint32, uint32) noexcept { return RandomSample(random); });
    SetAll(other, [&](uint32 brick, uint32 point) noexcept { return field.Sample(brick, point); });
    // 이웃 평균과 물려받기도 순서와 관계없다.
    BakeVolumeField holes(allocator);
    BakeVolumeField reversedHoles(allocator);
    REQUIRE((tree.Prepare(holes) && tree.Prepare(reversedHoles)));
    for (uint32 brick = 0; brick < 4; ++brick) {
        for (uint32 point = brick; point < BakeVolumeBrickPoints; point += 7) {
            holes.SetSample(brick, point, field.Sample(brick, point));
            holes.SetValid(brick, point);
            reversedHoles.SetSample(brick, point, field.Sample(brick, point));
            reversedHoles.SetValid(brick, point);
        }
    }

    BakeSerialSplitter forward;
    BakeSerialSplitter backward(true);
    const auto isSame = [](const BakedVolume& left, const BakedVolume& right) noexcept {
        return left.texels == right.texels && left.bricks == right.bricks;
    };
    auto baked = FinishBakeVolume(field, true, forward);
    auto reversed = FinishBakeVolume(other, true, backward);
    auto filled = FinishBakeVolume(holes, true, forward);
    auto reversedFilled = FinishBakeVolume(reversedHoles, true, backward);
    REQUIRE((baked && reversed && filled && reversedFilled));
    CHECK(isSame(baked.Value(), reversed.Value()));
    CHECK(isSame(filled.Value(), reversedFilled.Value()));
    CHECK(filled.Value().invalidSamples > 100);

    const auto texelOf = [&](uint32 brick, uint32 x, uint32 y, uint32 z) noexcept {
        return baked.Value().texels[brick * BakedVolumeBrickTexels + x + y * 5 + z * 25];
    };
    const auto isEncoded = [&](const VolumeLightmapTexel& texel, uint32 brick,
                               uint32 point) noexcept {
        const VolumeLightmapTexel expected = EncodeVolumeLightmapTexel(field.Sample(brick, point));
        return texel.ambient == expected.ambient &&
               texel.shCoefficients[3] == expected.shCoefficients[3] &&
               texel.directionalLightShadowing == expected.directionalLightShadowing;
    };
    CHECK(isEncoded(texelOf(0, 0, 0, 0), 0, 0));
    CHECK(isEncoded(texelOf(2, 1, 2, 3), 2, 1 + 2 * 4 + 3 * 16));
    // 단계 0 벽돌이 덮은 자리에서도 단계 1의 표본이다.
    CHECK(isEncoded(texelOf(1, 1, 1, 1), 1, 1 + 4 + 16));
    CHECK(isEncoded(texelOf(1, 2, 1, 1), 1, 2 + 4 + 16));
    CHECK(isEncoded(texelOf(1, 3, 1, 1), 1, 3 + 4 + 16));
    // 같은 단계의 벽돌이 맞닿은 texel은 옆 벽돌의 첫 표본이다.
    CHECK(isEncoded(texelOf(2, 4, 2, 2), 3, 2 * 4 + 2 * 16));
}

// 하늘 층이 없으면 그 칸은 0이다.
TEST(FinishBakeVolume_LeavesOutTheSkyLayer) {
    SystemAllocator allocator;
    BakeVolumeTestTree tree(IntVec3(1, 1, 1), allocator);
    tree.Add(1, IntVec3(4, 4, 4));
    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    SetAll(field, [](uint32, uint32) noexcept { return Value(0.5f); });
    BakeSerialSplitter splitter;
    auto baked = FinishBakeVolume(field, false, splitter);
    REQUIRE(baked);
    CHECK(!baked.Value().hasSkyLayer);
    for (const VolumeLightmapTexel& texel : baked.Value().texels) {
        CHECK(texel.skyBentNormal == Color(0, 0, 0, 0));
    }
}

// 후처리한 값은 굽기 checksum에 들어간다. 모든 기계에서 같은 byte여야 하므로 해시를 상수로 둔다.
// 식을 일부러 바꾸면 BakePostProcessVersion과 함께 고친다.
TEST(FinishBakeVolume_ResultIsPinned) {
    constexpr uint64 Seed = 0x8c3;
    // 이만큼마다 하나가 무효다.
    constexpr uint32 InvalidPeriod = 5;
    SystemAllocator allocator;
    RandomStream random(Seed);
    BakeVolumeTestTree tree(IntVec3(2, 1, 1), allocator);
    tree.AddRandom(random);
    BakeVolumeField field(allocator);
    REQUIRE(tree.Prepare(field));
    for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
        for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
            VolumeLightmapSample sample = RandomSample(random);
            DeringBakeVolumeSample(sample);
            if ((brick + point) % InvalidPeriod != 0) {
                field.SetSample(brick, point, sample);
                field.SetValid(brick, point);
            }
        }
    }

    BakeSerialSplitter splitter;
    auto baked = FinishBakeVolume(field, true, splitter);
    REQUIRE(baked);
    Array<uint8> bytes(allocator);
    auto hash = WriteBakedVolumeFile(baked.Value(), bytes);
    REQUIRE(hash);
    constexpr uint8 Expected[] = {0xe1, 0x00, 0xbb, 0x97, 0x4e, 0x64, 0x7e, 0x27};
    const bool matches =
        platform::MemoryCompare(hash.Value().bytes, Expected, sizeof(Expected)) == 0;
    CHECK(matches);
    if (!matches) {
        char text[ContentHash::HexBytes + 1];
        hash.Value().ToHex(text);
        printf("volume hash: %s\n", text);
    }
}

} // namespace rocks::ignis::test::finish_bake_volume_tests_file
