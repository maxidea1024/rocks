#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <UiRender/GlassShading.h>

// Liquid glass CPU 기준 시험이다(Docs/Design/UiToolkit 43.2–43.5절 — LQ1). 기대값은 식을 배정밀도로
// 따로 계산한 값이다(float 오차 허용). 셰이더(UiGlass.rsf)는 같은 식이고 UiDemo self-test가 GPU
// 픽셀을 이 함수의 예측 자리와 비교한다.
namespace rocks::ui {

namespace {

constexpr float GlassTolerance = 1.0e-3f;
constexpr float GlassDiagonal = 0.70710678f;

bool GlassNear(float actual, float expected, float tolerance = GlassTolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

bool GlassNear(Vec2 actual, Vec2 expected) noexcept {
    return GlassNear(actual.x, expected.x) && GlassNear(actual.y, expected.y);
}

} // namespace

// 100 x 60 상자: 가운데·변 가까이·모서리(매끄러움 0의 원호와 매끄러움 1/3의 지수 3)·반경 자르기·
// 큰 반경의 매끄러움 줄이기.
TEST(UiRender_GlassShapeDistanceMatchesHandValues) {
    const Vec2 size{100, 60};
    const Vec4 square{};
    GlassShapeSample sample = SampleGlassShape({50, 30}, size, square, 0);
    CHECK(GlassNear(sample.distance, -30) && GlassNear(sample.normal, {0, 1}));
    sample = SampleGlassShape({2, 30}, size, square, 0);
    CHECK(GlassNear(sample.distance, -2) && GlassNear(sample.normal, {-1, 0}));
    sample = SampleGlassShape({50, 59}, size, square, 0);
    CHECK(GlassNear(sample.distance, -1) && GlassNear(sample.normal, {0, 1}));

    // 반경 20 모서리 바깥 대각선(0, 0): q = (20, 20), 원호 20√2 - 20, 지수 3은 20·2^(1/3) - 20
    // (매끄러움 1/3은 자리 30 / 20 - 1 = 0.5보다 작아 그대로다).
    const Vec4 round{20, 20, 20, 20};
    sample = SampleGlassShape({0, 0}, size, round, 0);
    CHECK(GlassNear(sample.distance, 8.284271f) &&
          GlassNear(sample.normal, {-GlassDiagonal, -GlassDiagonal}));
    sample = SampleGlassShape({0, 0}, size, round, 1.0f / 3.0f);
    CHECK(GlassNear(sample.distance, 5.198421f) &&
          GlassNear(sample.normal, {-GlassDiagonal, -GlassDiagonal}));
    // 원호 위 점(오른쪽 아래 모서리 가운데 (80, 40) + 20(cos45°, sin45°))은 거리 0이다.
    sample = SampleGlassShape({80 + 20 * GlassDiagonal, 40 + 20 * GlassDiagonal}, size, round, 0);
    CHECK(GlassNear(sample.distance, 0) &&
          GlassNear(sample.normal, {GlassDiagonal, GlassDiagonal}));
    // 모서리 반경은 사분면마다 다르다(오른쪽 위만 반경 20).
    sample = SampleGlassShape({100, 0}, size, {0, 20, 0, 0}, 0);
    CHECK(GlassNear(sample.distance, 8.284271f));
    sample = SampleGlassShape({0, 0}, size, {0, 20, 0, 0}, 0);
    CHECK(GlassNear(sample.distance, 0));
    // 반경은 짧은 변의 반(30)으로 잘려 캡슐 끝이 경계에 닿는다.
    sample = SampleGlassShape({0, 30}, size, {100, 100, 100, 100}, 0);
    CHECK(GlassNear(sample.distance, 0) && GlassNear(sample.normal, {-1, 0}));

    CHECK(GlassNear(GlassCornerExponent(0), GlassCornerExponentMin));
    CHECK(GlassNear(GlassCornerExponent(1), GlassCornerExponentMax));
    CHECK(GlassNear(GlassCornerExponent(0.6f), 3.8f));

    // 매끄러움 1이어도 자리(30 / 20 - 1 = 0.5)만큼만 쓴다: 지수 3.5, 20·2^(1/3.5) - 20.
    sample = SampleGlassShape({0, 0}, size, round, 1);
    CHECK(GlassNear(sample.distance, 4.380273f));
    // 원(반경 = 짧은 변의 반)은 매끄러움과 상관없이 원호다: 60 x 60, 반경 30, 대각선 바깥 (0, 0).
    sample = SampleGlassShape({0, 0}, {60, 60}, {30, 30, 30, 30}, 0.6f);
    CHECK(GlassNear(sample.distance, 12.426407f));
    CHECK(GlassNear(GlassEffectiveSmoothing(0.6f, 30, 30), 0));
    CHECK(GlassNear(GlassEffectiveSmoothing(0.6f, 10, 30), 0.6f));
    CHECK(GlassNear(GlassEffectiveSmoothing(0.6f, 20, 30), 0.5f));
    CHECK(GlassNear(GlassEffectiveSmoothing(0.6f, 0, 30), 0));
}

// 턱 높이와 굴절 밀림(턱 14, 두께 20): 가장자리 가까이 크고 안쪽으로 0, 굴절률이 크면 커진다.
TEST(UiRender_GlassRefractionMatchesHandValues) {
    CHECK(GlassNear(GlassBezelHeight(1, 20), 20));
    CHECK(GlassNear(GlassBezelHeight(0.5f, 20), 19.679897f));
    CHECK(GlassNear(GlassBezelHeight(0, 20), 0.632456f));
    CHECK(GlassNear(GlassRefractionOffset(-2, 14, 20, 1.5f), 7.217853f, 2.0e-3f));
    CHECK(GlassNear(GlassRefractionOffset(-7, 14, 20, 1.5f), 1.224761f));
    CHECK(GlassNear(GlassRefractionOffset(-7, 14, 20, 2.0f), 1.836267f));
    CHECK(GlassRefractionOffset(-14, 14, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(-20, 14, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(1, 14, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(-2, 14, 20, 1.0f) == 0);
    CHECK(GlassRefractionOffset(-2, 0, 20, 1.5f) == 0);
    CHECK(GlassRefractionOffset(-2, 14, 0, 1.5f) == 0);
    // 턱 안쪽으로 갈수록 줄어든다.
    float previous = GlassRefractionOffset(-0.5f, 14, 20, 1.5f);
    for (float distance = -1.5f; distance > -14; distance -= 1) {
        const float offset = GlassRefractionOffset(distance, 14, 20, 1.5f);
        CHECK(offset <= previous);
        previous = offset;
    }
}

// 빛 225도(왼쪽 위): 왼쪽 가장자리는 빛 쪽, 오른쪽은 반대쪽 세기, 띠 밖·띠 폭 0은 0이다.
TEST(UiRender_GlassRimLightFollowsLightAngle) {
    const Vec2 light = GlassLightDirection(DefaultGlassLightAngle);
    CHECK(GlassNear(light, {-GlassDiagonal, -GlassDiagonal}));
    CHECK(GlassNear(GlassLightDirection(0), {1, 0}));
    CHECK(GlassNear(GlassLightDirection(90), {0, 1}));
    CHECK(GlassNear(GlassRimLight(0, {-1, 0}, light, 1.5f, 0.6f, 0.3f), 0.3f));
    CHECK(GlassNear(GlassRimLight(0, {1, 0}, light, 1.5f, 0.6f, 0.3f), 0.15f));
    CHECK(GlassNear(GlassRimLight(-1.5f, {-1, 0}, light, 1.5f, 0.6f, 0.3f), 0));
    // 띠 가운데(0.75)는 smoothstep 0.5라 반이다.
    CHECK(GlassNear(GlassRimLight(-0.75f, {-1, 0}, light, 1.5f, 0.6f, 0.3f), 0.15f));
    CHECK(GlassRimLight(0, {-1, 0}, light, 0, 0.6f, 0.3f) == 0);
}

// 셰이더 상수는 스타일 값을 UiGlassConstants 자리에 싣는다.
TEST(UiRender_GlassShaderConstantsPackStyle) {
    GlassDraw paint;
    paint.shapeCount = 1;
    paint.shapes[0].cornerRadius = {1, 2, 3, 4};
    paint.shapes[0].opacity = 0.5f;
    paint.style.cornerSmoothing = 0;
    paint.style.lightAngle = 0;
    const Vec4 screen{0.1f, -0.2f, -1, 1};
    const Vec4 result{8, 4, 0.25f, 0.5f};
    const GlassShaderConstants constants = MakeGlassShaderConstants(screen, result, 2, paint);
    CHECK(constants.screen == screen && constants.resultRect == result);
    CHECK(GlassNear(constants.light.x, 2) && GlassNear(constants.light.y, 1) &&
          GlassNear(constants.light.z, 0));
    CHECK(constants.light.w == DefaultGlassRimWidth);
    CHECK(constants.shape == Vec4(0, 1, DefaultGlassMergeDistance, DefaultGlassHighlightLimit));
    CHECK(constants.optics == Vec4(DefaultGlassBezelWidth, DefaultGlassThickness,
                                   DefaultGlassRefractiveIndex, DefaultGlassDispersion));
    CHECK(constants.tint == DefaultGlassTint);
    CHECK(constants.color == Vec4(DefaultGlassSaturation, DefaultGlassBrightness,
                                  DefaultGlassRimIntensity, DefaultGlassRimBackIntensity));
}

// 밝기 상한: 0이면 그대로, 어두운 색은 거의 그대로, 밝을수록 상한에 다가가되 넘지 않는다. 순서는
// 뒤집히지 않고, premultiplied 색은 alpha만큼 상한도 줄어 같은 배율이다.
TEST(UiRender_GlassHighlightLimitCompressesBrightBackgrounds) {
    constexpr float Limit = 0.4f;
    const auto level = [](float gray) noexcept {
        return gray * GlassHighlightScale({gray, gray, gray, 1}, Limit);
    };
    CHECK(GlassHighlightScale({1, 1, 1, 1}, 0) == 1.0f);
    CHECK(GlassHighlightScale({0, 0, 0, 0}, Limit) == 1.0f);
    CHECK(level(0.1f) > 0.099f && level(0.1f) <= 0.1f);
    // L = 상한이면 (1 + 1)^(-1/3)배다.
    CHECK(GlassNear(level(Limit), Limit * 0.7937f));
    float before = 0;
    for (float gray = 0.05f; gray <= 1.0f; gray += 0.05f) {
        CHECK(level(gray) > before && level(gray) < Limit);
        before = level(gray);
    }

    // 초록은 파랑보다 밝은 색이라 더 눌린다.
    CHECK(GlassHighlightScale({0, 1, 0, 1}, Limit) < GlassHighlightScale({0, 0, 1, 1}, Limit));
    CHECK(GlassNear(GlassHighlightScale({0.25f, 0.4f, 0.1f, 0.5f}, Limit),
                    GlassHighlightScale({0.5f, 0.8f, 0.2f, 1}, Limit)));

    GlassDraw draw;
    draw.style.highlightLimit = Limit;
    CHECK(MakeGlassShaderConstants({}, {}, 1, draw).shape.w == Limit);
}

// 두 20 x 20 상자((0, 0)과 (30, 0), 반경 0) 사이 틈 10의 가운데 (25, 10)은 두 거리 5가 같아
// h = 0.5다: k = 16이면 5 - 16 / 4 = 1(아직 밖), k = 24면 -1(이어짐), k = 0이면 5다. 법선은 반대라
// 섞으면 0이 되어 앞 모양 법선을 쓴다. 불투명도는 소속도 최댓값이라(43.10절 2) 목은 큰 α 1이다.
TEST(UiRender_GlassGroupSmoothMinMatchesHandValues) {
    GlassShape shapes[2];
    shapes[0].rect = {{0, 0}, {20, 20}};
    shapes[1].rect = {{30, 0}, {50, 20}};
    shapes[1].opacity = 0.5f;
    GlassGroupSample sample = SampleGlassGroup({25, 10}, shapes, 0, 16);
    CHECK(GlassNear(sample.distance, 1));
    CHECK(GlassNear(sample.normal, {1, 0}));
    CHECK(GlassNear(sample.opacity, 1));
    CHECK(GlassNear(SampleGlassGroup({25, 10}, shapes, 0, 24).distance, -1));
    CHECK(GlassNear(SampleGlassGroup({25, 10}, shapes, 0, 0).distance, 5));

    // 둘째 상자 안 (40, 10): a = 20, b = -10이라 h = 0 — 둘째 모양 그대로다.
    sample = SampleGlassGroup({40, 10}, shapes, 0, 16);
    CHECK(GlassNear(sample.distance, -10));
    CHECK(GlassNear(sample.opacity, 0.5f));
    // 위쪽 틈 (25, -2): a = b = √(25 + 4) = 5.385165, h = 0.5, d = 5.385165 - 4.
    sample = SampleGlassGroup({25, -2}, shapes, 0, 16);
    CHECK(GlassNear(sample.distance, 1.385165f));
    CHECK(GlassNear(sample.normal, {0, -1}));

    const Span<const GlassShape> none;
    CHECK(SampleGlassGroup({0, 0}, none, 0, 16).opacity == 0);
}

// 모양 상수 버퍼는 앞 shapeCount개의 사각형(최소·최대)·반경·불투명도를 싣고 나머지는 0이다. 모양
// 수는 상한으로 자른다.
TEST(UiRender_GlassShapeConstantsPackShapes) {
    GlassDraw draw;
    draw.shapeCount = 2;
    draw.shapes[0].rect = {{1, 2}, {30, 40}};
    draw.shapes[0].cornerRadius = {4, 5, 6, 7};
    draw.shapes[1].rect = {{50, 2}, {90, 40}};
    draw.shapes[1].opacity = 0.25f;
    draw.style.mergeDistance = 24;
    const GlassShapeConstants shapes = MakeGlassShapeConstants(draw);
    CHECK(shapes.rects[0] == Vec4(1, 2, 30, 40) && shapes.rects[1] == Vec4(50, 2, 90, 40));
    CHECK(shapes.radii[0] == Vec4(4, 5, 6, 7) && shapes.radii[1] == Vec4{});
    CHECK(shapes.opacity[0] == Vec4(1, 0, 0, 0) && shapes.opacity[1] == Vec4(0.25f, 0, 0, 0));
    CHECK(shapes.rects[2] == Vec4{} && shapes.opacity[2] == Vec4{});
    const GlassShaderConstants constants = MakeGlassShaderConstants({}, {}, 1, draw);
    CHECK(constants.shape == Vec4(DefaultGlassCornerSmoothing, 2, 24, 0));

    draw.shapeCount = MaxGlassGroupShapes + 3;
    CHECK(MakeGlassShaderConstants({}, {}, 1, draw).shape.y ==
          static_cast<float>(MaxGlassGroupShapes));
}

namespace {

// 거리장 시험 페이지다(16 x 32). 그림 영역은 띠 2를 뺀 열 2..14·행 2..30이다.
constexpr uint32 FieldPageWidth = 16;
constexpr uint32 FieldPageHeight = 32;
constexpr float FieldPageSpread = 2;
// 세로 경계 거리장의 경계 열(텍셀 가운데 c의 값이 c - 8)이다.
constexpr float FieldEdgeColumn = 8;

// 명령 공간 (10, 20)-(34, 76)에 그린 거리장 모양이다(필드 화소당 2 단위).
GlassShape FieldTestShape() noexcept {
    GlassShape shape;
    shape.rect = {{10, 20}, {34, 76}};
    // 거리장 모양 판정은 풀린 자원이다(IsGlassFieldShape — 출처 칸은 보지 않는다).
    shape.field.resource = SlotHandle(0, 1);
    shape.field.uv = {{2.0f / FieldPageWidth, 2.0f / FieldPageHeight},
                      {14.0f / FieldPageWidth, 30.0f / FieldPageHeight}};
    shape.field.distanceScale = {2, 2};
    shape.field.spreadPixels = FieldPageSpread;
    return shape;
}

// 대각 경계 거리장의 경계(텍셀 좌표 u + v = 24)다.
constexpr float FieldDiagonalSum = 24;

} // namespace

// 세로 경계 거리장(값이 선형이라 bilinear가 정확하다): 지역 거리 lx - 22, 법선 (1, 0). rect 상자
// 거리가 크면 상자 쪽, 띠 밖은 반 텍셀 들인 자리로 잘린다. 평평한 장은 법선 0이다.
TEST(UiRender_GlassFieldShapeMatchesHandValues) {
    float edge[FieldPageWidth * FieldPageHeight];
    float flat[FieldPageWidth * FieldPageHeight];
    for (uint32 y = 0; y < FieldPageHeight; ++y) {
        for (uint32 x = 0; x < FieldPageWidth; ++x) {
            edge[y * FieldPageWidth + x] = static_cast<float>(x) + 0.5f - FieldEdgeColumn;
            flat[y * FieldPageWidth + x] = -3;
        }
    }

    const GlassFieldPage page{Span<const float>(edge, FieldPageWidth * FieldPageHeight),
                              FieldPageWidth, FieldPageHeight};
    const GlassShape shape = FieldTestShape();
    // 안쪽(거리장 -4가 상자 -8보다 크다)과 rect 안 모양 밖(8).
    GlassShapeSample sample = SampleGlassFieldShape({18, 48}, shape, page);
    CHECK(GlassNear(sample.distance, -4) && GlassNear(sample.normal, {1, 0}));
    sample = SampleGlassFieldShape({30, 48}, shape, page);
    CHECK(GlassNear(sample.distance, 8) && GlassNear(sample.normal, {1, 0}));
    // rect 오른쪽 16 밖: 거리장은 열 15.5에서 잘려 15, 상자 16이 이긴다.
    sample = SampleGlassFieldShape({50, 48}, shape, page);
    CHECK(GlassNear(sample.distance, 16) && GlassNear(sample.normal, {1, 0}));
    // rect 왼쪽 30 밖: 거리장은 열 0.5에서 잘려 -15, 상자 30이 이긴다.
    sample = SampleGlassFieldShape({-20, 48}, shape, page);
    CHECK(GlassNear(sample.distance, 30) && GlassNear(sample.normal, {-1, 0}));

    const GlassFieldPage flatPage{Span<const float>(flat, FieldPageWidth * FieldPageHeight),
                                  FieldPageWidth, FieldPageHeight};
    sample = SampleGlassFieldShape({18, 48}, shape, flatPage);
    CHECK(GlassNear(sample.distance, -6) && GlassNear(sample.normal, {0, 0}));

    // 페이지가 없거나 크기가 맞지 않으면 덮지 않는다.
    CHECK(SampleGlassFieldShape({18, 48}, shape, {}).distance == NumericLimits<float>::Max());
    const GlassFieldPage wrong{Span<const float>(edge, 3), FieldPageWidth, FieldPageHeight};
    CHECK(SampleGlassFieldShape({18, 48}, shape, wrong).distance == NumericLimits<float>::Max());

    // 그룹은 거리장 모양을 같은 함수로 읽는다.
    const GlassGroupSample merged = SampleGlassGroup({18, 48}, Span<const GlassShape>(&shape, 1),
                                                     DefaultGlassCornerSmoothing, 0, page);
    CHECK(GlassNear(merged.distance, -4) && GlassNear(merged.normal, {1, 0}));
}

// 거리장 모양은 opacity yz에 (1, spread), 반경 칸 xy에 축별 배율, fields에 uv를 싣는다(43.10절 7).
// 해석 모양은 0이다.
TEST(UiRender_GlassShapeConstantsPackFields) {
    GlassDraw draw;
    draw.shapeCount = 2;
    draw.shapes[0] = FieldTestShape();
    draw.shapes[0].opacity = 0.5f;
    draw.shapes[1].rect = {{50, 2}, {90, 40}};
    const GlassShapeConstants shapes = MakeGlassShapeConstants(draw);
    CHECK(shapes.opacity[0] == Vec4(0.5f, 1, FieldPageSpread, 0));
    CHECK(shapes.radii[0] == Vec4(2, 2, 0, 0));
    CHECK(shapes.fields[0] == Vec4(2.0f / FieldPageWidth, 2.0f / FieldPageHeight,
                                   14.0f / FieldPageWidth, 30.0f / FieldPageHeight));
    CHECK(shapes.opacity[1] == Vec4(1, 0, 0, 0) && shapes.fields[1] == Vec4{});

    // 텍스처 출처(fieldImage 없음)도 풀린 자원이 있으면 거리장이고, 출처만 있고 풀리지 않은 값은
    // 해석 모양이다(43.8절 16).
    draw.shapeCount = 4;
    draw.shapes[2] = FieldTestShape();
    draw.shapes[2].fieldTexture.texture = SlotHandle(0, 1);
    draw.shapes[3].rect = {{0, 0}, {8, 8}};
    draw.shapes[3].fieldImage = VectorImageKey::FromPath("Test/Edge");
    const GlassShapeConstants mixed = MakeGlassShapeConstants(draw);
    CHECK(mixed.opacity[2] == Vec4(1, 1, FieldPageSpread, 0));
    CHECK(mixed.opacity[3] == Vec4(1, 0, 0, 0));
}

// 겹친 멤버의 불투명도는 소속도 최댓값이다(43.10절 2). A (0, 0)-(40, 40) α 1과 B (20, 0)-(60, 40)
// α 0이 겹친다(k 16).
TEST(UiRender_GlassGroupOpacityUsesMembership) {
    GlassShape shapes[2];
    shapes[0].rect = {{0, 0}, {40, 40}};
    shapes[1].rect = {{20, 0}, {60, 40}};
    shapes[1].opacity = 0;
    // 둘 다 안이고 B가 더 깊다(a = -5, b = -15): 깊이로 섞으면 0.1875라 A에 구멍이 났다.
    CHECK(GlassNear(SampleGlassGroup({35, 20}, shapes, 0, 16).opacity, 1));
    // B만 안, A 바깥 15: m_A = 1 - 15 / 16이라 A의 꼬리만 남는다.
    CHECK(GlassNear(SampleGlassGroup({55, 20}, shapes, 0, 16).opacity, 1.0f / 16.0f));
    // A 바깥 19(k 넘음): α 0인 B 자리는 원본 그대로다.
    CHECK(GlassNear(SampleGlassGroup({59, 20}, shapes, 0, 16).opacity, 0));
    // α는 B의 α에 연속이다.
    shapes[1].opacity = 0.001f;
    CHECK(GlassNear(SampleGlassGroup({59, 20}, shapes, 0, 16).opacity, 0.001f));
    CHECK(GlassNear(SampleGlassGroup({35, 20}, shapes, 0, 16).opacity, 1));
    shapes[1].opacity = 0;

    // k = 0이면 안쪽 모양 중 큰 α, 모두 밖이면 가장 가까운 모양의 α다.
    CHECK(GlassNear(SampleGlassGroup({35, 20}, shapes, 0, 0).opacity, 1));
    CHECK(GlassNear(SampleGlassGroup({70, 20}, shapes, 0, 0).opacity, 0));
    CHECK(GlassNear(SampleGlassGroup({-10, 20}, shapes, 0, 0).opacity, 1));

    // 소속도 함수 손 계산이다.
    CHECK(GlassNear(GlassMembership(-3, 16), 1));
    CHECK(GlassNear(GlassMembership(4, 16), 0.75f));
    CHECK(GlassNear(GlassMembership(20, 16), 0));
    CHECK(GlassMembership(0, 0) == 1 && GlassMembership(0.01f, 0) == 0);
}

// 늘린 거리장(축 배율 2·4)의 대각 경계: 필드 f = (u + v - 24) / √2(텍셀 좌표), 명령 공간 경계
// 법선은 (1/2, 1/4) 방향 = (2, 1) / √5, 거리 = f / |((1, 1) / √2) / (2, 4)| = f · 2.529822(43.10절
// 7).
TEST(UiRender_GlassFieldShapeUsesAxisScales) {
    float diagonal[FieldPageWidth * FieldPageHeight];
    for (uint32 y = 0; y < FieldPageHeight; ++y) {
        for (uint32 x = 0; x < FieldPageWidth; ++x) {
            diagonal[y * FieldPageWidth + x] =
                (static_cast<float>(x) + static_cast<float>(y) + 1.0f - FieldDiagonalSum) *
                GlassDiagonal;
        }
    }

    const GlassFieldPage page{Span<const float>(diagonal, FieldPageWidth * FieldPageHeight),
                              FieldPageWidth, FieldPageHeight};
    // 그림 영역 12 x 28 텍셀을 24 x 112에 잇는다(sx 2, sy 4).
    GlassShape shape = FieldTestShape();
    shape.rect = {{10, 20}, {34, 132}};
    shape.field.distanceScale = {2, 4};
    // (18, 68)은 텍셀 (6, 14): f = -4 / √2.
    const GlassShapeSample sample = SampleGlassFieldShape({18, 68}, shape, page);
    CHECK(GlassNear(sample.distance, -4.0f * GlassDiagonal * 2.529822f));
    CHECK(GlassNear(sample.normal, {0.894427f, 0.447214f}));

    // 같은 배율이면 f · s다(늘리지 않은 경우와 같다). (18, 48)은 텍셀 (6, 16): f = -2 / √2.
    shape.rect = {{10, 20}, {34, 76}};
    shape.field.distanceScale = {2, 2};
    const GlassShapeSample uniform = SampleGlassFieldShape({18, 48}, shape, page);
    CHECK(GlassNear(uniform.distance, -2.0f * GlassDiagonal * 2.0f));
    CHECK(GlassNear(uniform.normal, {GlassDiagonal, GlassDiagonal}));
}

} // namespace rocks::ui
