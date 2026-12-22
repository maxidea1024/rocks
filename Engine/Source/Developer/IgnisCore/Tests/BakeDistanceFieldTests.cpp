// 정적 그림자 거리장 시험(Docs/Design/Ignis 14.11.7·14.11.12절): 배율, 경계의 값과 거리, 0번 줄과
// 칸을 지나는 경계, 가운데 칸의 가시성, 전수 계산과의 비교, 무관, 그림자를 끈 광원, 채널 나눠 쓰기,
// 반투명.
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeShadowUpsample.h>

#include "BakeShadowTestScene.h"

namespace rocks::ignis::test::bake_distance_field_tests_file {

namespace {

constexpr float Far = 200.0f;
constexpr float Transition = 50.0f;
// 표본점을 삼각형 변에서 띄우는 만큼의 차이다(2 cm texel에서 0.0024까지).
constexpr float ValueTolerance = 0.003f;

// 2 cm texel이 62 × 62개인 바닥이다. 둘레 한 texel은 비어 있다.
constexpr uint32 Resolution = 64;
constexpr float HalfSize = 62.0f;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= ValueTolerance;
}

float FieldValue(bool isVisible, float distance) noexcept {
    const float scaled = 0.5f * math::Min(distance / Transition, 1.0f);
    return isVisible ? 0.5f + scaled : 0.5f - scaled;
}

BakeShadowState StateOf(const BakeShadowTestScene& scene, usize light) noexcept {
    const Array<BakeShadowLight>& lights = scene.Data().lights;
    return light < lights.Size() ? lights[light].state : BakeShadowState::Irrelevant;
}

// 바닥 위 사각형들의 그림자다. 바로 위에서 비추므로 판의 범위가 곧 그림자다.
struct Rectangle {
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
};

bool IsShadowed(Span<const Rectangle> rectangles, float x, float y) noexcept {
    for (const Rectangle& rectangle : rectangles) {
        if (x > rectangle.minX && x < rectangle.maxX && y > rectangle.minY && y < rectangle.maxY) {
            return true;
        }
    }

    return false;
}

// 14.11.7절의 4–8단계를 배열로 그대로 쓴 시험용 계산이다. 표본점은 띄우지 않는다.
class ExhaustiveField {
public:
    ExhaustiveField(const BakeShadowTestScene& scene, Span<const Rectangle> rectangles,
                    uint32 upsample, Allocator& allocator) noexcept
        : scene_(&scene), rectangles_(rectangles), upsample_(upsample), edges_(allocator) {
        const uint32 cells = Resolution * upsample;
        for (uint32 y = 0; y < cells; ++y) {
            for (uint32 x = 0; x < cells; ++x) {
                if (IsHighResolution(x / upsample, y / upsample) && !IsVisibleCell(x, y) &&
                    ((x + 1 < cells && IsVisibleCell(x + 1, y)) ||
                     (x > 0 && IsVisibleCell(x - 1, y)) ||
                     (y + 1 < cells && IsVisibleCell(x, y + 1)) ||
                     (y > 0 && IsVisibleCell(x, y - 1)))) {
                    CHECK(static_cast<bool>(edges_.TryPushBack(Vec2(CellAt(x), CellAt(y)))));
                }
            }
        }
    }

    float ValueAt(uint32 x, uint32 y) const noexcept {
        const Vec2 center(scene_->CenterOf(x), scene_->CenterOf(y));
        float nearest = Transition;
        for (const Vec2& edge : edges_) {
            const float offsetX = edge.x - center.x;
            const float offsetY = edge.y - center.y;
            nearest = math::Min(nearest, math::Sqrt(offsetX * offsetX + offsetY * offsetY));
        }

        return FieldValue(IsVisibleTexel(x, y), nearest);
    }

    usize EdgeCount() const noexcept {
        return edges_.Size();
    }

private:
    bool HasTexel(uint32 x, uint32 y) const noexcept {
        return x < Resolution && y < Resolution && !scene_->HasMargin(x) && !scene_->HasMargin(y);
    }

