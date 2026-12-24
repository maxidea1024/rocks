#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/DebugTextLayer.h>

// 디버그 글자 Element 시험이다(Docs/Design/EngineRuntime 45.8절). 화면은 200×100 픽셀이고, 깊이
// ViewDepth에서 월드 1 cm가 1 픽셀이 되는 투영을 쓴다. 그래서 (x, y, ViewDepth)는 화면의
// (100 + x, 50 − y) 픽셀이다.

namespace rocks::ui::debug_text_layer_tests {

namespace {

constexpr float ViewWidth = 200.0f;
constexpr float ViewHeight = 100.0f;
constexpr double ViewDepth = 100.0;
constexpr float LineSpacing = 4.0f;
constexpr uint32 GlyphResource = 7;
constexpr float NormalLineHeight = NormalFontSize + LineSpacing;

// byte마다 글꼴 크기의 절반 폭인 시험 글꼴이다. 부른 수를 세고, 정한 글에서 실패한다.
class LayerShaper final : public TextShaper {
public:
    explicit LayerShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& words, float size) noexcept override {
        ++calls;
        TextPersistentView view;
        if (auto got = words.TryGetPersistentForm(view); !got) {
            return got;
        }

        if (view.source == refused) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const float advance = size * 0.5f;
        Array<text::TextCluster> clusters(allocator_);
        Array<LabelGlyph> glyphs(allocator_);
        for (usize index = 0; index < view.source.ByteCount(); ++index) {
            if (auto added = clusters.TryPushBack({.byteEnd = index + 1, .advance = advance});
                !added) {
                return Result<void>::Failure(added.Error());
            }

            const LabelGlyph glyph{index, {{}, {advance, size}, {GlyphResource, 1}, {{}, {1, 1}}}};
            if (auto added = glyphs.TryPushBack(glyph); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return label.SetShapedText(view.source, clusters.View(), glyphs.View(), size + LineSpacing,
                                   false);
    }

    uint64 ShapingGeneration() const noexcept override {
        return generation;
    }

    uint32 calls = 0;
    uint64 generation = 0;
    StringView refused = "refused";

private:
    Allocator& allocator_;
};

Vec3d At(double x, double y) noexcept {
    return Vec3d(x, y, ViewDepth);
}

DebugTextView LayerView() noexcept {
    DebugTextView view;
    view.viewProjection = Mat4d::Zero();
    view.viewProjection.At(0, 0) = 1.0;
    view.viewProjection.At(1, 1) = static_cast<double>(ViewWidth) / ViewHeight;
    view.viewProjection.At(2, 3) = 1.0;
    view.viewProjection.At(3, 2) = 1.0;
    view.rectSize = Vec2(ViewWidth, ViewHeight);
    return view;
}

// 글자 목록과 그것을 그리는 Element다. 목록과 레이블은 서로 다른 allocator를 쓴다.
struct LayerBench {
    explicit LayerBench(Allocator& layerAllocator) noexcept
        : texts(system), batch(system), layer(layerAllocator) {
        auto made = SharedPtr<LayerShaper>::TryMake(system, system);
        if (made) {
            shaper = made.Value();
            layer.SetTextShaper(shaper);
        }
    }

    LayerBench() noexcept : LayerBench(DefaultAllocator()) {
    }

    static Allocator& DefaultAllocator() noexcept {
        static SystemAllocator allocator;
        return allocator;
    }

    DebugTextEntry& Add(const Vec3d& location, StringView text) noexcept {
        DebugTextEntry entry(system);
        entry.id = ++lastId;
        entry.location = location;
        entry.color = Color::White();
        CHECK(entry.text.TryAssign(text));
        CHECK(texts.TryPushBack(Move(entry)));
        return texts[texts.Size() - 1];
    }

    Result<void> Show() noexcept {
        return layer.Show(view, texts.View(), batch);
    }

    // 보이는 글을 차례대로 견준다.
    bool Shows(std::initializer_list<const char*> expected) const noexcept {
        if (layer.Items().Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const char* text : expected) {
            if (layer.Items()[index++].label->GetText() != StringView(text)) {
                return false;
            }
        }

        return true;
    }

    Vec2 PositionOf(usize index) const noexcept {
        return layer.Items()[index].position;
    }

    SystemAllocator system;
    SharedPtr<LayerShaper> shaper;
    Array<DebugTextEntry> texts;
    DebugTextBatch batch;
    DebugTextView view = LayerView();
    DebugTextLayer layer;
    uint64 lastId = 0;
};

} // namespace

// 투영한 자리가 왼쪽 위이고 픽셀로 올림한다. 색은 sRGB에서 선형으로 바꾼다.
TEST(DebugTextLayer_PlacesTextAtTheProjectedPixel) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "center");
    bench.Add(At(20.25, -10.25), "up").color = Color(255, 128, 0, 64);
    bench.Add(At(-100.0, 50.0), "corner");
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows({"center", "up", "corner"}));
    CHECK(bench.PositionOf(0) == Vec2(100.0f, 50.0f));
    CHECK(bench.PositionOf(1) == Vec2(121.0f, 61.0f));
    CHECK(bench.PositionOf(2) == Vec2(0.0f, 0.0f));
    CHECK(bench.layer.Items()[1].color == LinearColor::FromSRGB(Color(255, 128, 0, 64)));
    CHECK(bench.layer.Items()[0].label->GetColor() == ColorRef::Specified({1, 1, 1, 1}));
}

