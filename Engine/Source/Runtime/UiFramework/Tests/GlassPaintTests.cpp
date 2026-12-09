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
    glass.cornerRadius = GlassRadius;
    return glass;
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
    CHECK(invalid([](GlassStyle& s) noexcept { s.tint.a = 1.5f; }));
    CHECK(invalid([nan](GlassStyle& s) noexcept { s.tint.r = nan; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.cornerSmoothing = 1.2f; }));
    CHECK(invalid([nan](GlassStyle& s) noexcept { s.lightAngle = nan; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.rimIntensity = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.rimBackIntensity = -1; }));
    CHECK(invalid([](GlassStyle& s) noexcept { s.rimWidth = -1; }));
    GlassStyle edges;
    edges.refractiveIndex = MaxGlassRefractiveIndex;
    edges.dispersion = MaxGlassDispersion;
    edges.cornerSmoothing = 1;
    edges.blurStrength = 0;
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
    CHECK(list.Glass()[1] == second);

    GlassPaint bad = RoundGlass();
    bad.style.refractiveIndex = 0.5f;
    CHECK(list.TryAddGlass(GlassGeometry(), bad, 0).Error() == ErrorCode::InvalidArgument);
    bad = RoundGlass();
    bad.cornerRadius.z = -1;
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
    CHECK(batch.Glass()[commands[1].glassIndex] == first);
    CHECK(batch.Glass()[1] == RoundGlass());
    // 첫 유리의 정점 넷(사각형 뒤 4..7)은 (지역 x, y, 폭, 높이)다.
    const Span<const DrawVertex> vertices = batch.Vertices();
    REQUIRE(vertices.Size() == 12);
    CHECK(vertices[4].color == LinearColor(0, 0, 80, 40));
    CHECK(vertices[6].color == LinearColor(80, 40, 80, 40));
    CHECK(vertices[6].position == Vec2(80, 44));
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
    CHECK(list.Glass()[1] == moved);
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

} // namespace rocks::ui