    bool IsVisibleTexel(uint32 x, uint32 y) const noexcept {
        return HasTexel(x, y) && !IsShadowed(rectangles_, scene_->CenterOf(x), scene_->CenterOf(y));
    }

    bool IsHighResolution(uint32 x, uint32 y) const noexcept {
        const auto differs = [&](uint32 otherX, uint32 otherY) noexcept {
            return HasTexel(otherX, otherY) &&
                   IsVisibleTexel(otherX, otherY) != IsVisibleTexel(x, y);
        };
        return HasTexel(x, y) &&
               (differs(x + 1, y) || differs(x - 1, y) || differs(x, y + 1) || differs(x, y - 1));
    }

    float CellAt(uint32 cell) const noexcept {
        const float size = scene_->TexelSize() / static_cast<float>(upsample_);
        return scene_->CenterOf(cell / upsample_) +
               (static_cast<float>(cell % upsample_) - static_cast<float>(upsample_ / 2)) * size;
    }

    bool IsVisibleCell(uint32 x, uint32 y) const noexcept {
        const uint32 texelX = x / upsample_;
        const uint32 texelY = y / upsample_;
        return IsHighResolution(texelX, texelY) ? !IsShadowed(rectangles_, CellAt(x), CellAt(y))
                                                : IsVisibleTexel(texelX, texelY);
    }

    const BakeShadowTestScene* scene_;
    Span<const Rectangle> rectangles_;
    uint32 upsample_;
    Array<Vec2> edges_;
};

} // namespace

// 배율은 cm마다의 texel t와 품질 q(1·3·6)에서 q / 2t를 홀수로 만든 값이다.
TEST(BakeShadowUpsample_FollowsTexelDensity) {
    struct Case {
        float halfSize = 0.0f;
        LightBakeQuality quality = LightBakeQuality::Preview;
        uint32 expected = 0;
    };

    constexpr Case Cases[] = {
        {70.0f, LightBakeQuality::Preview, 3},       {70.0f, LightBakeQuality::Medium, 3},
        {70.0f, LightBakeQuality::High, 7},          {70.0f, LightBakeQuality::Production, 7},
        {15.5f, LightBakeQuality::Medium, 3},        {15.5f, LightBakeQuality::High, 5},
        {640.0f, LightBakeQuality::Preview, 11},     {640.0f, LightBakeQuality::Medium, 13},
        {6400.0f, LightBakeQuality::Production, 13}, {15000.0f, LightBakeQuality::Preview, 13}};
    for (const Case& test : Cases) {
        BakeShadowTestScene scene(Resolution, test.halfSize);
        scene.Scene().settings.quality = test.quality;
        CHECK(MeasureBakeShadowUpsample(scene.Scene(), 0) == test.expected);
    }

    // 퇴화 삼각형은 합에서만 빠지므로 같은 수를 더하면 밀도가 절반이 된다.
    BakeShadowTestScene scene(Resolution, 70.0f);
    scene.Scene().settings.quality = LightBakeQuality::High;
    BakeMesh& mesh = scene.Scene().meshes[0];
    const uint32 degenerate[] = {0, 0, 0, 1, 1, 1};
    REQUIRE(mesh.indices.TryAppend(Span<const uint32>(degenerate)));
    CHECK(MeasureBakeShadowUpsample(scene.Scene(), 0) == 9);

    // 쓸 수 있는 삼각형이 없으면 1이다.
    for (Vec2& uv : mesh.lightmapUvs) {
        uv = Vec2();
    }

    CHECK(MeasureBakeShadowUpsample(scene.Scene(), 0) == 1);
}