// 카메라 뒤와 화면 밖의 글자는 셰이핑하지 않는다. 왼쪽이나 위로 조금 벗어난 글자는 남는다.
TEST(DebugTextLayer_SkipsTextOutsideTheScreen) {
    constexpr double Far = 100000.0;
    LayerBench bench;
    bench.Add(Vec3d(0.0, 0.0, -ViewDepth), "behind");
    bench.Add(Vec3d(0.0, 0.0, 0.0), "eye");
    bench.Add(At(100.0, 0.0), "right edge");
    bench.Add(At(0.0, -50.0), "bottom edge");
    bench.Add(At(-Far, 0.0), "far left");
    bench.Add(At(0.0, Far), "far up");
    bench.Add(At(Far, 0.0), "far right");
    bench.Add(At(0.0, -Far), "far down");
    REQUIRE(bench.Show());
    CHECK(bench.layer.Items().IsEmpty() && bench.shaper->calls == 0);

    bench.texts.Clear();
    bench.Add(At(-110.0, 0.0), "left");
    bench.Add(At(0.0, 55.0), "top");
    bench.Add(At(99.0, 0.0), "inside right");
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows({"left", "top", "inside right"}));
    CHECK(bench.PositionOf(0) == Vec2(-10.0f, 50.0f));
    CHECK(bench.PositionOf(1) == Vec2(100.0f, -5.0f));
}

