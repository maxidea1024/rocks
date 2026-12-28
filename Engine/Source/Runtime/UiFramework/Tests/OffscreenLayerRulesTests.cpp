#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiCore/Rendering/UiSceneExtract.h>
#include <UiCore/Rendering/ViewportSource.h>
#include <UiCore/WidgetSurface.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Effects/PostBufferUpdate.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/Overlay.h>

// OffscreenLayer가 언제 다시 그리는지의 시험이다(Docs/Design/UiToolkit 53.10.3절 — UE URetainerBox
// Render Rules): 위상·무효화 네 조합, 매 프레임 자식, 안쪽 표면 갱신 전파, 보관 끄고 켜기, 실행 중
// 규칙 변경.

namespace rocks::ui {

namespace offscreen_layer_rules_tests_file {

// 장면 pass가 싣는 빈 자료다.
struct RuleScenePacket {};

} // namespace offscreen_layer_rules_tests_file

} // namespace rocks::ui

// 장면 자료는 렌더 lane 자료와 같은 등록이 필요하다(UiSceneExtract::Post).
ROCKS_LANE_TRANSFERABLE(rocks::ui::offscreen_layer_rules_tests_file::RuleScenePacket);

namespace rocks::ui {

namespace offscreen_layer_rules_tests_file {

constexpr Vec2 RuleWindowSize{64, 32};
constexpr LinearColor RuleWhite{1, 1, 1, 1};
constexpr LinearColor RuleRed{1, 0, 0, 1};

class RuleProbe final : public Element {
    ROCKS_UI_ELEMENT(RuleProbe, Element)

public:
    explicit RuleProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    void SetColor(LinearColor color) noexcept {
        color_ = color;
        InvalidatePaint();
    }

    void SetTexture(SlotHandle texture) noexcept {
        texture_ = texture;
        InvalidatePaint();
    }

    void SetMaterial(SlotHandle material) noexcept {
        material_ = material;
        InvalidatePaint();
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        PaintBox box{GetGeometry(), color_, layer};
        box.resource = texture_;
        box.material = material_;
        return list.TryAddBox(box);
    }

private:
    SlotHandle texture_{};
    SlotHandle material_{};
    LinearColor color_ = RuleWhite;
};

// 프레임마다 다시 그리는 3D 장면이다.
class RuleScene final : public ViewportSource {
public:
    Result<void> Advance(uint64, const FrameTime&) noexcept override {
        ++advances;
        return Result<void>::Success();
    }

    LinearColor Background() const noexcept override {
        return RuleWhite;
    }

    Result<void> Extract(UiSceneExtract& extract, const ViewportTarget&) noexcept override {
        return extract.Post(RuleScenePacket{}, &RecordNothing);
    }

    static void RecordNothing(UiScenePassContext&, RuleScenePacket&) noexcept {
    }

    uint32 advances = 0;
};

// 장면을 보이는 요소다(Viewport의 표면 몫만 흉내 낸다).
class RuleViewport final : public Element, public WidgetSurface {
    ROCKS_UI_ELEMENT(RuleViewport, Element)

public:
    RuleViewport(Allocator& allocator, SharedPtr<RuleScene> scene) noexcept
        : Element(allocator), scene_(Move(scene)) {
    }

    WidgetSurface* GetWidgetSurface() noexcept override {
        return this;
    }

    WidgetSurfaceKind SurfaceKind() const noexcept override {
        return WidgetSurfaceKind::Scene;
    }

    bool WantsManagedSurface() const noexcept override {
        return true;
    }

    SlotHandle ManagedSurface() const noexcept override {
        return surface_;
    }

    void SetManagedSurface(SlotHandle texture) noexcept override {
        if (surface_ != texture) {
            surface_ = texture;
            InvalidatePaint();
        }
    }