// 반평면이 만드는 곧은 그림자 경계에서 값은 경계까지의 거리다.
TEST(BakeDistanceField_StraightEdgeStoresDistance) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.AddOccluder(-Far, 0.0f, -Far, Far);
    (void)scene.AddSun();
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 1);
    CHECK(scene.Data().lights[0] == (BakeShadowLight{0, 0, BakeShadowState::DistanceField}));
    for (uint32 channel = 1; channel < StaticShadowChannelCount; ++channel) {
        CHECK(scene.Data().channels[channel].IsEmpty());
    }

    // 가려진 칸 가운데 경계에 가장 가까운 것이 경계 점이다.
    const float edge = -0.5f * scene.TexelSize() / 3.0f;
    bool isInside = false;
    bool isOutside = false;
    for (uint32 y = 0; y < Resolution; ++y) {
        for (uint32 x = 0; x < Resolution; ++x) {
            const float value = scene.Value(0, x, y);
            if (scene.HasMargin(x) || scene.HasMargin(y)) {
                CHECK(value == BakeShadowNotCovered);
                continue;
            }

            const float center = scene.CenterOf(x);
            CHECK(Near(value, FieldValue(center > 0.0f, math::Abs(center - edge))));
            isInside = isInside || value == 0.0f;
            isOutside = isOutside || value == 1.0f;
        }
    }

    CHECK(isInside);
    CHECK(isOutside);
}

// 여백이 없는 해상도 2에서 경계가 texel 1 안을 지난다. 이웃 번호 0을 건너뛰면 그 texel을 자세히
// 보지 않아 경계가 texel 사이로 옮겨진다.
TEST(BakeDistanceField_EdgeBesideFirstColumnAndRow) {
    constexpr uint32 SmallResolution = 2;
    constexpr float SmallHalfSize = 10.0f;
    constexpr float EdgeAt = 2.0f;
    // 2 cm 칸의 가운데가 1, 3, …이라 가려진 마지막 칸은 1이다.
    constexpr float EdgeCell = 1.0f;
    const bool axes[] = {false, true};
    for (const bool isRow : axes) {
        BakeShadowTestScene scene(SmallResolution, SmallHalfSize);
        scene.AddOccluder(-Far, isRow ? Far : EdgeAt, -Far, isRow ? EdgeAt : Far);
        (void)scene.AddSun();
        REQUIRE(MeasureBakeShadowUpsample(scene.Scene(), 0) == 5);
        REQUIRE(scene.Bake());
        REQUIRE(StateOf(scene, 0) == BakeShadowState::DistanceField);
        for (uint32 texel = 0; texel < SmallResolution; ++texel) {
            const float center = scene.CenterOf(texel);
            const float expected = FieldValue(center > EdgeAt, math::Abs(center - EdgeCell));
            for (uint32 other = 0; other < SmallResolution; ++other) {
                // 10 cm texel이라 대각선에서 띄우는 거리가 크다.
                constexpr float WideTolerance = 0.01f;
                const float value =
                    isRow ? scene.Value(0, other, texel) : scene.Value(0, texel, other);
                CHECK(math::Abs(value - expected) <= WideTolerance);
            }
        }
    }
}

// texel의 가운데가 삼각형 사이의 대각선에 놓이면 저해상도 점과 가운데 칸이 다른 만큼 띄워진다. 그
// 사이를 경계가 지나면 값의 쪽은 가운데 칸이 정한다.
TEST(BakeDistanceField_ReceiverCellDecidesTheSide) {
    constexpr uint32 SmallResolution = 2;
    constexpr float SmallHalfSize = 10.0f;
    BakeShadowTestScene scene(SmallResolution, SmallHalfSize);
    // 저해상도 점은 x = -4.58, 가운데 칸은 -4.92다.
    scene.AddOccluder(-4.75f, Far, -Far, Far);
    (void)scene.AddSun();
    REQUIRE(scene.Bake());
    CHECK(scene.Value(0, 0, 0) > 0.51f);
    CHECK(scene.Value(0, 1, 0) < 0.5f);
}

