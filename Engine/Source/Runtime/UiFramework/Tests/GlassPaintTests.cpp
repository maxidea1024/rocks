#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// Liquid glass 기록 시험이다(Docs/Design/UiToolkit 43.5절 1·2 — LQ1): 스타일 범위 검사, 유리 풀
// 기록과 거부, batch 복사·지역 상자 정점·명령 나눔, 다른 목록으로 옮기기(clip·풀 없음), 캐시 다시
// 조립. 화소는 UiDemo self-test(VerifyGlassQuality)가 본다.

namespace rocks::ui {

namespace {

constexpr Vec4 GlassRadius{12, 12, 12, 12};

Geometry GlassGeometry(float x = 0) noexcept {
    return Geometry::Root({80, 40}, {1, 0, 0, 1, x, 4});
}

GlassPaint RoundGlass() noexcept {
    GlassPaint glass;
    glass.shape.cornerRadius = GlassRadius;
    return glass;
}

// 그룹 공간(200 x 60, 창 (5, 7)에서 시작)이다.
Geometry GroupSpace() noexcept {
    return Geometry::Root({200, 60}, {1, 0, 0, 1, 5, 7});
}

// 그룹 공간 사각형 rect의 멤버 기록이다(기록 geometry는 그 사각형).
GlassPaint GroupMember(GlassGroupKey group, Box2<float> rect) noexcept {
    GlassPaint glass = RoundGlass();
    glass.group = group;
    glass.space = GroupSpace();
    glass.shape.rect = rect;
    return glass;
}

Geometry MemberGeometry(Box2<float> rect) noexcept {
    return Geometry::Root(rect.Size(), {1, 0, 0, 1, 5 + rect.min.x, 7 + rect.min.y});
}

Result<void> AddMember(PaintList& list, GlassGroupKey group, Box2<float> rect,
                       int32 layer = 0) noexcept {
    return list.TryAddGlass(MemberGeometry(rect), GroupMember(group, rect), layer);
}

// 유리를 그리는 요소다(색조를 바꾸면 다시 그린다).
class GlassTestElement final : public Element {
    ROCKS_UI_ELEMENT(GlassTestElement, Element)

public:
    explicit GlassTestElement(Allocator& allocator) noexcept : Element(allocator) {
    }