    SharedPtr<ViewportSource> GetViewportSource() const noexcept override {
        return scene_;
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        PaintBox box{GetGeometry(), RuleWhite, layer};
        box.resource = surface_;
        return list.TryAddBox(box);
    }

private:
    SharedPtr<RuleScene> scene_;
    SlotHandle surface_{};
};

// 창 루트 아래 바깥 레이어와 내용이 있다. nested면 바깥과 내용 사이에 안쪽 레이어를 둔다.
struct RuleBench {
    explicit RuleBench(bool nested = false) noexcept
        : renderer(allocator), recorder(allocator, renderer), buffer(allocator) {
        auto rootMade = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto layerMade = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
        auto probeMade = SharedPtr<RuleProbe>::TryMake(allocator, allocator);
        if (!rootMade || !layerMade || !probeMade) {
            return;
        }

        root = rootMade.Value();
        layer = layerMade.Value();
        probe = probeMade.Value();
        if (nested) {
            auto innerMade = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
            if (!innerMade) {
                return;
            }

            inner = innerMade.Value();
            if (!inner->TryAddChild(probe) || !layer->TryAddChild(inner)) {
                return;
            }
        } else if (!layer->TryAddChild(probe)) {
            return;
        }

        ready = root->TryAddChild(layer) && root->Prepass(1) &&
                root->ArrangeIfNeeded(Geometry::Root(RuleWindowSize, {}));
    }

    // 프레임 하나를 기록하고 쌓인 보관 pass 수를 돌려준다. 실패하면 MaxSize다.
    usize Frame(uint64 frame) noexcept {
        buffer.Clear();
        if (!recorder.Record(root, frame, 64, 32, buffer)) {
            return MaxSize;
        }

        return buffer.Passes().Size();
    }