// 꺾인 그림자를 같은 규칙의 전수 계산과 견준다. 조각을 거꾸로 돌려도 byte가 같다.
TEST(BakeDistanceField_MatchesExhaustiveField) {
    // 경계가 texel 경계(짝수)나 1/3 칸 경계에 있어 표본점이 경계에 걸리지 않는다.
    constexpr float Third = 2.0f / 3.0f;
    const Rectangle rectangles[] = {{-40.0f, 10.0f, -20.0f + Third, 0.0f},
                                    {-10.0f - Third, 10.0f, -2.0f, 30.0f},
                                    {40.0f, 44.0f, 50.0f, Far}};
    BakeShadowTestScene scene(Resolution, HalfSize);
    for (const Rectangle& rectangle : rectangles) {
        scene.AddOccluder(rectangle.minX, rectangle.maxX, rectangle.minY, rectangle.maxY);
    }

    (void)scene.AddSun();
    REQUIRE(scene.Bake(true));
    const usize bytes = scene.Data().channels[0].Size() * sizeof(float);
    REQUIRE(bytes == usize{Resolution} * Resolution * sizeof(float));
    Array<float> reversed(scene.Memory());
    REQUIRE(reversed.TryAppend(scene.Data().channels[0].View()));
    REQUIRE(scene.Bake());
    CHECK(platform::MemoryCompare(reversed.Data(), scene.Data().channels[0].Data(), bytes) == 0);

    const uint32 upsample = MeasureBakeShadowUpsample(scene.Scene(), 0);
    REQUIRE(upsample == 3);
    const ExhaustiveField expected(scene, Span<const Rectangle>(rectangles), upsample,
                                   scene.Memory());
    CHECK(expected.EdgeCount() > Resolution);
    uint32 different = 0;
    for (uint32 y = 1; y + 1 < Resolution; ++y) {
        for (uint32 x = 1; x + 1 < Resolution; ++x) {
            different += Near(scene.Value(0, x, y), expected.ValueAt(x, y)) ? 0 : 1;
        }
    }

    CHECK(different == 0);
}

TEST(BakeDistanceField_CoveredAllocationIsIrrelevant) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.AddOccluder(-Far, Far, -Far, Far);
    (void)scene.AddSun();
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 1);
    CHECK(StateOf(scene, 0) == BakeShadowState::Irrelevant);
    CHECK(scene.Data().channels[0].IsEmpty());
}

// 양면 조명을 쓰는 표면은 뒤에서 오는 빛도 받는다. 한면이어도 저해상도 광선은 쏘므로 맵은
// 생기지만(14.11.6절), 자세히 보는 경계 texel은 모두 가려진 것이다.
TEST(BakeDistanceField_TwoSidedSurfaceUsesLightBehind) {
    const bool sides[] = {false, true};
    for (const bool isTwoSided : sides) {
        BakeShadowTestScene scene(Resolution, HalfSize);
        BakeTestMaterial blocker;
        blocker.twoSided = true;
        scene.AddOccluder(-Far, 0.0f, -Far, Far, -50.0f, scene.AddMaterial(blocker));
        scene.AddSun().direction = Vec3::UnitZ();
        if (isTwoSided) {
            scene.Scene().instances[0].flags |=
                BakeInstanceFlagBit(BakeInstanceFlags::UseTwoSidedLighting);
        }

        REQUIRE(scene.Bake());
        REQUIRE(StateOf(scene, 0) == BakeShadowState::DistanceField);
        if (!isTwoSided) {
            // 경계 바로 옆의 보이는 texel이다. 양면이면 0.5보다 크다.
            const uint32 lit = Resolution / 2;
            REQUIRE(scene.CenterOf(lit) > 0.0f);
            REQUIRE(scene.CenterOf(lit - 1) < 0.0f);
            CHECK(scene.Value(0, lit, Resolution / 2) < 0.5f);
            CHECK(scene.Value(0, Resolution - 2, Resolution / 2) == 1.0f);
            continue;
        }

        const float edge = -0.5f * scene.TexelSize() / 3.0f;
        for (uint32 x = 1; x + 1 < Resolution; ++x) {
            const float center = scene.CenterOf(x);
            CHECK(Near(scene.Value(0, x, Resolution / 2),
                       FieldValue(center > 0.0f, math::Abs(center - edge))));
        }
    }
}

