#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>

// 유리 거리장 모양 기록 시험이다(Docs/Design/UiToolkit 43.8절 4·5 — LQ4b): fieldImage를 화소
// 크기·spread로 풀어 field를 채우기, 반경·resolver 거부, 같은 그룹의 거리장 페이지가 다르면 명령을
// 나누기. 화소는 UiDemo self-test(VerifyGlassField)가 본다.

namespace rocks::ui {

namespace {

constexpr VectorImageKey FieldStarKey = VectorImageKey::FromPath("Test/Star");
constexpr VectorImageKey FieldHeartKey = VectorImageKey::FromPath("Test/Heart");
const Box2<float> FieldStubUv({0.25f, 0.5f}, {0.5f, 0.75f});

// 거리장을 푸는 시험 대역이다. 별은 페이지 1, 하트는 페이지 2이고 마지막 요청을 기억한다.
class FieldStubResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        return Result<ResolvedVectorImage>::Success({});
    }

    Result<ResolvedDistanceField> ResolveDistanceField(VectorImageKey key, uint32 width,
                                                       uint32 height,
                                                       uint32 spreadPixels) noexcept override {
        if (key != FieldStarKey && key != FieldHeartKey) {
            return Result<ResolvedDistanceField>::Failure(ErrorCode::NotFound);
        }

        lastWidth = width;
        lastHeight = height;
        lastSpread = spreadPixels;
        ResolvedDistanceField field;
        field.resource = {0, key == FieldStarKey ? 1u : 2u};
        field.uv = FieldStubUv;
        field.width = width;
        field.height = height;
        field.spreadPixels = spreadPixels;
        return Result<ResolvedDistanceField>::Success(field);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    uint32 lastWidth = 0;
    uint32 lastHeight = 0;
    uint32 lastSpread = 0;
};

// 거리장을 만들지 않는 resolver다(기본 구현 Unsupported).
class FieldColorOnlyResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        return Result<ResolvedVectorImage>::Success({});
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

GlassPaint FieldGlass(VectorImageKey key) noexcept {
    GlassPaint glass;
    glass.shape.fieldImage = key;
    return glass;
}

// 그룹 공간(200 x 60, 창 (5, 7))의 거리장·해석 멤버다.
Geometry FieldGroupSpace() noexcept {
    return Geometry::Root({200, 60}, {1, 0, 0, 1, 5, 7});
}

Result<void> AddFieldMember(PaintList& list, VectorImageKey key, Box2<float> rect) noexcept {
    GlassPaint glass = FieldGlass(key);
    glass.group = 1;
    glass.space = FieldGroupSpace();
    glass.shape.rect = rect;
    return list.TryAddGlass(
        Geometry::Root(rect.Size(), {1, 0, 0, 1, 5 + rect.min.x, 7 + rect.min.y}), glass, 0);
}

} // namespace

// 혼자인 거리장 유리는 기록 크기 x 배율 화소(GlassFieldSizeStepPixels 배수로 올림)로 풀리고
// spread는 합칠 거리에서 정한다(43.10절 8·9).
TEST(UiFramework_GlassFieldShapeResolvesField) {
    SystemAllocator allocator;
    PaintList list(allocator);
    FieldStubResolver resolver;
    list.SetVectorImageResolver(&resolver);

    // 80 x 40을 2배로 그린다: 화소 160 x 80, spread = ceil(16 x 2) + 2 = 34, 배율 0.5.
    const Geometry scaled = Geometry::Root({80, 40}, {2, 0, 0, 2, 10, 4});
    REQUIRE(list.TryAddGlass(scaled, FieldGlass(FieldStarKey), 0));
    CHECK(resolver.lastWidth == 160);
    CHECK(resolver.lastHeight == 80);
    CHECK(resolver.lastSpread == 34);
    REQUIRE(list.Glass().Size() == 1);
    const GlassShapeField& field = list.Glass()[0].shape.field;
    CHECK(field.resource == SlotHandle(0, 1));
    CHECK(field.uv == FieldStubUv);
    CHECK(field.distanceScale == Vec2(0.5f, 0.5f));
    CHECK(field.spreadPixels == 34.0f);

    // 합칠 거리가 0이면 턱·띠 폭과 상관없이 하한 4, 크면 상한 64다. 20 x 20은 32 x 32로 올리고
    // 배율은 축마다 20 / 32다.
    GlassPaint thin = FieldGlass(FieldStarKey);
    thin.style.bezelWidth = 24;
    thin.style.rimWidth = 8;
    thin.style.mergeDistance = 0;
    REQUIRE(list.TryAddGlass(Geometry::Root({20, 20}, {}), thin, 0));
    CHECK(resolver.lastSpread == MinGlassFieldSpreadPixels);
    CHECK(resolver.lastWidth == 2 * GlassFieldSizeStepPixels);
    CHECK(resolver.lastHeight == 2 * GlassFieldSizeStepPixels);
    CHECK(list.Glass()[list.Glass().Size() - 1].shape.field.distanceScale ==
          Vec2(20.0f / 32.0f, 20.0f / 32.0f));

    // 크기가 단위 안에서 바뀌면 같은 화소 크기다(크기 애니메이션이 거리장을 새로 만들지 않는다).
    REQUIRE(list.TryAddGlass(Geometry::Root({33, 47}, {}), thin, 0));
    CHECK(resolver.lastWidth == 3 * GlassFieldSizeStepPixels);
    CHECK(resolver.lastHeight == 3 * GlassFieldSizeStepPixels);
    REQUIRE(list.TryAddGlass(Geometry::Root({48, 40}, {}), thin, 0));
    CHECK(resolver.lastWidth == 3 * GlassFieldSizeStepPixels);
    CHECK(resolver.lastHeight == 3 * GlassFieldSizeStepPixels);
    GlassPaint wide = FieldGlass(FieldStarKey);
    wide.style.mergeDistance = MaxGlassMergeDistance;
    REQUIRE(list.TryAddGlass(Geometry::Root({20, 20}, {}), wide, 0));
    CHECK(resolver.lastSpread == MaxGlassFieldSpreadPixels);

    // 화소 크기는 띠를 더해도 MaxVectorImagePixels 안이다.
    REQUIRE(list.TryAddGlass(Geometry::Root({4000, 30}, {}), wide, 0));
    CHECK(resolver.lastWidth == MaxVectorImagePixels - 2 * MaxGlassFieldSpreadPixels);
    CHECK(resolver.lastHeight == 2 * GlassFieldSizeStepPixels);

    // 해석 모양은 호출자가 준 field 값을 버린다.
    GlassPaint analytic;
    analytic.shape.field.distanceScale = {9, 9};
    analytic.shape.field.resource = {3, 3};
    REQUIRE(list.TryAddGlass(Geometry::Root({20, 20}, {}), analytic, 0));
    CHECK(list.Glass()[list.Glass().Size() - 1].shape.field == GlassShapeField{});
}