    void SetTint(LinearColor tint) noexcept {
        tint_ = tint;
        InvalidatePaint();
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        GlassPaint glass = RoundGlass();
        glass.style.tint = tint_;
        return list.TryAddGlass(GetGeometry(), glass, layer);
    }

private:
    LinearColor tint_{1, 1, 1, 0.1f};
};

} // namespace

// 기본 스타일은 유효하고, 범위 밖 값 하나만 있어도 거부한다.
TEST(UiFramework_GlassStyleValidates) {
    CHECK(IsValidGlassStyle(GlassStyle{}));
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const auto invalid = [](auto change) noexcept {
        GlassStyle style;
        change(style);
        return !IsValidGlassStyle(style);
    };
    CHECK(invalid([](GlassStyle& s) noexcept { s.blurStrength = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.bezelWidth = -0.5f; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.thickness = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.refractiveIndex = 0.9f; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.refractiveIndex = 3.1f; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.dispersion = 0.3f; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.saturation = -0.1f; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.brightness = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.highlightLimit = -0.1f; }));
    CHECK(invalid([nan](GlassStyle& s) noexcept { s.highlightLimit = nan; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.tint.a = 1.5f; }));
    CHECK(invalid([nan](GlassStyle& s) noexcept { s.tint.r = nan; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.cornerSmoothing = 1.2f; }));
    CHECK(invalid([nan](GlassStyle& s) noexcept { s.lightAngle = nan; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.rimIntensity = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.rimBackIntensity = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.rimWidth = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.mergeDistance = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.mergeDistance = MaxGlassMergeDistance + 1; }));
    GlassStyle edges;
    edges.refractiveIndex = MaxGlassRefractiveIndex;
    edges.dispersion = MaxGlassDispersion;
    edges.cornerSmoothing = 1;
    edges.blurStrength = 0;
    edges.mergeDistance = MaxGlassMergeDistance;
    CHECK(IsValidGlassStyle(edges));
}

// 유리는 풀에 값을 두고 상자는 칸만 가리킨다. 잘못된 값은 거부하고 목록은 그대로다.
TEST(UiFramework_GlassRecordsInPool) {
    SystemAllocator allocator;
    PaintList list(allocator);
    REQUIRE(list.TryAddGlass(GlassGeometry(), RoundGlass(), 3));
    GlassPaint second = RoundGlass();
    second.style.tint = {0, 0, 1, 0.5f};
    REQUIRE(list.TryAddGlass(GlassGeometry(100), second, 3));
    REQUIRE(list.Boxes().Size() == 2 && list.Glass().Size() == 2);
    CHECK(list.Boxes()[0].operation == PaintOperation::Glass && list.Boxes()[0].glassIndex == 0);
    CHECK(list.Boxes()[1].glassIndex == 1 && list.Boxes()[1].layer == 3);
    CHECK(list.Boxes()[1].cornerRadius == GlassRadius);
    // 혼자인 유리는 모양 사각형과 공간을 기록 geometry로 채운다.
    CHECK(list.Glass()[1].style == second.style);
    CHECK(list.Glass()[1].shape.rect == Box2<float>({0, 0}, {80, 40}));
    CHECK(list.Glass()[1].space == GlassGeometry(100));

    GlassPaint bad = RoundGlass();
    bad.style.refractiveIndex = 0.5f;
    CHECK(list.TryAddGlass(GlassGeometry(), bad, 0).Error() == ErrorCode::InvalidArgument);
    bad = RoundGlass();
    bad.shape.cornerRadius.z = -1;
    CHECK(list.TryAddGlass(GlassGeometry(), bad, 0).Error() == ErrorCode::InvalidArgument);
    bad = RoundGlass();
    bad.opacity = 1.5f;
    CHECK(list.TryAddGlass(GlassGeometry(), bad, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(list.TryAddGlass(Geometry::Root({-1, 4}, {}), RoundGlass(), 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list.Boxes().Size() == 2 && list.Glass().Size() == 2);
    list.Clear();
    CHECK(list.Glass().IsEmpty());
}

// batch는 유리 값을 자기 배열로 복사하고, 같은 값이어도 명령을 묶지 않으며, 정점 색 칸에 지역
// 상자(위치·크기)를 싣는다.
TEST(UiFramework_GlassBatchCopiesValuesAndLocalBox) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const PaintBox under{Geometry::Root({200, 60}, {}), {0.2f, 0.2f, 0.2f, 1}, 0};
    REQUIRE(list.TryAddBox(under));
    GlassPaint first = RoundGlass();
    first.style.tint = {1, 0, 0, 0.25f};
    REQUIRE(list.TryAddGlass(GlassGeometry(), first, 1));
    REQUIRE(list.TryAddGlass(GlassGeometry(100), RoundGlass(), 1));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawCommand> commands = batch.Commands();
    REQUIRE(commands.Size() == 3);
    CHECK(commands[1].operation == PaintOperation::Glass && commands[1].indexCount == 6);
    CHECK(commands[2].operation == PaintOperation::Glass && commands[2].glassIndex == 1);
    REQUIRE(batch.Glass().Size() == 2);
    const GlassDraw& firstDraw = batch.Glass()[commands[1].glassIndex];
    CHECK(firstDraw.style == first.style && firstDraw.shapeCount == 1);
    CHECK(firstDraw.shapes[0].cornerRadius == GlassRadius && firstDraw.shapes[0].opacity == 1);
    CHECK(batch.Glass()[1].style == GlassStyle{} && batch.Glass()[1].shapeCount == 1);
    // 첫 유리의 정점 넷(사각형 뒤 4..7)은 (지역 x, y, 폭, 높이)다. 사각형은 AA 여유 1만큼 넓히고
    // 크기 칸은 넓히기 전 크기다(43.10절 4).
    const Span<const DrawVertex> vertices = batch.Vertices();
    REQUIRE(vertices.Size() == 12);
    CHECK(vertices[4].color == LinearColor(-1, -1, 80, 40));
    CHECK(vertices[6].color == LinearColor(81, 41, 80, 40));
    CHECK(vertices[6].position == Vec2(81, 45));
}

// 기록을 다른 목록에 붙이면 유리 값을 그 풀로 옮기고 칸을 다시 맞춘다. 풀 없이 붙이면 거부한다.
TEST(UiFramework_GlassAppendRecordedMovesValues) {
    SystemAllocator allocator;
    PaintList list(allocator);
    REQUIRE(list.TryAddGlass(GlassGeometry(), RoundGlass(), 0));
    PaintList source(allocator);
    GlassPaint moved = RoundGlass();
    moved.style.dispersion = 0.1f;
    REQUIRE(source.TryAddGlass(GlassGeometry(100), moved, 0));
    REQUIRE(list.PushClip(Geometry::Root({50, 50}, {})));
    REQUIRE(list.TryAppendRecorded(source.Boxes(), source.Pools()));
    list.PopClip();
    REQUIRE(list.Boxes().Size() == 2 && list.Glass().Size() == 2);
    CHECK(list.Boxes()[1].glassIndex == 1 && list.Boxes()[1].hasClip);
    CHECK(list.Glass()[1].style == moved.style && list.Glass()[1].space == GlassGeometry(100));
    CHECK(list.TryAppendRecorded(source.Boxes()).Error() == ErrorCode::InvalidArgument);
}

// 캐시: 유리 값이 바뀌면 다시 조립해 topology를 새로 만든다(정점만 갱신하지 않는다 — 값이 명령
// 쪽에 있다).
TEST(UiFramework_GlassCacheRebuildsTopology) {
    SystemAllocator allocator;
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto glass = SharedPtr<GlassTestElement>::TryMake(allocator, allocator);
    REQUIRE(root && glass && root.Value()->TryAddChild(glass.Value()));
    Application application(allocator);
    application.SetRoot(root.Value());
    const Geometry viewport = Geometry::Root({80, 40}, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(batch.Glass().Size() == 1);
    const uint64 topology = batch.TopologyRevision();
    const LinearColor tint{0, 1, 0, 0.4f};
    glass.Value()->SetTint(tint);
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    REQUIRE(batch.Update(*frame.Value()));
    CHECK(batch.TopologyRevision() > topology);
    REQUIRE(batch.Glass().Size() == 1);
    CHECK(batch.Glass()[0].style.tint == tint);
}

// 같은 그룹 멤버는 첫 멤버 자리의 명령 하나로 합친다(43.7절 3): 사이에 그린 글자는 합친 유리 위에
// 그대로 남고, 다른 그룹·혼자인 유리는 따로다. 모양마다 기록 불투명도를 곱하고, 정점은 넓힌 영역
// (k / 4)을 그룹 공간 변환으로 옮긴다.
TEST(UiFramework_GlassGroupMergesInBatch) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Box2<float> left({10, 10}, {60, 40});
    const Box2<float> right({70, 10}, {120, 40});
    REQUIRE(AddMember(list, 7, left));
    const PaintBox label{Geometry::Root({20, 10}, {}), {1, 1, 1, 1}, 0};
    REQUIRE(list.TryAddBox(label));
    GlassPaint faded = GroupMember(7, right);
    faded.shape.opacity = 0.5f;
    REQUIRE(list.TryAddGlass(MemberGeometry(right), faded, 0));
    REQUIRE(list.TryAddGlass(GlassGeometry(), RoundGlass(), 0));
    REQUIRE(AddMember(list, 8, left));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawCommand> commands = batch.Commands();
    REQUIRE(commands.Size() == 4);
    CHECK(commands[0].operation == PaintOperation::Glass);
    CHECK(commands[1].operation == PaintOperation::Draw);
    CHECK(commands[2].operation == PaintOperation::Glass &&
          commands[3].operation == PaintOperation::Glass);
    REQUIRE(batch.Glass().Size() == 3);
    const GlassDraw& merged = batch.Glass()[commands[0].glassIndex];
    REQUIRE(merged.shapeCount == 2);
    CHECK(merged.shapes[0].rect == left && merged.shapes[1].rect == right);
    CHECK(merged.shapes[0].opacity == 1 && merged.shapes[1].opacity == 0.5f);
    CHECK(batch.Glass()[commands[2].glassIndex].shapeCount == 1);
    CHECK(batch.Glass()[commands[3].glassIndex].shapeCount == 1);

    // 합친 영역은 합집합 (10, 10)–(120, 40)을 16 / 4 = 4 넓힌 (6, 6)–(124, 44)이고, 정점은 AA 여유
    // 1을 더해 창으로 (5, 7)만큼 옮긴다. 색 칸은 그룹 공간 위치와 영역 크기다.
    const Span<const DrawVertex> vertices = batch.Vertices();
    const uint32 first = batch.Indices()[commands[0].firstIndex];
    CHECK(vertices[first].position == Vec2(10, 12));
    CHECK(vertices[first].color == LinearColor(5, 5, 118, 38));
    CHECK(vertices[first + 2].position == Vec2(130, 52));
    CHECK(vertices[first + 2].color == LinearColor(125, 45, 118, 38));
}

// clip이나 스타일이 다른 멤버는 같은 키여도 합치지 않는다.
TEST(UiFramework_GlassGroupSplitsByClipAndStyle) {
    SystemAllocator allocator;
    PaintList list(allocator);
    REQUIRE(AddMember(list, 3, Box2<float>({0, 0}, {40, 40})));
    REQUIRE(list.PushClip(Geometry::Root({100, 100}, {})));
    REQUIRE(AddMember(list, 3, Box2<float>({50, 0}, {90, 40})));
    list.PopClip();
    GlassPaint tinted = GroupMember(3, Box2<float>({100, 0}, {140, 40}));
    tinted.style.tint = {1, 0, 0, 0.2f};
    REQUIRE(list.TryAddGlass(MemberGeometry(tinted.shape.rect), tinted, 0));
    REQUIRE(AddMember(list, 3, Box2<float>({150, 0}, {190, 40})));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 3);
    CHECK(batch.Commands()[1].hasClip);
    REQUIRE(batch.Glass().Size() == 3);
    CHECK(batch.Glass()[0].shapeCount == 2);
    CHECK(batch.Glass()[1].shapeCount == 1 && batch.Glass()[2].shapeCount == 1);
    CHECK(batch.Glass()[2].style.tint == tinted.style.tint);
}

// 한 명령은 모양 8개까지다. 넘으면 새 명령을 그 멤버 자리에 시작하고 누계를 올린다.
TEST(UiFramework_GlassGroupOverflowSplits) {
    SystemAllocator allocator;
    PaintList list(allocator);
    constexpr usize Members = MaxGlassGroupShapes + 2;
    for (usize i = 0; i < Members; ++i) {
        const float x = static_cast<float>(i) * 20;
        REQUIRE(AddMember(list, 5, Box2<float>({x, 0}, {x + 16, 16})));
    }

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 2);
    REQUIRE(batch.Glass().Size() == 2);
    CHECK(batch.Glass()[0].shapeCount == MaxGlassGroupShapes);
    CHECK(batch.Glass()[1].shapeCount == 2);
    CHECK(batch.Glass()[1].shapes[0].rect.min.x == 160);
    CHECK(batch.GlassGroupOverflows() == 1);
}

// 멤버의 사각형·공간이 유효하지 않거나 모양 불투명도가 범위 밖이면 거부한다.
TEST(UiFramework_GlassGroupRejectsInvalidMember) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Box2<float> rect({0, 0}, {20, 20});
    GlassPaint bad = GroupMember(1, Box2<float>({20, 0}, {10, 20}));
    CHECK(list.TryAddGlass(MemberGeometry(rect), bad, 0).Error() == ErrorCode::InvalidArgument);
    bad = GroupMember(1, rect);
    bad.space.render.tx = platform::PlatformMath::QuietNaN<float>();
    CHECK(list.TryAddGlass(MemberGeometry(rect), bad, 0).Error() == ErrorCode::InvalidArgument);
    bad = GroupMember(1, rect);
    bad.shape.opacity = 2;
    CHECK(list.TryAddGlass(MemberGeometry(rect), bad, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(list.Boxes().IsEmpty() && list.Glass().IsEmpty());
}

// 유리·흐림 합성 정점 사각형은 화면 1픽셀을 덮는 지역 여유 max(1, 1 / 짧은 열 길이)만큼 넓힌다
// (43.10절 4). 배율 2는 1, 배율 0.5는 2다. BlurToBuffer는 넓히지 않는다.
TEST(UiFramework_GlassAndBlurVerticesGrowByAaMargin) {
    SystemAllocator allocator;
    PaintList list(allocator);
    REQUIRE(list.TryAddGlass(Geometry::Root({80, 40}, {2, 0, 0, 2, 10, 10}), RoundGlass(), 0));
    REQUIRE(
        list.TryAddGlass(Geometry::Root({80, 40}, {0.5f, 0, 0, 0.5f, 10, 10}), RoundGlass(), 0));
    PaintBox blur{Geometry::Root({40, 20}, {0.5f, 0, 0, 0.5f, 0, 0}), {1, 1, 1, 1}, 0};
    blur.operation = PaintOperation::BlurBackdrop;
    blur.blurStrength = 4;
    REQUIRE(list.TryAddBox(blur));
    PaintBox buffered = blur;
    buffered.operation = PaintOperation::BlurToBuffer;
    buffered.resource = SlotHandle(0, 1);
    REQUIRE(list.TryAddBox(buffered));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    const Span<const DrawVertex> vertices = batch.Vertices();
    REQUIRE(vertices.Size() == 16);
    CHECK(vertices[0].color == LinearColor(-1, -1, 80, 40));
    CHECK(vertices[0].position == Vec2(8, 8));
    CHECK(vertices[4].color == LinearColor(-2, -2, 80, 40));
    CHECK(vertices[4].position == Vec2(9, 9));
    CHECK(vertices[8].color == LinearColor(-2, -2, 40, 20));
    CHECK(vertices[10].position == Vec2(21, 11));
    CHECK(vertices[12].color == LinearColor(0, 0, 40, 20));
    CHECK(vertices[14].position == Vec2(20, 10));
}

} // namespace rocks::ui