// 무관의 분모는 광원이 비추는 texel이 아니라 표본점이 있는 모든 texel(3844)이라 하나만 보이면
// 무관이다.
TEST(BakeDistanceField_IrrelevanceCountsEveryTexel) {
    struct Case {
        float radius = 0.0f;
        BakeShadowState expected = BakeShadowState::Irrelevant;
    };

    // 5 cm 위의 광원이다. 옆 texel까지는 5.39 cm다.
    constexpr Case Cases[] = {{5.2f, BakeShadowState::Irrelevant},
                              {5.6f, BakeShadowState::DistanceField}};
    for (const Case& test : Cases) {
        BakeShadowTestScene scene(Resolution, HalfSize);
        (void)scene.AddStationary(BakeLightType::Point, Vec3(1.0f, -9.0f, 5.0f), test.radius);
        REQUIRE(scene.Bake());
        REQUIRE(scene.Data().lights.Size() == 1);
        CHECK(StateOf(scene, 0) == test.expected);
    }
}

// 그림자를 끄고 채널만 받은 광원은 광선 없이 덮은 texel에 1을 쓴다.
TEST(BakeDistanceField_UnshadowedLightCastsNoRays) {
    constexpr float Height = 10.0f;
    constexpr float Radius = 30.0f;
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.AddOccluder(-Far, Far, -Far, Far, 0.5f * Height, 0);
    BakeLight& light = scene.AddStationary(BakeLightType::Point, Vec3(0.0f, 0.0f, Height), Radius);
    light.castShadow = false;
    REQUIRE(scene.Bake());
    CHECK(StateOf(scene, 0) == BakeShadowState::Unshadowed);
    CHECK(scene.OccluderRays() == 0);
    uint32 covered = 0;
    for (const float value : scene.Data().channels[0]) {
        CHECK((value == 1.0f || value == BakeShadowNotCovered));
        covered += value == 1.0f ? 1 : 0;
    }

    // 반지름 √800 cm인 원의 넓이 / 4 cm²이다.
    CHECK(covered > 600);
    CHECK(covered < 660);
}

// 떨어진 두 광원이 한 채널을 쓴다. 각자 비추는 texel에만 값이 있고, 가림판은 둘째 광원의 자리에만
// 그림자를 만든다.
TEST(BakeDistanceField_SeparateLightsShareOneChannel) {
    constexpr float Offset = 40.0f;
    constexpr float Height = 10.0f;
    constexpr float Radius = 20.0f;
    BakeShadowTestScene scene(Resolution, HalfSize);
    (void)scene.AddStationary(BakeLightType::Point, Vec3(-Offset, 0.0f, Height), Radius);
    (void)scene.AddStationary(BakeLightType::Point, Vec3(Offset, 0.0f, Height), Radius);
    scene.AddOccluder(Offset, Far, -Far, Far, 0.5f * Height, 0);
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 2);
    CHECK(scene.Data().lights[0] == (BakeShadowLight{0, 0, BakeShadowState::DistanceField}));
    CHECK(scene.Data().lights[1] == (BakeShadowLight{1, 0, BakeShadowState::DistanceField}));
    uint32 shadowed = 0;
    for (uint32 y = 1; y + 1 < Resolution; ++y) {
        for (uint32 x = 1; x + 1 < Resolution; ++x) {
            const float centerX = scene.CenterOf(x);
            const float centerY = scene.CenterOf(y);
            const float along = math::Abs(centerX) - Offset;
            const float distance = math::Sqrt(along * along + centerY * centerY + Height * Height);
            const float value = scene.Value(0, x, y);
            // 반지름에 걸친 texel은 표본점을 띄운 쪽에 따라 다르다.
            constexpr float Slack = 0.3f;
            if (distance < Radius - Slack) {
                CHECK(value >= 0.0f);
                CHECK((centerX > 0.0f || value == 1.0f));
                shadowed += value >= 0.0f && value < 0.5f ? 1 : 0;
            } else if (distance > Radius + Slack) {
                CHECK(value == BakeShadowNotCovered);
            }
        }
    }

    CHECK(shadowed > 50);
}