// 화면 자리와 UI 배율은 자리만 바꾼다. 글자의 픽셀 크기는 글자 배율만 바꾼다.
TEST(DebugTextLayer_ScalesInPixels) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "ab");
    bench.batch.AddLine("line");
    bench.view.rectMin = Vec2(40.0f, 20.0f);
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows({"ab", "line"}));
    CHECK(bench.PositionOf(0) == Vec2(140.0f, 70.0f));
    CHECK(bench.PositionOf(1) == Vec2(50.0f, 90.0f));
    CHECK(bench.layer.Items()[0].label->LineHeight() == NormalLineHeight);

    // UI 배율 2에서는 좌표가 반이다. 화면에서는 같은 픽셀이라 다시 셰이핑하지 않는다.
    const uint32 calls = bench.shaper->calls;
    bench.view.uiScale = 2.0f;
    REQUIRE(bench.Show());
    CHECK(bench.PositionOf(0) == Vec2(70.0f, 35.0f));
    CHECK(bench.PositionOf(1) == Vec2(25.0f, 45.0f));
    CHECK(bench.layer.Items()[0].label->LineHeight() == NormalLineHeight);
    CHECK(bench.shaper->calls == calls);

    // 창 배율 2까지 거치면 글리프가 배율 1일 때와 같은 창 픽셀에 같은 크기로 놓인다.
    REQUIRE(bench.layer.Arrange(Geometry::Root(Vec2(ViewWidth, ViewHeight), {2, 0, 0, 2, 0, 0})));
    PaintList list(bench.system);
    REQUIRE(bench.layer.OnPaint(list, 0));
    REQUIRE(!list.Boxes().IsEmpty());
    const PaintBox& first = list.Boxes()[0];
    CHECK(first.geometry.render.Apply(Vec2{}) == Vec2(140.0f, 70.0f));
    CHECK(first.geometry.render.Apply(first.geometry.size) ==
          Vec2(140.0f + NormalFontSize * 0.5f, 70.0f + NormalFontSize));

    // 글자 배율은 글자와 줄의 자리를 키우고 월드 자리는 그대로 둔다.
    bench.view.uiScale = 1.0f;
    bench.view.textScale = 0.5f;
    REQUIRE(bench.Show());
    CHECK(bench.PositionOf(0) == Vec2(140.0f, 70.0f));
    CHECK(bench.PositionOf(1) == Vec2(45.0f, 55.0f));
    CHECK(bench.layer.Items()[0].label->LineHeight() == NormalFontSize * 0.5f + LineSpacing);
}

// 글자마다의 배율과 그림자다. 그림자가 있으면 글리프를 1 픽셀 옆에 한 번 더 그린다.
TEST(DebugTextLayer_DrawsShadowAndScale) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "a").fontScale = 2.0f;
    bench.Add(At(0.0, 20.0), "b").drawShadow = true;
    REQUIRE(bench.Show());
    CHECK(bench.layer.Items()[0].label->LineHeight() == NormalFontSize * 2.0f + LineSpacing);
    REQUIRE(bench.layer.Arrange(Geometry::Root(Vec2(ViewWidth, ViewHeight), {})));

    PaintList list(bench.system);
    REQUIRE(bench.layer.OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 3);
    const auto placed = [&list](usize index) noexcept {
        return list.Boxes()[index].geometry.render.Apply(Vec2{});
    };
    CHECK(placed(0) == Vec2(100.0f, 50.0f));
    CHECK(placed(1) == Vec2(101.0f, 31.0f) && placed(2) == Vec2(100.0f, 30.0f));
    CHECK(list.Boxes()[1].color == LinearColor(0.0f, 0.0f, 0.0f, 1.0f));
    CHECK(list.Boxes()[2].color == LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
}

// 매 프레임 다시 넣어 번호가 바뀌고 차례가 뒤섞여도 같은 글은 다시 셰이핑하지 않는다.
TEST(DebugTextLayer_ReusesLabelsForTheSameText) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "one");
    bench.Add(At(1.0, 0.0), "two");
    bench.Add(At(2.0, 0.0), "same");
    bench.Add(At(3.0, 0.0), "same");
    REQUIRE(bench.Show());
    CHECK(bench.shaper->calls == 4 && bench.layer.LabelCount() == 4);

    bench.texts.Clear();
    bench.Add(At(4.0, 0.0), "same");
    bench.Add(At(5.0, 0.0), "two");
    bench.Add(At(6.0, 0.0), "same");
    bench.Add(At(7.0, 0.0), "one");
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows({"same", "two", "same", "one"}));
    CHECK(bench.shaper->calls == 4 && bench.layer.LabelCount() == 4);
    CHECK(bench.layer.Items()[0].label != bench.layer.Items()[2].label);
    CHECK(bench.PositionOf(0) == Vec2(104.0f, 50.0f) && bench.PositionOf(3) == Vec2(107.0f, 50.0f));

    // 크기나 그림자가 다르면 같은 글도 다른 레이블이다. 앞의 짝은 그대로 쓴다.
    bench.Add(At(8.0, 0.0), "one").fontScale = 2.0f;
    bench.Add(At(9.0, 0.0), "one").drawShadow = true;
    REQUIRE(bench.Show());
    CHECK(bench.shaper->calls == 6 && bench.layer.LabelCount() == 6);
    REQUIRE(bench.Show());
    CHECK(bench.shaper->calls == 6);

    // 바뀐 글은 남는 레이블에 넣는다.
    bench.texts.Clear();
    bench.Add(At(0.0, 0.0), "new");
    REQUIRE(bench.Show());
    CHECK(bench.shaper->calls == 7 && bench.layer.LabelCount() == 6);
    CHECK(bench.Shows({"new"}));
}