    SystemAllocator allocator;
    NullUiRenderer renderer;
    SharedPtr<Element> root;
    SharedPtr<OffscreenLayer> layer;
    SharedPtr<OffscreenLayer> inner;
    SharedPtr<RuleProbe> probe;
    SurfaceRecorder recorder;
    UiDrawBuffer buffer;
    bool ready = false;
};

// 규칙 네 조합이 다시 그리는 프레임이다. 주기는 3이고 차례는 1이다. 내용은 프레임 5 앞에서만
// 바뀐다. 프레임 0은 첫 캡처라 언제나 그린다.
TEST(UiFramework_OffscreenLayerRulesPickFrames) {
    struct Case {
        bool onPhase;
        bool onInvalidation;
        // 프레임 0부터 8까지 그리는지다.
        bool captures[9];
    };
    constexpr Case Cases[] = {
        {true, false, {true, true, false, false, true, false, false, true, false}},
        {false, true, {true, false, false, false, false, true, false, false, false}},
        {true, true, {true, true, false, false, true, true, false, true, false}},
        {false, false, {true, false, false, false, false, false, false, false, false}}};
    for (const Case& rule : Cases) {
        RuleBench bench;
        REQUIRE(bench.ready);
        REQUIRE(bench.layer->SetPhase(1, 3));
        bench.layer->SetRenderRules(rule.onPhase, rule.onInvalidation);
        CHECK(bench.layer->RendersOnPhase() == rule.onPhase);
        CHECK(bench.layer->RendersOnInvalidation() == rule.onInvalidation);
        for (uint64 frame = 0; frame < 9; ++frame) {
            if (frame == 5) {
                bench.probe->SetColor(RuleRed);
            }

            CHECK(bench.Frame(frame) == (rule.captures[frame] ? 1u : 0u));
        }

        // 명시 요청과 크기 변경은 규칙과 상관없이 한 번 그린다.
        bench.layer->RequestRender();
        CHECK(bench.Frame(9) == 1);
        REQUIRE(bench.root->ArrangeIfNeeded(Geometry::Root({48, 32}, {})));
        CHECK(bench.Frame(11) == 1);
    }
}

// 무효화 규칙은 매 프레임 그리는 자식이 있으면 매 프레임 그리고, 없어지면 멈춘다.
TEST(UiFramework_OffscreenLayerFollowsVolatileContent) {
    RuleBench bench;
    REQUIRE(bench.ready);
    bench.layer->SetRenderRules(false, true);
    CHECK(bench.Frame(0) == 1);
    CHECK(bench.Frame(1) == 0);
    bench.probe->SetVolatile(true);
    CHECK(bench.Frame(2) == 1);
    CHECK(bench.Frame(3) == 1);
    bench.probe->SetVolatile(false);
    CHECK(bench.Frame(4) == 1);
    CHECK(bench.Frame(5) == 0);
}

// 안쪽 레이어는 같은 텍스처에 다시 그려진다. 무효화 규칙인 바깥은 그 프레임에 함께 그리고, 위상만
// 쓰는 바깥은 자기 차례를 기다린다.
TEST(UiFramework_OffscreenLayerFollowsInnerSurface) {
    for (const bool onInvalidation : {false, true}) {
        RuleBench bench(true);
        REQUIRE(bench.ready);
        bench.inner->SetRenderRules(false, false);
        bench.layer->SetRenderRules(false, onInvalidation);
        CHECK(bench.Frame(0) == 2);
        // 안쪽이 텍스처를 받으면 그 그리기 계획이 바뀐다. 멈출 때까지 넘긴다.
        REQUIRE(bench.Frame(1) != MaxSize);
        REQUIRE(bench.Frame(2) == 0);
        bench.inner->RequestRender();
        CHECK(bench.Frame(3) == (onInvalidation ? 2u : 1u));
        CHECK(bench.Frame(4) == 0);
    }
}

// 보관을 끄면 타깃을 놓고 자식을 창에 바로 그린다. 다시 켜면 첫 캡처부터 한다. 안쪽 레이어는 그대로
// 자기 텍스처를 쓴다.
TEST(UiFramework_OffscreenLayerRetainRenderingToggles) {
    RuleBench bench(true);
    REQUIRE(bench.ready);
    bench.layer->SetRenderRules(false, true);
    bench.inner->SetRenderRules(false, true);
    REQUIRE(bench.Frame(0) == 2);
    CHECK(bench.recorder.RenderTargetCount() == 2);
    const SlotHandle outerSurface = bench.layer->ManagedSurface();
    REQUIRE(!outerSurface.IsNull());

    bench.layer->SetRetainRendering(false);
    CHECK(!bench.layer->IsRetainRendering());
    CHECK(!bench.layer->WantsManagedSurface());
    CHECK(!bench.layer->ClipsToBounds());
    // recorder가 텍스처를 거두기 전에 그려도 자식을 바로 그린다.
    PaintList before(bench.allocator);
    REQUIRE(bench.root->Paint(before, 0));
    REQUIRE(before.Boxes().Size() == 1);
    CHECK(before.Boxes()[0].resource == bench.inner->ManagedSurface());
    REQUIRE(bench.Frame(1) != MaxSize);
    CHECK(bench.layer->ManagedSurface().IsNull());
    CHECK(!bench.inner->ManagedSurface().IsNull());
    CHECK(bench.recorder.RenderTargetCount() == 1);
    REQUIRE(bench.Frame(2) == 0);

    // 안쪽이 바뀌면 안쪽만 그리고 창에 바로 보인다(대상도 다시 그려야 한다).
    bench.probe->SetColor(RuleRed);
    bench.buffer.Clear();
    auto changed = bench.recorder.Record(bench.root, 3, 64, 32, bench.buffer);
    REQUIRE(changed);
    CHECK(changed.Value());
    CHECK(bench.buffer.Passes().Size() == 1);

    bench.layer->SetRetainRendering(true);
    CHECK(bench.layer->ClipsToBounds());
    REQUIRE(bench.Frame(4) != MaxSize);
    CHECK(!bench.layer->ManagedSurface().IsNull());
    CHECK(bench.recorder.RenderTargetCount() == 2);
    PaintList after(bench.allocator);
    REQUIRE(bench.root->Paint(after, 0));
    REQUIRE(after.Boxes().Size() == 1);
    CHECK(after.Boxes()[0].resource == bench.layer->ManagedSurface());
}

// 실행 중 규칙을 바꾸면 한 번 다시 그리고, 같은 값은 아무것도 하지 않는다.
TEST(UiFramework_OffscreenLayerRuleChangeCapturesOnce) {
    RuleBench bench;
    REQUIRE(bench.ready);
    bench.layer->SetRenderRules(false, false);
    CHECK(bench.Frame(0) == 1);
    CHECK(bench.Frame(1) == 0);
    bench.layer->SetRenderRules(false, true);
    CHECK(bench.Frame(2) == 1);
    CHECK(bench.Frame(3) == 0);
    bench.layer->SetRenderRules(false, true);
    CHECK(bench.Frame(4) == 0);
}

// 레이어가 옮겨지기만 하면 표면 좌표 기록이 같아 다시 그리지 않는다. 내용이 레이어 안에서 옮겨지면
// 다시 그린다.
TEST(UiFramework_OffscreenLayerMoveKeepsCapture) {
    RuleBench bench;
    REQUIRE(bench.ready);
    bench.layer->SetRenderRules(false, true);
    CHECK(bench.Frame(0) == 1);
    for (uint64 frame = 1; frame < 5; ++frame) {
        const float offset = static_cast<float>(frame) * 1.3f;
        REQUIRE(bench.root->ArrangeIfNeeded(
            Geometry::Root(RuleWindowSize, {1, 0, 0, 1, offset, offset})));
        CHECK(bench.Frame(frame) == 0);
    }

    const Geometry& placed = bench.probe->GetGeometry();
    bench.probe->SetGeometry(placed.MakeChild({10, 10}, {1, 0, 0, 1, 4, 0}, {}, {}));
    CHECK(bench.Frame(5) == 1);
    CHECK(bench.Frame(6) == 0);
}

// 기록이 그대로인 텍스처 내용 변경은 그 텍스처를 그리는 무효화 레이어만 다시 그린다. 아이콘·글리프
// 올리기로 친 변경은 세지 않는다.
TEST(UiFramework_OffscreenLayerFollowsTextureContent) {
    for (const bool onInvalidation : {false, true}) {
        RuleBench bench;
        REQUIRE(bench.ready);
        auto scene = bench.renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        auto other = bench.renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
        REQUIRE(scene && other);
        bench.probe->SetTexture(scene.Value());
        bench.layer->SetRenderRules(false, onInvalidation);
        bench.recorder.CaptureChangedContent(false);
        CHECK(bench.Frame(0) == 1);

        bench.renderer.NoteTextureContentChanged(other.Value());
        bench.recorder.CaptureChangedContent(false);
        CHECK(bench.Frame(1) == 0);
        bench.renderer.NoteTextureContentChanged(scene.Value());
        bench.recorder.CaptureChangedContent(false);
        CHECK(bench.Frame(2) == (onInvalidation ? 1u : 0u));
        bench.recorder.CaptureChangedContent(false);
        CHECK(bench.Frame(3) == 0);

        const uint64 before = bench.renderer.TextureContentRevision();
        bench.renderer.NoteTextureContentChanged(scene.Value());
        bench.recorder.AdvanceTextureContentSeen(before);
        bench.recorder.CaptureChangedContent(false);
        CHECK(bench.Frame(4) == 0);
        bench.probe->SetTexture({});
        bench.renderer.ReleaseTexture(scene.Value());
        bench.renderer.ReleaseTexture(other.Value());
    }
}

// 머티리얼이 읽는 텍스처의 내용이 바뀌어도 그 머티리얼을 그리는 무효화 레이어를 다시 그린다.
TEST(UiFramework_OffscreenLayerFollowsMaterialTextureContent) {
    RuleBench bench;
    REQUIRE(bench.ready);
    auto read = bench.renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
    auto other = bench.renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
    REQUIRE(read && other);
    const UiTextureId slots[] = {read.Value()};
    UiMaterialDesc desc;
    desc.referencedTextureCount = 1;
    desc.textures = Span<const UiTextureId>(slots, 1);
    auto material = bench.renderer.CreateMaterial(desc);
    REQUIRE(material);
    bench.probe->SetMaterial(material.Value());
    bench.layer->SetRenderRules(false, true);
    bench.recorder.CaptureChangedContent(false);
    CHECK(bench.Frame(0) == 1);

    bench.renderer.NoteTextureContentChanged(other.Value());
    bench.recorder.CaptureChangedContent(false);
    CHECK(bench.Frame(1) == 0);
    bench.renderer.NoteTextureContentChanged(read.Value());
    bench.recorder.CaptureChangedContent(false);
    CHECK(bench.Frame(2) == 1);
    bench.recorder.CaptureChangedContent(false);
    CHECK(bench.Frame(3) == 0);
    bench.probe->SetMaterial({});
}

// 보이지 않던 내용 그림자를 켠 뒤에도 안쪽 레이어가 다시 그려지면 마스크가 따라 그려진다.
TEST(UiFramework_ShadowMaskFollowsInnerAfterShown) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    SurfaceRecorder recorder(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    auto shadow = SharedPtr<ShadowBox>::TryMake(allocator, allocator);
    auto inner = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto probe = SharedPtr<RuleProbe>::TryMake(allocator, allocator);
    REQUIRE(shadow && inner && probe);
    REQUIRE(inner.Value()->TryAddChild(probe.Value()));
    REQUIRE(shadow.Value()->TryAddChild(inner.Value()));
    BoxShadow hidden{.offset = {1, 1},
                     .blur = 0,
                     .color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0}}};
    REQUIRE(shadow.Value()->SetShadow(hidden));
    REQUIRE(shadow.Value()->SetShape(ShadowShape::Content));
    inner.Value()->SetRenderRules(false, false);
    REQUIRE(shadow.Value()->Prepass(1));
    REQUIRE(shadow.Value()->ArrangeIfNeeded(Geometry::Root(RuleWindowSize, {})));
    SharedPtr<Element> root = shadow.Value();
    const auto frame = [&](uint64 number) noexcept -> usize {
        buffer.Clear();
        return recorder.Record(root, number, 64, 32, buffer) ? buffer.Passes().Size() : MaxSize;
    };
    CHECK(frame(0) == 1);
    REQUIRE(frame(1) == 0);
    hidden.color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 1}};
    REQUIRE(shadow.Value()->SetShadow(hidden));
    CHECK(frame(2) == 1);
    CHECK(frame(3) == 0);
    inner.Value()->RequestRender();
    CHECK(frame(4) == 2);
}

