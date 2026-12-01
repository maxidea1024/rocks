#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// 선·삼각형 기록 시험이다(Docs/Design/UiToolkit 30.6절 UW4h1a): 기록 검사(점 수·비유한·점별 색·
// 한도), 정점 수 기준값(UE FLineBuilder — ElementBatcher.cpp 2185–2240 NumElements를 손으로 센
// 값), 캡 uv, 마이터·나눔(꺾임 0.785 경계·되풀이 점), 비AA 사각형, 점선 나눔, 변환 배율 두께,
// InsideFilterU·명령 키, 같은 layer 순서, 삼각형, 점 풀 옮기기(clip·불투명도), 캐시 다시 조립.

namespace rocks::ui {

namespace {

// 기준값(UE NumStartCap 4·6, NumEndCap 4·12, 마이터 2·6)이다.
constexpr usize StraightLineVertices = 8;
constexpr usize StraightLineIndices = 18;
constexpr usize MiterLineVertices = 10;
constexpr usize MiterLineIndices = 24;
constexpr usize SplitLineVertices = 16;
constexpr usize SplitLineIndices = 36;
// 점선 회귀 시험의 정점 수 상한이다(멈추지 않으면 조각이 끝없이 는다).
constexpr usize LineDashVertexCeiling = 1000;

Geometry LineGeometry(float scale = 1) noexcept {
    return Geometry::Root({100, 100}, {scale, 0, 0, scale, 0, 0});
}

struct LineBench {
    SystemAllocator allocator;
    PaintList list{allocator};
    DrawBatch batch{allocator};

    bool Add(Span<const Vec2> points, const LineStyle& style, int32 layer = 0,
             float scale = 1) noexcept {
        return static_cast<bool>(list.TryAddLines(LineGeometry(scale), points, style, layer));
    }

    bool Build() noexcept {
        return static_cast<bool>(batch.Build(list));
    }
};

// 선을 그리는 요소다(색을 바꾸면 다시 그린다).
class LineTestElement final : public Element {
    ROCKS_UI_ELEMENT(LineTestElement, Element)

public:
    explicit LineTestElement(Allocator& allocator) noexcept : Element(allocator) {
    }