// 쓰지 않는 레이블은 정한 수까지만 남는다.
TEST(DebugTextLayer_DropsSpareLabels) {
    constexpr usize Many = DebugTextLayer::SpareLabels + 10;
    LayerBench bench;
    for (usize index = 0; index < Many; ++index) {
        bench.Add(At(0.0, 0.0), "same");
    }

    REQUIRE(bench.Show());
    CHECK(bench.layer.LabelCount() == Many && bench.layer.Items().Size() == Many);
    bench.texts.Clear();
    bench.Add(At(0.0, 0.0), "same");
    REQUIRE(bench.Show());
    CHECK(bench.layer.LabelCount() == DebugTextLayer::SpareLabels + 1);
    CHECK(bench.Shows({"same"}) && bench.shaper->calls == Many);
    bench.layer.Clear();
    CHECK(bench.layer.LabelCount() == DebugTextLayer::SpareLabels);
}

// 배치를 끝낸 뒤 자리나 차례가 바뀌면 다음 배치에서 새 자리에 놓인다. 화면 자리로 자른다.
TEST(DebugTextLayer_RearrangesMovedText) {
    const Geometry root = Geometry::Root(Vec2(ViewWidth, ViewHeight), {});
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "a");
    bench.Add(At(0.0, 20.0), "b");
    const auto paintedAt = [&bench, &root](usize index) noexcept {
        PaintList list(bench.system);
        const bool painted = bench.layer.ArrangeIfNeeded(root) && bench.layer.OnPaint(list, 0);
        return painted && list.Boxes().Size() == 2
                   ? list.Boxes()[index].geometry.render.Apply(Vec2{})
                   : Vec2(-1.0f, -1.0f);
    };
    REQUIRE(bench.Show());
    CHECK(paintedAt(0) == Vec2(100.0f, 50.0f) && paintedAt(1) == Vec2(100.0f, 30.0f));
    bench.texts[0].location = At(30.0, 0.0);
    REQUIRE(bench.Show());
    CHECK(paintedAt(0) == Vec2(130.0f, 50.0f) && paintedAt(1) == Vec2(100.0f, 30.0f));
    REQUIRE(bench.texts[0].text.TryAssign("b"));
    REQUIRE(bench.texts[1].text.TryAssign("a"));
    REQUIRE(bench.Show());
    CHECK(paintedAt(0) == Vec2(130.0f, 50.0f) && paintedAt(1) == Vec2(100.0f, 30.0f));

    // 화면이 Element의 왼쪽 반이면 그 자리로 자른다.
    bench.view.rectSize.x = ViewWidth * 0.5f;
    REQUIRE(bench.Show());
    REQUIRE(bench.layer.ArrangeIfNeeded(root));
    PaintList list(bench.system);
    REQUIRE(bench.layer.OnPaint(list, 0));
    REQUIRE(!list.ClipZones().IsEmpty());
}