// 무효화 규칙 레이어 안의 장면은 프레임마다 그려지고, 같은 텍스처에 다시 그려져도 레이어가 따라
// 캡처한다. 위상만 쓰는 레이어는 자기 차례가 아니면 장면도 그리지 않는다.
TEST(UiFramework_OffscreenLayerFollowsSceneViewport) {
    for (const bool onInvalidation : {false, true}) {
        RuleBench bench;
        REQUIRE(bench.ready);
        auto scene = SharedPtr<RuleScene>::TryMake(bench.allocator);
        REQUIRE(scene);
        auto viewport =
            SharedPtr<RuleViewport>::TryMake(bench.allocator, bench.allocator, scene.Value());
        REQUIRE(viewport);
        REQUIRE(bench.layer->RemoveChild(*bench.probe));
        REQUIRE(bench.layer->TryAddChild(viewport.Value()));
        REQUIRE(bench.root->Prepass(1));
        REQUIRE(bench.root->ArrangeIfNeeded(Geometry::Root(RuleWindowSize, {})));
        REQUIRE(bench.layer->SetPhase(0, 3));
        bench.layer->SetRenderRules(!onInvalidation, onInvalidation);
        for (uint64 frame = 0; frame < 6; ++frame) {
            const bool captures = onInvalidation || frame % 3 == 0;
            CHECK(bench.Frame(frame) == (captures ? 2u : 0u));
        }

        CHECK(scene.Value()->advances == 6);
    }
}