    void SetLineColor(LinearColor color) noexcept {
        color_ = color;
        InvalidatePaint();
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        const Vec2 points[] = {{0, 10}, {20, 10}, {40, 30}};
        return list.TryAddLines(GetGeometry(), points, {.color = color_, .thickness = 2}, layer);
    }

private:
    LinearColor color_{1, 0, 0, 1};
};

} // namespace

// 기록 검사: 점 둘 미만은 기록하지 않고, 비유한·점별 색 수·음수 두께·한도는 거부한다.
TEST(UiFramework_PaintLinesValidate) {
    LineBench bench;
    const Vec2 one[] = {{1, 1}};
    REQUIRE(bench.Add(one, {}));
    CHECK(bench.list.Boxes().IsEmpty());
    const Vec2 nan[] = {{0, 0}, {platform::PlatformMath::QuietNaN<float>(), 0}};
    CHECK(bench.list.TryAddLines(LineGeometry(), nan, {}, 0).Error() == ErrorCode::InvalidArgument);
    const Vec2 two[] = {{0, 0}, {10, 0}};
    const LinearColor oneColor[] = {{1, 0, 0, 1}};
    CHECK(bench.list.TryAddLines(LineGeometry(), two, {.pointColors = oneColor}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.list.TryAddLines(LineGeometry(), two, {.thickness = -1}, 0).Error() ==
          ErrorCode::InvalidArgument);
    Array<Vec2> many(bench.allocator);
    REQUIRE(many.TryResize(MaxPaintLinePoints + 1));
    CHECK(bench.list.TryAddLines(LineGeometry(), many.View(), {}, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.list.Boxes().IsEmpty() && bench.list.Points().IsEmpty());
    REQUIRE(bench.Add(two, {.color = {0, 1, 0, 1}}));
    REQUIRE(bench.list.Boxes().Size() == 1);
    CHECK(bench.list.Boxes()[0].kind == PaintBoxKind::Lines &&
          bench.list.Boxes()[0].pointCount == 2);
    CHECK(bench.list.Points().Size() == 2);
    const Vec2 four[] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    CHECK(bench.list.TryAddTriangles(LineGeometry(), four, {1, 1, 1, 1}, 0).Error() ==
          ErrorCode::InvalidArgument);
}

// UE 정점 수 기준값: 곧은 선(캡 둘), 완만한 꺾임(마이터), 직각(나눔 — 76.5° 넘음), 되풀이 점(나눔).
TEST(UiFramework_PaintLinesMatchUeVertexCounts) {
    LineBench bench;
    const Vec2 straight[] = {{0, 0}, {40, 0}};
    REQUIRE(bench.Add(straight, {.thickness = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == StraightLineVertices);
    CHECK(bench.batch.Indices().Size() == StraightLineIndices);
    // 시작 캡 첫 정점의 uv는 (1, −1)이다(UE MakeStartCap).
    CHECK(bench.batch.Vertices()[0].uv == Vec2(1, -1));

    bench.list.Clear();
    const Vec2 gentle[] = {{0, 0}, {40, 0}, {80, 10}};
    REQUIRE(bench.Add(gentle, {.thickness = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == MiterLineVertices);
    CHECK(bench.batch.Indices().Size() == MiterLineIndices);

    bench.list.Clear();
    const Vec2 square[] = {{0, 0}, {40, 0}, {40, 40}};
    REQUIRE(bench.Add(square, {.thickness = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == SplitLineVertices);
    CHECK(bench.batch.Indices().Size() == SplitLineIndices);

    // 76°(반각 코사인 0.788 ≥ 0.785)는 마이터, 78°(0.777)는 나눈다.
    bench.list.Clear();
    const float c76 = math::Cos(76.0f * 3.14159265f / 180.0f) * 40;
    const float s76 = math::Sin(76.0f * 3.14159265f / 180.0f) * 40;
    const Vec2 bent76[] = {{0, 0}, {40, 0}, {40 + c76, s76}};
    REQUIRE(bench.Add(bent76, {.thickness = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == MiterLineVertices);
    bench.list.Clear();
    const float c78 = math::Cos(78.0f * 3.14159265f / 180.0f) * 40;
    const float s78 = math::Sin(78.0f * 3.14159265f / 180.0f) * 40;
    const Vec2 bent78[] = {{0, 0}, {40, 0}, {40 + c78, s78}};
    REQUIRE(bench.Add(bent78, {.thickness = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == SplitLineVertices);

    bench.list.Clear();
    const Vec2 repeated[] = {{0, 0}, {40, 0}, {40, 0}, {80, 0}};
    REQUIRE(bench.Add(repeated, {.thickness = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == StraightLineVertices * 2);
}

// 비AA는 선분마다 사각형, 점선은 대시마다 실선 조각이다.
TEST(UiFramework_PaintLinesSolidAndDashed) {
    LineBench bench;
    const Vec2 points[] = {{0, 0}, {40, 0}, {40, 40}};
    REQUIRE(bench.Add(points, {.thickness = 2, .antialias = false}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == 8 && bench.batch.Indices().Size() == 12);
    REQUIRE(bench.batch.Commands().Size() == 1);
    CHECK(!bench.batch.Commands()[0].line);

    // 길이 10, 대시 2: 켜짐 [0, 2)·[4, 6)·[8, 10) — 곧은 조각 셋.
    bench.list.Clear();
    const Vec2 line[] = {{0, 0}, {10, 0}};
    REQUIRE(bench.Add(line, {.thickness = 2, .dashLength = 2}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == StraightLineVertices * 3);
}

// 두께는 로컬 단위이고 창 px 두께는 변환 배율을 곱한다. 안티에일리어싱 선 명령은 InsideFilterU를
// 키로 가진다.
TEST(UiFramework_PaintLinesScaleAndFilter) {
    LineBench bench;
    const Vec2 line[] = {{0, 0}, {10, 0}};
    // 배율 2, 두께 2: 로컬 반두께 1 + 필터 0.5 = 1.5 → 창 3. 시작 캡 바깥은 로컬 −0.5 → 창 −1.
    REQUIRE(bench.Add(line, {.thickness = 2}, 0, 2));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices()[0].position == Vec2(-1, 3));
    REQUIRE(bench.batch.Commands().Size() == 1);
    // 창 반두께 2: (2 − 1) / (2 + 1).
    CHECK(bench.batch.Commands()[0].line);
    CHECK(math::Abs(bench.batch.Commands()[0].insideFilterU - 1.0f / 3.0f) < 1e-5f);
}

// 같은 layer 안에서 상자·선·삼각형은 기록 순서다. 삼각형은 단색 상자 명령과 묶인다.
TEST(UiFramework_PaintLinesKeepOrderAndMeshMerges) {
    LineBench bench;
    PaintBox box;
    box.geometry = Geometry::Root({10, 10}, {});
    REQUIRE(bench.list.TryAddBox(box));
    const Vec2 line[] = {{0, 0}, {10, 0}};
    REQUIRE(bench.Add(line, {.thickness = 2}));
    REQUIRE(bench.list.TryAddBox(box));
    const Vec2 triangle[] = {{0, 0}, {10, 0}, {0, 10}};
    REQUIRE(bench.list.TryAddTriangles(LineGeometry(), triangle, {1, 1, 1, 1}, 0));
    REQUIRE(bench.Build());
    const auto commands = bench.batch.Commands();
    REQUIRE(commands.Size() == 3);
    CHECK(!commands[0].line && commands[1].line && !commands[2].line);
    // 마지막 명령은 상자(6)와 삼각형(3) index다.
    CHECK(commands[2].indexCount == 9);
    CHECK(commands[1].firstIndex == 6);
}

// 기록을 다른 목록에 붙이면 점을 그 풀로 옮기고 clip·불투명도(tint)를 입힌다.
TEST(UiFramework_PaintLinesAppendRecordedMovesPoints) {
    LineBench bench;
    const Vec2 first[] = {{0, 0}, {5, 0}};
    REQUIRE(bench.Add(first, {}));
    PaintList source(bench.allocator);
    const Vec2 line[] = {{1, 1}, {9, 9}, {1, 9}};
    const LinearColor colors[] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}};
    REQUIRE(source.TryAddLines(LineGeometry(), line, {.pointColors = colors}, 0));
    REQUIRE(bench.list.PushClip(Geometry::Root({50, 50}, {})));
    REQUIRE(bench.list.TryAppendRecorded(source.Boxes(), source.Points()));
    bench.list.PopClip();
    REQUIRE(bench.list.Boxes().Size() == 2);
    const PaintBox& moved = bench.list.Boxes()[1];
    CHECK(moved.pointOffset == 2 && moved.pointCount == 3 && moved.hasClip);
    CHECK(bench.list.Points()[3].color == colors[1]);
    CHECK(bench.list.TryAppendRecorded(source.Boxes()).Error() == ErrorCode::InvalidArgument);
}

// 캐시: 선 색이 바뀌면 다시 조립해 topology를 새로 만든다(정점만 갱신하지 않는다).
TEST(UiFramework_PaintLinesCacheRebuildsTopology) {
    SystemAllocator allocator;
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto line = SharedPtr<LineTestElement>::TryMake(allocator, allocator);
    REQUIRE(root && line && root.Value()->TryAddChild(line.Value()));
    Application application(allocator);
    application.SetRoot(root.Value());
    const Geometry viewport = Geometry::Root({80, 40}, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    const uint64 topology = batch.TopologyRevision();
    const usize vertices = batch.Vertices().Size();
    line.Value()->SetLineColor({0, 0, 1, 1});
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    REQUIRE(batch.Update(*frame.Value()));
    CHECK(batch.TopologyRevision() > topology && batch.Vertices().Size() == vertices);
    CHECK(batch.Vertices()[vertices - 1].color.b == 1);
}

// 점선 대시 길이가 2진 소수로 떨어지지 않아도(1.7·2.2·3.3) 걷기가 끝나고 켜짐 조각 수가 맞다(float
// 걸음이 경계 아래에서 멈추던 결함의 회귀 시험).
TEST(UiFramework_PaintLinesDashNonBinaryLength) {
    LineBench bench;
    // 길이 10, 대시 3.3: 켜짐 [0, 3.3)·[6.6, 9.9) — 곧은 조각 둘.
    const Vec2 line[] = {{0, 0}, {10, 0}};
    REQUIRE(bench.Add(line, {.thickness = 2, .dashLength = 3.3f}));
    REQUIRE(bench.Build());
    CHECK(bench.batch.Vertices().Size() == StraightLineVertices * 2);
    const float lengths[] = {1.7f, 2.2f, 3.3f};
    const Vec2 bent[] = {{0, 0}, {10.3f, 0}, {10.3f, 7.7f}, {0.1f, 7.7f}};
    for (float dash : lengths) {
        bench.list.Clear();
        REQUIRE(bench.Add(bent, {.thickness = 2, .dashLength = dash, .dashOffset = 0.35f}));
        REQUIRE(bench.Build());
        CHECK(!bench.batch.Vertices().IsEmpty());
        CHECK(bench.batch.Vertices().Size() < LineDashVertexCeiling);
    }
}

// 회전·비균등 변환: 창 px 두께는 √|det| 배율이다 — 회전 90°·배율 2는 반두께 2(InsideFilterU 1/3),
// 배율 (2, 0.5)는 반두께 1(0)이다. 회전된 선은 세로로 놓인다.
TEST(UiFramework_PaintLinesRotatedAndNonUniformThickness) {
    LineBench bench;
    const Vec2 line[] = {{0, 0}, {10, 0}};
    REQUIRE(bench.list.TryAddLines(Geometry::Root({100, 100}, {0, 2, -2, 0, 50, 50}), line,
                                   {.thickness = 2}, 0));
    REQUIRE(bench.Build());
    REQUIRE(bench.batch.Commands().Size() == 1);
    CHECK(math::Abs(bench.batch.Commands()[0].insideFilterU - 1.0f / 3.0f) < 1e-5f);
    float minY = 1e9f;
    float maxY = -1e9f;
    for (const DrawVertex& vertex : bench.batch.Vertices()) {
        CHECK(math::Abs(vertex.position.x - 50) <= 3.0f + 1e-4f);
        minY = math::Min(minY, vertex.position.y);
        maxY = math::Max(maxY, vertex.position.y);
    }

    // 로컬 [−0.5, 9.5] → 창 20: 시작 캡은 바깥 0.5, 끝 캡 바깥 점은 UE MakeEndCap처럼 끝 +
    // (안쪽 0.5 − 캡 1)이다(ElementBatcher.cpp 2441–2451 — UE와 같게 둔다).
    CHECK(math::Abs((maxY - minY) - 20) < 1e-3f);
    bench.list.Clear();
    REQUIRE(bench.list.TryAddLines(Geometry::Root({100, 100}, {2, 0, 0, 0.5f, 0, 0}), line,
                                   {.thickness = 2}, 0));
    REQUIRE(bench.Build());
    REQUIRE(bench.batch.Commands().Size() == 1);
    CHECK(math::Abs(bench.batch.Commands()[0].insideFilterU) < 1e-6f);
}

// 불투명도와 비활성 효과는 선 정점 알파에 곱한다(상자와 같은 규칙).
TEST(UiFramework_PaintLinesOpacityAndDisabledAlpha) {
    SystemAllocator allocator;
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto line = SharedPtr<LineTestElement>::TryMake(allocator, allocator);
    REQUIRE(root && line && root.Value()->TryAddChild(line.Value()));
    REQUIRE(root.Value()->SetRenderOpacity(0.5f));
    line.Value()->SetEnabled(false);
    Application application(allocator);
    application.SetRoot(root.Value());
    auto frame = application.UpdatePaintCache(Geometry::Root({80, 40}, {}), 1);
    REQUIRE(frame);
    DrawBatch batch(allocator);
    REQUIRE(batch.Update(*frame.Value()));
    REQUIRE(!batch.Vertices().IsEmpty());
    const float alpha = batch.Vertices()[batch.Vertices().Size() - 1].color.a;
    CHECK(math::Abs(alpha - 0.5f * DisabledEffectOpacity) < 1e-5f);
}

} // namespace rocks::ui