// 그대로인 화면은 다시 그리지 않는다. 자리, 색, 글, 글꼴 언어 가운데 하나만 바뀌어도 다시 그린다.
TEST(DebugTextLayer_RepaintsOnlyWhenChanged) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "a");
    bench.Add(At(0.0, 0.0), "a");
    REQUIRE(bench.Show());
    uint64 painted = bench.layer.SubtreePaintRevision();
    const auto repainted = [&bench, &painted]() noexcept {
        const uint64 now = bench.layer.SubtreePaintRevision();
        const bool changed = now != painted;
        painted = now;
        return changed;
    };
    REQUIRE(bench.Show());
    CHECK(!repainted());
    bench.texts[1].location = At(1.0, 0.0);
    REQUIRE(bench.Show());
    CHECK(repainted());
    bench.texts[1].color = Color::Red();
    REQUIRE(bench.Show());
    CHECK(repainted());
    REQUIRE(bench.texts[1].text.TryAssign("b"));
    REQUIRE(bench.Show());
    CHECK(repainted());

    const uint32 calls = bench.shaper->calls;
    ++bench.shaper->generation;
    REQUIRE(bench.Show());
    CHECK(repainted() && bench.shaper->calls == calls + 2);
    REQUIRE(bench.Show());
    CHECK(!repainted() && bench.shaper->calls == calls + 2);

    bench.layer.Clear();
    CHECK(repainted() && bench.layer.Items().IsEmpty());
    bench.layer.Clear();
    CHECK(!repainted());
}

// 줄은 왼쪽 위에서 아래로 쌓인다. 빈 줄은 한 줄을 띄우고, 화면 아래를 넘은 줄은 빠진다.
TEST(DebugTextLayer_StacksLines) {
    LayerBench bench;
    bench.view.rectSize.y = 200.0f;
    bench.batch.AddLine("first", Color::Red());
    bench.batch.AddLine("");
    bench.batch.AddLine("third");
    REQUIRE(bench.Show());
    REQUIRE(bench.Shows({"first", "third"}));
    CHECK(bench.PositionOf(0) == Vec2(10.0f, 70.0f));
    CHECK(bench.PositionOf(1) == Vec2(10.0f, 70.0f + NormalLineHeight * 2.0f));
    CHECK(bench.layer.Items()[0].color == LinearColor::FromSRGB(Color::Red()));
    // 빈 줄의 높이는 한 번만 잰다.
    const uint32 calls = bench.shaper->calls;
    REQUIRE(bench.Show());
    CHECK(bench.shaper->calls == calls);

    // 70에서 시작해 14씩이면 200 안에서 시작하는 줄은 열이다.
    constexpr usize Fitting = 10;
    bench.batch.Clear();
    for (usize index = 0; index < DebugTextBatchMaxItems; ++index) {
        bench.batch.AddLine("row");
    }

    REQUIRE(bench.Show());
    CHECK(bench.layer.Items().Size() == Fitting);
    CHECK(bench.PositionOf(Fitting - 1).y < bench.view.rectSize.y);
    CHECK(bench.layer.LabelCount() <= Fitting + DebugTextLayer::SpareLabels);
}

// 화면을 넘치는 여러 줄짜리 줄도 그대로면 다시 셰이핑하지도 그리지도 않는다.
TEST(DebugTextLayer_OverflowingLinesSettle) {
    LayerBench bench;
    bench.view.rectSize.y = 2160.0f;
    for (usize index = 0; index < DebugTextBatchMaxItems; ++index) {
        bench.batch.AddLine("two\nrows");
    }

    REQUIRE(bench.Show());
    const uint32 calls = bench.shaper->calls;
    const uint64 painted = bench.layer.SubtreePaintRevision();
    const usize shown = bench.layer.Items().Size();
    REQUIRE(bench.Show());
    CHECK(bench.shaper->calls == calls && bench.layer.SubtreePaintRevision() == painted);
    // 미리 센 줄만 셰이핑한다(줄 높이를 재는 한 번 포함).
    CHECK(shown > 0 && calls == shown + 1);
}