// 보관을 끄고 켜면 안쪽 post buffer 채널이 묶음을 옮겨 다니고, 쓰지 않는 묶음의 타깃은 남지 않는다.
TEST(UiFramework_OffscreenLayerTogglesPostBufferGroup) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    SurfaceRecorder recorder(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto update = SharedPtr<PostBufferUpdate>::TryMake(allocator, allocator);
    REQUIRE(layer && update);
    const PostBufferUpdateInfo info{.channel = 0};
    REQUIRE(update.Value()->SetUpdates({&info, 1}));
    REQUIRE(layer.Value()->TryAddChild(update.Value()));
    REQUIRE(layer.Value()->Prepass(1));
    REQUIRE(layer.Value()->ArrangeIfNeeded(Geometry::Root(RuleWindowSize, {})));
    SharedPtr<Element> root = layer.Value();
    REQUIRE(recorder.Record(root, 0, 64, 32, buffer));
    CHECK(recorder.RenderTargetCount() == 2);
    CHECK(recorder.GetPostBuffer(0).IsNull());
    for (uint64 round = 0; round < 2; ++round) {
        buffer.Clear();
        layer.Value()->SetRetainRendering(false);
        REQUIRE(recorder.Record(root, round * 2 + 1, 64, 32, buffer));
        CHECK(recorder.RenderTargetCount() == 1);
        CHECK(!recorder.GetPostBuffer(0).IsNull());
        CHECK(update.Value()->GetPostBuffer(0) == recorder.GetPostBuffer(0));
        buffer.Clear();
        layer.Value()->SetRetainRendering(true);
        REQUIRE(recorder.Record(root, round * 2 + 2, 64, 32, buffer));
        CHECK(recorder.RenderTargetCount() == 2);
        CHECK(recorder.GetPostBuffer(0).IsNull());
        CHECK(!update.Value()->GetPostBuffer(0).IsNull());
    }
}

} // namespace offscreen_layer_rules_tests_file

} // namespace rocks::ui