// 반경이 있거나 거리장을 풀 수 없으면 거부하고 목록은 그대로다.
TEST(UiFramework_GlassFieldShapeRejects) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry geometry = Geometry::Root({40, 40}, {});
    CHECK(list.TryAddGlass(geometry, FieldGlass(FieldStarKey), 0).Error() ==
          ErrorCode::Unsupported);

    FieldColorOnlyResolver colorOnly;
    list.SetVectorImageResolver(&colorOnly);
    CHECK(list.TryAddGlass(geometry, FieldGlass(FieldStarKey), 0).Error() ==
          ErrorCode::Unsupported);

    FieldStubResolver resolver;
    list.SetVectorImageResolver(&resolver);
    CHECK(list.TryAddGlass(geometry, FieldGlass(VectorImageKey::FromPath("Test/Missing")), 0)
              .Error() == ErrorCode::NotFound);
    GlassPaint rounded = FieldGlass(FieldStarKey);
    rounded.shape.cornerRadius = {0, 0, 4, 0};
    CHECK(list.TryAddGlass(geometry, rounded, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(list.Boxes().IsEmpty() && list.Glass().IsEmpty());
}

// 한 명령은 거리장 페이지 하나만 묶는다. 해석 모양은 어느 페이지 명령에도 들고, 다른 페이지의
// 멤버는 새 명령이며 나눈 횟수를 센다. 유리 명령의 resource는 그 페이지다.
TEST(UiFramework_GlassFieldPagesSplitGroup) {
    SystemAllocator allocator;
    PaintList list(allocator);
    FieldStubResolver resolver;
    list.SetVectorImageResolver(&resolver);
    REQUIRE(AddFieldMember(list, FieldStarKey, Box2<float>({0, 0}, {40, 40})));
    GlassPaint box;
    box.group = 1;
    box.space = FieldGroupSpace();
    box.shape.rect = Box2<float>({50, 0}, {90, 40});
    REQUIRE(list.TryAddGlass(Geometry::Root({40, 40}, {1, 0, 0, 1, 55, 7}), box, 0));
    REQUIRE(AddFieldMember(list, FieldHeartKey, Box2<float>({100, 0}, {140, 40})));
    REQUIRE(list.TryAddGlass(Geometry::Root({20, 20}, {}), GlassPaint{}, 0));

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Glass().Size() == 3);
    CHECK(batch.Glass()[0].shapeCount == 2);
    CHECK(batch.Glass()[0].fieldResource == SlotHandle(0, 1));
    CHECK(batch.Glass()[1].shapeCount == 1);
    CHECK(batch.Glass()[1].fieldResource == SlotHandle(0, 2));
    CHECK(batch.Glass()[2].fieldResource.IsNull());
    CHECK(batch.GlassFieldPageSplits() == 1);
    CHECK(batch.GlassGroupOverflows() == 0);
    usize glassCommands = 0;
    for (const DrawCommand& command : batch.Commands()) {
        if (command.operation == PaintOperation::Glass) {
            CHECK(command.resource == batch.Glass()[command.glassIndex].fieldResource);
            ++glassCommands;
        }
    }

    CHECK(glassCommands == 3);
}

} // namespace rocks::ui