// 월드 글자는 목록, 공급자 순이고 줄이 맨 뒤다. 공급자 목록을 비워도 이미 옮긴 글은 남는다.
TEST(DebugTextLayer_CopiesTheBatch) {
    LayerBench bench;
    bench.batch.AddLine("line");
    bench.batch.AddLabel(At(5.0, 0.0), "label", Color::Green());
    bench.Add(At(0.0, 0.0), "entry");
    REQUIRE(bench.Show());
    bench.batch.Clear();
    bench.batch.AddLabel(At(0.0, 0.0), "another screen");
    REQUIRE(bench.Shows({"entry", "label", "line"}));
    CHECK(bench.layer.Items()[1].color == LinearColor::FromSRGB(Color::Green()));
}

// 글꼴 서비스가 없거나 시점이 잘못되면 보이던 글자를 지우고 알린다.
TEST(DebugTextLayer_RejectsMissingShaperAndBadView) {
    constexpr float Infinite = platform::PlatformMath::Infinity<float>();
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "a");
    const auto rejects = [&bench](auto&& spoil) noexcept {
        bench.view = LayerView();
        const bool before = static_cast<bool>(bench.Show()) && bench.Shows({"a"});
        spoil(bench.view);
        const auto shown = bench.Show();
        return before && !shown && shown.Error() == ErrorCode::InvalidArgument &&
               bench.layer.Items().IsEmpty();
    };
    CHECK(rejects([](DebugTextView& view) noexcept { view.rectSize.x = 0.0f; }));
    CHECK(rejects([](DebugTextView& view) noexcept { view.rectSize.y = -1.0f; }));
    CHECK(rejects([](DebugTextView& view) noexcept { view.rectMin.x = Infinite; }));
    CHECK(rejects([](DebugTextView& view) noexcept { view.uiScale = 0.0f; }));
    CHECK(rejects([](DebugTextView& view) noexcept { view.textScale = Infinite; }));
    CHECK(rejects([](DebugTextView& view) noexcept { view.viewProjection.At(0, 0) = Infinite; }));

    bench.view = LayerView();
    REQUIRE(bench.Show());
    bench.layer.SetTextShaper(bench.shaper);
    CHECK(bench.Shows({"a"}));
    bench.layer.SetTextShaper({});
    CHECK(bench.layer.Items().IsEmpty() && bench.layer.LabelCount() == 0);
    CHECK(bench.Show().Error() == ErrorCode::NotReady);
    bench.layer.SetTextShaper(bench.shaper);
    REQUIRE(bench.Show());
    CHECK(bench.Shows({"a"}));
}

// 셰이핑하지 못한 글자만 빠지고 첫 오류를 돌려준다. 다음에 성공하면 다시 보인다.
TEST(DebugTextLayer_KeepsOtherTextWhenOneFails) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "first");
    bench.Add(At(1.0, 0.0), "refused");
    bench.Add(At(2.0, 0.0), "last");
    bench.batch.AddLine("refused");
    bench.batch.AddLine("line");
    CHECK(bench.Show().Error() == ErrorCode::Unsupported);
    REQUIRE(bench.Shows({"first", "last", "line"}));
    CHECK(bench.PositionOf(2) == Vec2(10.0f, 70.0f));

    bench.shaper->refused = "";
    REQUIRE(bench.Show());
    CHECK(bench.Shows({"first", "refused", "last", "refused", "line"}));

    // 줄 높이를 재지 못하면(공백 하나를 셰이핑한다) 글꼴 크기의 픽셀 수만큼 띄운다. 앞에서 잰
    // 높이는 글꼴 세대가 바뀌면 버린다.
    bench.shaper->refused = " ";
    ++bench.shaper->generation;
    bench.texts.Clear();
    bench.batch.Clear();
    bench.batch.AddLine("");
    bench.batch.AddLine("line");
    CHECK(bench.Show().Error() == ErrorCode::Unsupported);
    REQUIRE(bench.Shows({"line"}));
    CHECK(bench.PositionOf(0) == Vec2(10.0f, 70.0f + NormalFontSize * (96.0f / 72.0f)));
    bench.shaper->refused = "";
    REQUIRE(bench.Show());
    CHECK(bench.PositionOf(0) == Vec2(10.0f, 70.0f + NormalLineHeight));

    // 지나치게 큰 글자도 그 글자만 빠진다.
    constexpr float HugeScale = 1.0e30f;
    bench.Add(At(0.0, 0.0), "huge").fontScale = HugeScale;
    CHECK(bench.Show().Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Shows({"line"}));
}