// 유리는 그림자를 만들지 않고, 그림자를 masked로 만드는 반투명은 불투명한 곳만 막는다.
TEST(BakeDistanceField_TranslucencyBlocksOnlyAsMasked) {
    struct Case {
        bool castShadowAsMasked = false;
        float opacity = 1.0f;
        bool isBlocked = false;
    };

    constexpr Case Cases[] = {{false, 1.0f, false}, {true, 1.0f, true}, {true, 0.25f, false}};
    for (const Case& test : Cases) {
        BakeShadowTestScene scene(Resolution, HalfSize);
        BakeTestMaterial glass;
        glass.blendMode = BakeBlendMode::Translucent;
        glass.twoSided = true;
        glass.castShadowAsMasked = test.castShadowAsMasked;
        glass.opacity = test.opacity;
        // 검은 유리는 빛을 모두 흡수하지만 정적 그림자에는 보이지 않는다.
        glass.transmission = Vec3();
        scene.AddOccluder(-Far, Far, -Far, Far, BakeShadowTestScene::OccluderHeight,
                          scene.AddMaterial(glass));
        (void)scene.AddSun();
        REQUIRE(scene.Bake());
        CHECK(StateOf(scene, 0) ==
              (test.isBlocked ? BakeShadowState::Irrelevant : BakeShadowState::DistanceField));
        for (const float value : scene.Data().channels[0]) {
            CHECK((value == 1.0f || value == BakeShadowNotCovered));
        }
    }
}

// 채널을 받지 못했거나 이 할당을 비추지 않는 광원은 목록에 없다.
TEST(BakeStaticShadow_RejectsWrongUnits) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    (void)scene.AddStationary(BakeLightType::Point, Vec3(0.0f, 0.0f, 500.0f), 100.0f);
    (void)scene.AddSun();
    BakeLight& fixed = scene.AddStationary(BakeLightType::Point, Vec3(0.0f, 0.0f, 10.0f), 100.0f);
    fixed.mobility = BakeLightMobility::Static;
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 1);
    CHECK(scene.Data().lights[0].light == 1);

    auto tiles = BakeTileTriangles::TryMake(scene.Scene(), 0, scene.Memory());
    BakeBruteForceBackend backend(scene.Memory());
    REQUIRE(tiles);
    REQUIRE(backend.Prepare(scene.Scene(), {}));
    const auto errorOf = [&](const BakeWorkUnit& unit, const CancelToken& cancel) noexcept {
        BakeSerialSplitter splitter;
        auto baked = BakeStaticShadow(scene.Scene(), unit, tiles.Value(), backend, splitter, cancel,
                                      scene.Memory());
        return baked ? ErrorCode::None : baked.Error();
    };
    CHECK(errorOf(scene.Unit(), {}) == ErrorCode::None);
    BakeWorkUnit wrong = scene.Unit();
    wrong.kind = BakeWorkUnitKind::Lightmap;
    CHECK(errorOf(wrong, {}) == ErrorCode::InvalidArgument);
    wrong = scene.Unit();
    wrong.rect.width = Resolution - 1;
    CHECK(errorOf(wrong, {}) == ErrorCode::InvalidArgument);

    auto cancel = CancelSource::Create(scene.Memory());
    REQUIRE(cancel);
    cancel.Value().Cancel();
    CHECK(errorOf(scene.Unit(), cancel.Value().Token()) == ErrorCode::Cancelled);
}

} // namespace rocks::ignis::test::bake_distance_field_tests_file