// 어느 할당이 실패해도 글자가 반만 남지 않고, 다음 Show에서 모두 보인다.
TEST(DebugTextLayer_RecoversFromAllocationFailure) {
    SystemAllocator system;
    constexpr uint64 MaxAttempts = 256;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        test::NFailAllocator failing(system);
        LayerBench bench(failing);
        bench.Add(At(0.0, 0.0), "a");
        bench.Add(At(1.0, 0.0), "b").drawShadow = true;
        bench.batch.AddLine("");
        bench.batch.AddLine("line");
        failing.FailOnAttempt(attempt);
        const auto shown = bench.Show();
        failing.DisableFailure();
        finished = static_cast<bool>(shown);
        if (!finished) {
            ++failures;
            CHECK(shown.Error() == ErrorCode::OutOfMemory);
            REQUIRE(bench.Show());
        }

        CHECK(bench.Shows({"a", "b", "line"}));
    }

    CHECK(failures > 0 && finished);
}

// 이미 보이던 글자를 바꾸다가 할당이 실패해도 마찬가지다.
TEST(DebugTextLayer_RecoversFromAllocationFailureWhileChanging) {
    SystemAllocator system;
    constexpr uint64 MaxAttempts = 256;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        test::NFailAllocator failing(system);
        LayerBench bench(failing);
        bench.Add(At(0.0, 0.0), "a");
        bench.Add(At(1.0, 0.0), "b");
        REQUIRE(bench.Show());
        bench.texts.Clear();
        bench.Add(At(2.0, 0.0), "b");
        bench.Add(At(3.0, 0.0), "changed text");
        bench.Add(At(4.0, 0.0), "added");
        bench.batch.AddLine("line");
        failing.FailOnAttempt(attempt);
        const auto shown = bench.Show();
        failing.DisableFailure();
        finished = static_cast<bool>(shown);
        if (!finished) {
            ++failures;
            CHECK(shown.Error() == ErrorCode::OutOfMemory);
            REQUIRE(bench.layer.Arrange(Geometry::Root(Vec2(ViewWidth, ViewHeight), {})));
            PaintList list(system);
            CHECK(bench.layer.OnPaint(list, 0));
            REQUIRE(bench.Show());
        }

        CHECK(bench.Shows({"b", "changed text", "added", "line"}));
    }

    CHECK(failures > 0 && finished);
}

// 입력을 받지 않고 자리를 차지하지 않는다.
TEST(DebugTextLayer_IgnoresPointers) {
    LayerBench bench;
    bench.Add(At(0.0, 0.0), "a");
    REQUIRE(bench.Show());
    REQUIRE(bench.layer.Arrange(Geometry::Root(Vec2(ViewWidth, ViewHeight), {})));
    CHECK(bench.layer.GetVisibility() == Visibility::HitTestInvisible);
    CHECK(bench.layer.HitTest(Vec2(101.0f, 51.0f)) == nullptr);
    CHECK(bench.layer.ComputeDesiredSize(1.0f) == Vec2{});
}

} // namespace rocks::ui::debug_text_layer_tests
