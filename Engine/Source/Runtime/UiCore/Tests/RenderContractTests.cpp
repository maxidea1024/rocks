#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/ViewportSource.h>

using namespace rocks;
using namespace rocks::ui;

// UI 렌더 경계 계약 시험이다(Docs/Design/UiToolkit 18.3·18.7절 — UiRenderer·UiDrawBuffer·
// SurfaceRecorder·장면 packet). 그래픽 없이 NullUiRenderer로 pass 순서·자원 수명을 단언한다.

namespace {

// 장면 packet의 소멸·기록 횟수다(시험 안에서만 센다).
int scenePacketsDestroyed = 0;
int scenePacketsRecorded = 0;

struct ScenePacket {
    uint32 value = 0;
    bool live = true;

    ScenePacket() noexcept = default;

    explicit ScenePacket(uint32 v) noexcept : value(v) {
    }

    ScenePacket(ScenePacket&& other) noexcept : value(other.value), live(other.live) {
        other.live = false;
    }

    ScenePacket& operator=(ScenePacket&&) = delete;

    ~ScenePacket() noexcept {
        if (live) {
            ++scenePacketsDestroyed;
        }
    }
};

} // namespace

// 장면 packet은 렌더 lane packet과 같은 등록이 필요하다(UiSceneExtract::Post — RenderBase 5.2절).
ROCKS_LANE_TRANSFERABLE(ScenePacket);

namespace {

void RecordScene(UiScenePassContext&, ScenePacket& packet) noexcept {
    scenePacketsRecorded += static_cast<int>(packet.value);
}

class FakeScene final : public ViewportSource {
public:
    Result<void> Advance(uint64 frame, const FrameTime& time) noexcept override {
        lastTime = time;
        if (frame != lastFrame) {
            lastFrame = frame;
            ++advances;
        }

        return Result<void>::Success();
    }

    LinearColor Background() const noexcept override {
        return {0.1f, 0.2f, 0.3f, 1.0f};
    }

    Result<void> Extract(UiSceneExtract& extract, const ViewportTarget& target) noexcept override {
        lastTarget = target;
        return extract.Post(ScenePacket{1}, &RecordScene);
    }

    uint64 lastFrame = 0;
    FrameTime lastTime{};
    int advances = 0;
    ViewportTarget lastTarget{};
};

class FakeRetained final : public Element, public WidgetSurface {
    ROCKS_UI_ELEMENT(FakeRetained, Element)

public:
    explicit FakeRetained(Allocator& allocator) noexcept : Element(allocator) {
    }

    WidgetSurface* GetWidgetSurface() noexcept override {
        return this;
    }

    WidgetSurfaceKind SurfaceKind() const noexcept override {
        return WidgetSurfaceKind::RetainedContent;
    }

    bool WantsManagedSurface() const noexcept override {
        return true;
    }

    SlotHandle ManagedSurface() const noexcept override {
        return managed;
    }

    void SetManagedSurface(SlotHandle texture) noexcept override {
        managed = texture;
    }

    bool NeedsCapture(uint64) const noexcept override {
        return capture;
    }

    Result<void> RecordContent(PaintList& output) const noexcept override {
        Brush brush;
        brush.mode = BrushMode::Box;
        return output.TryAddBrush(GetGeometry(), brush, {1, 1, 1, 1}, 0);
    }

    SlotHandle managed{};
    bool capture = false;
};

class FakeViewport final : public Element, public WidgetSurface {
    ROCKS_UI_ELEMENT(FakeViewport, Element)

public:
    explicit FakeViewport(Allocator& allocator) noexcept : Element(allocator) {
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
        return managed;
    }

    void SetManagedSurface(SlotHandle texture) noexcept override {
        managed = texture;
    }

    SharedPtr<ViewportSource> GetViewportSource() const noexcept override {
        return scene;
    }

    SlotHandle managed{};
    SharedPtr<ViewportSource> scene;
};

Geometry Size(float width, float height) noexcept {
    return Geometry{{width, height}, {}, {}};
}

// 보관 표면(바깥) 안에 viewport(안쪽)가 있는 트리다.
struct NestedTree {
    SharedPtr<Element> root;
    SharedPtr<FakeRetained> retained;
    SharedPtr<FakeViewport> viewport;
    SharedPtr<FakeScene> scene;
};

NestedTree MakeNestedTree(Allocator& allocator) noexcept {
    NestedTree tree;
    tree.root = SharedPtr<Element>::TryMake(allocator, allocator).Value();
    tree.retained = SharedPtr<FakeRetained>::TryMake(allocator, allocator).Value();
    tree.viewport = SharedPtr<FakeViewport>::TryMake(allocator, allocator).Value();
    tree.scene = SharedPtr<FakeScene>::TryMake(allocator).Value();
    tree.viewport->scene = tree.scene;
    tree.root->SetGeometry(Size(200, 100));
    tree.retained->SetGeometry(Size(120, 80));
    tree.viewport->SetGeometry(Size(64, 48));
    (void)tree.retained->TryAddChild(tree.viewport);
    (void)tree.root->TryAddChild(tree.retained);
    return tree;
}

// 요소 밖으로 넓힌 사각형·배율·알파 마스크·흐림을 쓰고 내용을 대신하지 않는 보관 표면이다
// (ShadowBox Content 계약 — Docs/Design/UiToolkit 45.6절 2·3·5항).
class FakeMask final : public Element, public WidgetSurface {
    ROCKS_UI_ELEMENT(FakeMask, Element)

public:
    explicit FakeMask(Allocator& allocator) noexcept : Element(allocator) {
    }

    WidgetSurface* GetWidgetSurface() noexcept override {
        return this;
    }

    WidgetSurfaceKind SurfaceKind() const noexcept override {
        return WidgetSurfaceKind::RetainedContent;
    }

    bool WantsManagedSurface() const noexcept override {
        return true;
    }

    SlotHandle ManagedSurface() const noexcept override {
        return managed;
    }

    void SetManagedSurface(SlotHandle texture) noexcept override {
        managed = texture;
    }

    bool NeedsCapture(uint64) const noexcept override {
        return capture;
    }

    Result<void> RecordContent(PaintList&) const noexcept override {
        return Result<void>::Success();
    }

    bool ReplacesContent() const noexcept override {
        return false;
    }

    Box2<float> SurfaceBounds(Vec2 elementSize) const noexcept override {
        return {{-pad, -pad}, {elementSize.x + pad, elementSize.y + pad}};
    }

    float SurfaceScale() const noexcept override {
        return scale;
    }

    UiTextureSampling SurfaceSampling() const noexcept override {
        return UiTextureSampling::AlphaMask;
    }

    float SurfaceBlurSigma() const noexcept override {
        return sigma;
    }

    SlotHandle managed{};
    bool capture = false;
    float pad = 4.0f;
    float scale = 2.0f;
    float sigma = 3.0f;
};

} // namespace

TEST(UiCore_SurfaceRecorderOrdersInnerScenesBeforeRetained) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto tree = MakeNestedTree(allocator);
    SurfaceRecorder recorder(allocator, renderer);
    auto buffer = renderer.AcquireDrawBuffer();
    REQUIRE(buffer);
    auto changed = recorder.Record(tree.root, 1, 200, 100, *buffer.Value());
    REQUIRE(changed);
    CHECK(changed.Value());
    // 자식 먼저: RetainedPanel 안 viewport의 장면 pass가 보관 pass보다 앞이다(18.3절).
    const Span<const UiSurfacePass> passes = buffer.Value()->Passes();
    REQUIRE(passes.Size() == 2);
    CHECK(passes[0].kind == UiSurfacePassKind::Scene);
    CHECK(passes[0].width == 64 && passes[0].height == 48);
    CHECK(passes[0].packetCount == 1);
    CHECK(passes[0].clear == LinearColor(0.1f, 0.2f, 0.3f, 1.0f));
    CHECK(passes[1].kind == UiSurfacePassKind::Retained);
    CHECK(passes[1].width == 120 && passes[1].height == 80);
    CHECK(passes[1].clear == LinearColor(0, 0, 0, 0));
    REQUIRE(passes[1].content != nullptr);
    CHECK(passes[1].content->Commands().Size() == 1);
    // 표면 Element가 렌더 타깃 id를 받고, 렌더 타깃의 sampling은 표면 종류를 따른다.
    CHECK(tree.viewport->managed == passes[0].target);
    CHECK(tree.retained->managed == passes[1].target);
    CHECK(tree.scene->lastTarget.texture == passes[0].target);
    CHECK(renderer.DescribeTexture(passes[0].target).Value().sampling == UiTextureSampling::Image);
    CHECK(renderer.DescribeTexture(passes[1].target).Value().sampling ==
          UiTextureSampling::Premultiplied);
    // 대상이 쌓인 pass를 닫는다.
    DrawBatch window(allocator);
    REQUIRE(buffer.Value()->AddWindow(
        renderer.CreateWindowSurface({.width = 200, .height = 100}).Value(), 200, 100, {0, 0, 0, 1},
        window));
    REQUIRE(buffer.Value()->Targets().Size() == 1);
    CHECK(buffer.Value()->Targets()[0].firstPass == 0);
    CHECK(buffer.Value()->Targets()[0].passCount == 2);
    CHECK(buffer.Value()->PendingPassCount() == 0);
    REQUIRE(renderer.DrawWindows(*buffer.Value()));
    CHECK(renderer.Statistics().targetsDrawn == 1 && renderer.Statistics().passesDrawn == 2);
    renderer.ReleaseDrawBuffer(*buffer.Value());
}

TEST(UiCore_SurfaceRecorderRedrawsRetainedOnlyWhenNeeded) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto tree = MakeNestedTree(allocator);
    SurfaceRecorder recorder(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    // 루트에 단 묶음의 프레임 시각이 장면 진행에 간다(20.3절).
    auto host = SharedPtr<UiHostServices>::TryMake(allocator, allocator);
    REQUIRE(host);
    host.Value()->SetFrameTime({3.0, 0.5});
    REQUIRE(tree.root->SetUiHostServices(host.Value()));
    REQUIRE(recorder.Record(tree.root, 1, 200, 100, buffer));
    CHECK(tree.scene->lastTime.current == 3.0);
    CHECK(tree.scene->lastTime.delta == 0.5);
    const UiTextureId retained = tree.retained->managed;
    buffer.Clear();
    // 바뀌지 않은 보관 표면은 다시 캡처하지 않는다. 그 안의 장면은 상태만 진행하고(Advance) pass를
    // 쌓지 않는다 — 볼 곳이 없고, 쌓으면 대상을 매 프레임 다시 그리게 된다(18.4절).
    auto second = recorder.Record(tree.root, 2, 200, 100, buffer);
    REQUIRE(second);
    CHECK(buffer.Passes().Size() == 0);
    CHECK(tree.scene->advances == 2);
    CHECK(!second.Value());
    // 같은 프레임 번호로 다시 기록하면 장면을 두 번 진행하지 않는다(FakeScene이 프레임마다 센다).
    REQUIRE(recorder.Record(tree.root, 2, 200, 100, buffer));
    CHECK(tree.scene->advances == 2);
    buffer.Clear();
    // 캡처를 요청하면 보관 pass가 다시 쌓이고 같은 id를 쓴다.
    tree.retained->capture = true;
    auto third = recorder.Record(tree.root, 3, 200, 100, buffer);
    REQUIRE(third);
    CHECK(third.Value());
    REQUIRE(buffer.Passes().Size() == 2);
    CHECK(buffer.Passes()[1].target == retained);
    // 크기를 바꿔도 id는 그대로다(18.4절).
    buffer.Clear();
    tree.retained->capture = false;
    tree.retained->SetGeometry(Size(150, 90));
    REQUIRE(recorder.Record(tree.root, 4, 200, 100, buffer));
    REQUIRE(buffer.Passes().Size() == 2);
    CHECK(buffer.Passes()[1].target == retained);
    CHECK(renderer.DescribeTexture(retained).Value().width == 150);
}

TEST(UiCore_SurfaceRecorderReleasesTargetsOfDetachedSurfaces) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto tree = MakeNestedTree(allocator);
    {
        SurfaceRecorder recorder(allocator, renderer);
        UiDrawBuffer buffer(allocator);
        REQUIRE(recorder.Record(tree.root, 1, 200, 100, buffer));
        CHECK(renderer.LiveTextures() == 2);
        CHECK(recorder.RenderTargetCount() == 2);
        buffer.Clear();
        // 트리에서 떨어진 viewport의 타깃은 다음 Record에서 돌려주고 id 알림도 지운다.
        REQUIRE(tree.retained->RemoveChild(*tree.viewport));
        REQUIRE(recorder.Record(tree.root, 2, 200, 100, buffer));
        CHECK(renderer.LiveTextures() == 1);
        CHECK(tree.viewport->managed.IsNull());
    }

    // 소멸하면 남은 타깃을 모두 돌려준다.
    CHECK(renderer.LiveTextures() == 0);
    CHECK(tree.retained->managed.IsNull());
}

// 영역 갱신의 규칙이다(Docs/Design/UiToolkit 49.7절). 거부한 갱신은 내용 revision을 올리지 않는다.
TEST(UiCore_TextureRegionUpdatesCheckTheirBounds) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    constexpr usize RowBytes = 4 * 4;
    const uint8 pixels[4 * RowBytes]{};
    const UiTextureDesc desc{.width = 4, .height = 4, .usage = UiTextureUsage::Dynamic};
    auto image = renderer.CreateTexture(desc, pixels);
    auto fixed = renderer.CreateTexture({.width = 4, .height = 4}, pixels);
    REQUIRE(image && fixed);
    const auto update = [&](UiTextureId id, const UiTextureRegion& region, usize rowPitch,
                            usize bytes) noexcept {
        auto done =
            renderer.UpdateTextureRegion(id, region, rowPitch, Span<const uint8>(pixels, bytes));
        return done ? ErrorCode::None : done.Error();
    };

    // 마지막 행은 행 간격이 아니라 행 byte만 있으면 된다.
    CHECK(update(image.Value(), {1, 1, 2, 3}, RowBytes, 2 * RowBytes + 8) == ErrorCode::None);
    CHECK((renderer.LastTextureRegion() == UiTextureRegion{1, 1, 2, 3}));
    CHECK(update(image.Value(), {0, 0, 4, 4}, RowBytes, 4 * RowBytes) == ErrorCode::None);
    CHECK(update(image.Value(), {3, 3, 1, 1}, 4, 4) == ErrorCode::None);
    CHECK(renderer.Statistics().textureRegionUpdates == 3);
    CHECK(renderer.Statistics().textureUpdateBytes == (2 * 3 + 4 * 4 + 1) * 4);
    const uint64 revision = renderer.TextureContentRevision(image.Value());

    const ErrorCode invalid = ErrorCode::InvalidArgument;
    CHECK(update(image.Value(), {1, 1, 2, 3}, RowBytes, 2 * RowBytes + 7) == invalid);
    CHECK(update(image.Value(), {0, 0, 2, 2}, 7, sizeof(pixels)) == invalid);
    CHECK(update(image.Value(), {0, 0, 0, 1}, RowBytes, sizeof(pixels)) == invalid);
    CHECK(update(image.Value(), {0, 0, 1, 0}, RowBytes, sizeof(pixels)) == invalid);
    CHECK(update(image.Value(), {3, 0, 2, 1}, RowBytes, sizeof(pixels)) == invalid);
    CHECK(update(image.Value(), {0, 3, 1, 2}, RowBytes, sizeof(pixels)) == invalid);
    CHECK(update(image.Value(), {5, 0, 1, 1}, RowBytes, sizeof(pixels)) == invalid);
    // 32 bit 덧셈과 곱이 넘치는 값도 거부한다.
    CHECK(update(image.Value(), {1, 0, NumericLimits<uint32>::Max(), 1}, RowBytes,
                 sizeof(pixels)) == invalid);
    CHECK(update(image.Value(), {0, 0, 1, 3}, MaxSize, sizeof(pixels)) == invalid);
    // 정적 텍스처와 모르는 id다.
    CHECK(update(fixed.Value(), {0, 0, 1, 1}, RowBytes, sizeof(pixels)) == invalid);
    CHECK(update(UiTextureId{}, {0, 0, 1, 1}, RowBytes, sizeof(pixels)) == ErrorCode::NotFound);
    CHECK(renderer.TextureContentRevision(image.Value()) == revision);
    CHECK(renderer.Statistics().textureRegionUpdates == 3);
}

TEST(UiCore_DrawBufferKeepsScenePacketsContiguousPerPass) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    UiDrawBuffer buffer(allocator);
    const UiTextureId target = renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image).Value();
    DrawBatch content(allocator);
    scenePacketsDestroyed = 0;
    {
        auto first = buffer.AddScenePass(target, 8, 8, {0, 0, 0, 1});
        REQUIRE(first);
        REQUIRE(first.Value().Post(ScenePacket{1}, &RecordScene));
        REQUIRE(buffer.AddRetainedPass(target, 8, 8, {0, 0, 0, 0}, content));
        // 다른 pass를 쌓은 뒤의 게시는 거부한다(packet이 pass마다 연속이어야 한다).
        CHECK(first.Value().Post(ScenePacket{1}, &RecordScene).Error() ==
              ErrorCode::InvalidArgument);
    }

    // 거부된 packet은 게임 lane에서 부서졌다.
    CHECK(scenePacketsDestroyed == 1);
    CHECK(buffer.Packets().Size() == 1);
    // 빈 대상·크기 0은 거부한다.
    CHECK(buffer.AddRetainedPass({}, 8, 8, {}, content).Error() == ErrorCode::InvalidArgument);
    CHECK(buffer.AddScenePass(target, 0, 8, {}).Error() == ErrorCode::InvalidArgument);
    // 닫지 않은 pass와 그 packet을 버린다.
    buffer.DiscardPending();
    CHECK(buffer.Passes().Size() == 0);
    CHECK(buffer.Packets().Size() == 0);
    CHECK(scenePacketsDestroyed == 2);
    renderer.ReleaseTexture(target);
}

// 먼저 쌓은 pass를 남기고 뒤에 쌓은 것만 버린다. 장면 packet도 버린 pass의 것만 부서진다.
TEST(UiCore_DrawBufferDiscardsOnlyLaterPasses) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    UiDrawBuffer buffer(allocator);
    const UiTextureId target = renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image).Value();
    DrawBatch content(allocator);
    scenePacketsDestroyed = 0;
    const auto addScene = [&]() noexcept {
        auto pass = buffer.AddScenePass(target, 8, 8, {0, 0, 0, 1});
        return pass && pass.Value().Post(ScenePacket{1}, &RecordScene);
    };
    // 창 하나를 닫아 두면 남길 수는 닫지 않은 pass부터 센다.
    REQUIRE(addScene());
    REQUIRE(buffer.AddWindow({.handle = {.index = 1, .generation = 1}}, 8, 8, {}, content));
    REQUIRE(addScene());
    REQUIRE(addScene());
    REQUIRE(buffer.AddRetainedPass(target, 8, 8, {0, 0, 0, 0}, content));
    REQUIRE(buffer.PendingPassCount() == 3);
    buffer.DiscardPending(3);
    CHECK(buffer.PendingPassCount() == 3);
    buffer.DiscardPending(1);
    CHECK(buffer.PendingPassCount() == 1);
    CHECK(buffer.Passes().Size() == 2);
    CHECK(buffer.Packets().Size() == 2);
    CHECK(scenePacketsDestroyed == 1);
    buffer.DiscardPending();
    CHECK(buffer.Passes().Size() == 1);
    CHECK(buffer.Packets().Size() == 1);
    CHECK(scenePacketsDestroyed == 2);
    renderer.ReleaseTexture(target);
}

TEST(UiCore_DrawBufferClosesSurfacesWithoutAWindow) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    UiDrawBuffer buffer(allocator);
    const UiTextureId target = renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image).Value();
    DrawBatch content(allocator);
    // 쌓인 pass가 없으면 대상을 더하지 않는다.
    REQUIRE(buffer.AddSurfaces());
    CHECK(buffer.Targets().IsEmpty());

    // 앞뒤 대상은 자기 pass만 갖는다.
    REQUIRE(buffer.AddRetainedPass(target, 8, 8, {}, content));
    REQUIRE(buffer.AddOffscreen(target, 8, 8, {}, content));
    REQUIRE(buffer.AddRetainedPass(target, 8, 8, {}, content));
    REQUIRE(buffer.AddRetainedPass(target, 8, 8, {}, content));
    REQUIRE(buffer.AddSurfaces());
    CHECK(buffer.PendingPassCount() == 0);
    REQUIRE(buffer.AddSurfaces());
    REQUIRE(buffer.AddOffscreen(target, 8, 8, {}, content));
    REQUIRE(buffer.Targets().Size() == 3);
    const UiDrawTarget& surfaces = buffer.Targets()[1];
    CHECK(!buffer.Targets()[0].IsSurfacesOnly() && !buffer.Targets()[2].IsSurfacesOnly());
    CHECK(surfaces.IsSurfacesOnly());
    CHECK(surfaces.window.IsNull() && surfaces.renderTarget.IsNull());
    CHECK(surfaces.firstPass == 1 && surfaces.passCount == 2);
    CHECK(buffer.Targets()[2].firstPass == 3 && buffer.Targets()[2].passCount == 0);
    CHECK(renderer.DrawWindows(buffer));
    renderer.ReleaseTexture(target);
}

TEST(UiCore_ScenePacketMovesAndDestroysOnce) {
    SystemAllocator allocator;
    scenePacketsDestroyed = 0;
    scenePacketsRecorded = 0;
    auto packet = UiScenePacket::TryMake(allocator, ScenePacket{7}, &RecordScene);
    REQUIRE(packet);
    CHECK(packet.Value().Size() == sizeof(ScenePacket));
    CHECK(packet.Value().Alignment() == alignof(ScenePacket));
    alignas(ScenePacket) uint8 storage[sizeof(ScenePacket)];
    UiSceneRecord record = packet.Value().MoveTo(storage);
    // 옮긴 원본은 비고, 그 자리의 이동 원본은 살아 있지 않은 값이라 세지 않는다.
    CHECK(packet.Value().IsEmpty());
    CHECK(scenePacketsDestroyed == 0);
    record.Record(*reinterpret_cast<UiScenePassContext*>(storage));
    CHECK(scenePacketsRecorded == 7);
    record.Destroy();
    record.Destroy();
    CHECK(scenePacketsDestroyed == 1);
    // 기록 함수가 없으면 InvalidArgument다.
    CHECK(
        UiScenePacket::TryMake(allocator, ScenePacket{1}, UiScenePassFunction<ScenePacket>{nullptr})
            .Error() == ErrorCode::InvalidArgument);
}

TEST(UiCore_NullRendererValidatesIdsAndBuffers) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto buffer = renderer.AcquireDrawBuffer();
    REQUIRE(buffer);
    // 그리기 버퍼는 하나다(18.3절): 반환 전 다시 얻으면 Busy다.
    CHECK(renderer.AcquireDrawBuffer().Error() == ErrorCode::Busy);
    // 픽셀 크기가 틀리면 거부한다.
    const uint8 pixels[3]{};
    CHECK(renderer.CreateTexture({.width = 1, .height = 1}, pixels).Error() ==
          ErrorCode::InvalidArgument);
    const uint8 r8[4]{};
    auto mask = renderer.CreateTexture({.width = 2,
                                        .height = 2,
                                        .format = UiTextureFormat::R8,
                                        .usage = UiTextureUsage::Dynamic,
                                        .sampling = UiTextureSampling::Mask},
                                       r8);
    REQUIRE(mask);
    CHECK(renderer.UpdateTexture(mask.Value(), r8));
    // 렌더 타깃이 아닌 텍스처는 크기를 바꾸거나 읽지 못한다.
    CHECK(renderer.ResizeRenderTarget(mask.Value(), 4, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(renderer.RequestCapture(mask.Value()).Error() == ErrorCode::InvalidArgument);
    // 모르는 창 표면은 NotFound다.
    DrawBatch batch(allocator);
    auto window = renderer.CreateWindowSurface({.width = 4, .height = 4});
    REQUIRE(window);
    REQUIRE(renderer.DestroyWindowSurface(window.Value()));
    REQUIRE(buffer.Value()->AddWindow(window.Value(), 4, 4, {0, 0, 0, 1}, batch));
    CHECK(renderer.DrawWindows(*buffer.Value()).Error() == ErrorCode::NotFound);
    renderer.ReleaseDrawBuffer(*buffer.Value());
    CHECK(renderer.AcquireDrawBuffer());
    // 렌더 타깃 형식은 혼합 공간이 정한다(53.8절 3항): 기본 감마 Rgba8, 선형 Rgba8Srgb. 다른 형식은
    // 렌더 타깃이 될 수 없다.
    auto linear =
        renderer.CreateRenderTarget(3, 2, UiTextureSampling::Image, UiTargetBlendSpace::Linear);
    REQUIRE(linear);
    CHECK(renderer.DescribeTexture(linear.Value()).Value().format == UiTextureFormat::Rgba8Srgb);
    renderer.ReleaseTexture(linear.Value());
    UiTextureDesc invalidTarget{3, 2, UiTextureFormat::Bgra8Srgb, UiTextureUsage::RenderTarget};
    CHECK(renderer.CreateTexture(invalidTarget, {}).Error() == ErrorCode::InvalidArgument);
    // 캡처는 렌더 타깃 크기의 RGBA8이다.
    auto target = renderer.CreateRenderTarget(3, 2, UiTextureSampling::Image);
    REQUIRE(target);
    CHECK(renderer.DescribeTexture(target.Value()).Value().format == UiTextureFormat::Rgba8);
    auto capture = renderer.RequestCapture(target.Value());
    REQUIRE(capture);
    REQUIRE(renderer.WaitCapture(capture.Value()));
    Array<uint8> rgba(allocator);
    REQUIRE(renderer.TakeCapture(capture.Value(), rgba));
    CHECK(rgba.Size() == 3 * 2 * 4);
    CHECK(renderer.TakeCapture(capture.Value(), rgba).Error() == ErrorCode::NotFound);
    renderer.ReleaseTexture(target.Value());
    renderer.ReleaseTexture(mask.Value());
    CHECK(renderer.LiveTextures() == 0);
}

TEST(UiCore_SurfaceRecorderKeepsNestedRetainedPasses) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto root = SharedPtr<Element>::TryMake(allocator, allocator).Value();
    auto outer = SharedPtr<FakeRetained>::TryMake(allocator, allocator).Value();
    auto inner = SharedPtr<FakeRetained>::TryMake(allocator, allocator).Value();
    root->SetGeometry(Size(100, 100));
    outer->SetGeometry(Size(80, 80));
    inner->SetGeometry(Size(40, 40));
    REQUIRE(outer->TryAddChild(inner));
    REQUIRE(root->TryAddChild(outer));
    SurfaceRecorder recorder(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    auto first = recorder.Record(root, 1, 100, 100, buffer);
    REQUIRE(first);
    CHECK(first.Value() && buffer.Passes().Size() == 2);
    buffer.Clear();
    // 안쪽 보관 표면만 다시 캡처하면 대상은 바뀌지 않지만(false) pass는 쌓인다. 호출자는 그 pass를
    // 버리지 말고 대상과 함께 그린다(SurfaceRecorder 사용 예 — 버리면 안쪽 타깃이 비게 된다).
    inner->capture = true;
    auto second = recorder.Record(root, 2, 100, 100, buffer);
    REQUIRE(second);
    CHECK(!second.Value());
    REQUIRE(buffer.PendingPassCount() == 1);
    CHECK(buffer.Passes()[0].target == inner->managed);
}

TEST(UiCore_NullRendererSkipsUnknownPassTargets) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto target = renderer.CreateRenderTarget(8, 8, UiTextureSampling::Image);
    auto released = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Premultiplied);
    REQUIRE(target && released);
    renderer.ReleaseTexture(released.Value());
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    // 해제된 표면 pass 대상은 그 pass만 건너뛴다(실제 렌더러가 import하지 못한 타깃과 같다).
    REQUIRE(buffer.AddRetainedPass(released.Value(), 4, 4, {}, batch));
    REQUIRE(buffer.AddOffscreen(target.Value(), 8, 8, {0, 0, 0, 1}, batch));
    REQUIRE(renderer.DrawWindows(buffer));
    CHECK(renderer.Statistics().passesSkipped == 1);
    // 오프스크린 대상 크기가 렌더 타깃과 다르면 InvalidArgument다(Lane 렌더러와 같은 계약).
    buffer.Clear();
    REQUIRE(buffer.AddOffscreen(target.Value(), 4, 8, {0, 0, 0, 1}, batch));
    CHECK(renderer.DrawWindows(buffer).Error() == ErrorCode::InvalidArgument);
    // 렌더 타깃은 RGBA8 sRGB만 된다.
    CHECK(renderer
              .CreateTexture({.width = 2,
                              .height = 2,
                              .format = UiTextureFormat::R8,
                              .usage = UiTextureUsage::RenderTarget},
                             {})
              .Error() == ErrorCode::InvalidArgument);
    renderer.ReleaseTexture(target.Value());
}

// 초기 업로드 추적 계약이다(UiRenderer::IsInitialUploadComplete — 원격 이미지 페이드인): 추적은
// 정적 텍스처만, 추적한 텍스처는 헤드리스에서 바로 끝남, 추적하지 않은 텍스처는 InvalidArgument,
// 모르는 id는 NotFound, 헤드리스 렌더러는 장치를 잃지 않는다.
TEST(UiCore_NullRendererTracksInitialUploads) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    UiTextureDesc tracked{.width = 2, .height = 2};
    tracked.trackInitialUpload = true;
    auto id = renderer.CreateTexture(tracked, {});
    REQUIRE(id);
    auto done = renderer.IsInitialUploadComplete(id.Value());
    REQUIRE(done);
    CHECK(done.Value());

    UiTextureDesc dynamic = tracked;
    dynamic.usage = UiTextureUsage::Dynamic;
    CHECK(renderer.CreateTexture(dynamic, {}).Error() == ErrorCode::InvalidArgument);

    UiTextureDesc untracked{.width = 2, .height = 2};
    auto plain = renderer.CreateTexture(untracked, {});
    REQUIRE(plain);
    CHECK(renderer.IsInitialUploadComplete(plain.Value()).Error() == ErrorCode::InvalidArgument);
    renderer.ReleaseTexture(id.Value());
    CHECK(renderer.IsInitialUploadComplete(id.Value()).Error() == ErrorCode::NotFound);
    CHECK(!renderer.IsDeviceLost());
}

// 텍스처 내용 revision 계약이다(41.18절 1항): 화소 갱신·렌더 타깃 크기 변경·알림이 그 텍스처에
// 렌더러 전체 revision을 새로 매기고, 모르는 id 알림은 무시하며, 해제한 id는 0이다.
TEST(UiCore_NullRendererCountsTextureContentRevisions) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    const uint8 pixels[2 * 2 * 4]{};
    auto image =
        renderer.CreateTexture({.width = 2, .height = 2, .usage = UiTextureUsage::Dynamic}, pixels);
    auto target = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
    REQUIRE(image && target);
    // 만들기만 한 텍스처는 내용 바뀜이 없다.
    CHECK(renderer.TextureContentRevision() == 0);
    CHECK(renderer.TextureContentRevision(image.Value()) == 0);
    REQUIRE(renderer.UpdateTexture(image.Value(), pixels));
    CHECK(renderer.TextureContentRevision() == 1);
    CHECK(renderer.TextureContentRevision(image.Value()) == 1);
    CHECK(renderer.TextureContentRevision(target.Value()) == 0);
    REQUIRE(renderer.ResizeRenderTarget(target.Value(), 8, 8));
    CHECK(renderer.TextureContentRevision(target.Value()) == 2);
    renderer.NoteTextureContentChanged(image.Value());
    CHECK(renderer.TextureContentRevision(image.Value()) == 3);
    CHECK(renderer.TextureContentRevision() == 3);
    // 모르는 id 알림은 revision을 올리지 않는다.
    renderer.NoteTextureContentChanged(UiTextureId{});
    CHECK(renderer.TextureContentRevision() == 3);
    renderer.ReleaseTexture(image.Value());
    CHECK(renderer.TextureContentRevision(image.Value()) == 0);
    renderer.NoteTextureContentChanged(image.Value());
    CHECK(renderer.TextureContentRevision() == 3);
    renderer.ReleaseTexture(target.Value());
}

// 흐림 pass 계약이다(45.6절 5항): 원본은 이 묶음에 앞서 쌓인 같은 크기 Retained pass 타깃이고,
// 빈 id·같은 id·크기 0·음수·NaN sigma는 InvalidArgument다. Null 렌더러는 흐림 pass를 센다.
TEST(UiCore_DrawBufferValidatesBlurPasses) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto mask = renderer.CreateRenderTarget(8, 8, UiTextureSampling::AlphaMask);
    auto blurred = renderer.CreateRenderTarget(8, 8, UiTextureSampling::AlphaMask);
    REQUIRE(mask && blurred);
    DrawBatch content(allocator);
    UiDrawBuffer buffer(allocator);
    // 앞선 Retained pass가 없으면 원본이 없다.
    CHECK(buffer.AddBlurPass(mask.Value(), blurred.Value(), 8, 8, 2).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(buffer.AddRetainedPass(mask.Value(), 8, 8, {}, content));
    CHECK(buffer.AddBlurPass({}, blurred.Value(), 8, 8, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(buffer.AddBlurPass(mask.Value(), {}, 8, 8, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(buffer.AddBlurPass(mask.Value(), mask.Value(), 8, 8, 2).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(buffer.AddBlurPass(mask.Value(), blurred.Value(), 0, 8, 2).Error() ==
          ErrorCode::InvalidArgument);
    // 원본 pass와 크기가 다르면 거부한다.
    CHECK(buffer.AddBlurPass(mask.Value(), blurred.Value(), 4, 8, 2).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(buffer.AddBlurPass(mask.Value(), blurred.Value(), 8, 8, -1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(buffer
              .AddBlurPass(mask.Value(), blurred.Value(), 8, 8,
                           platform::PlatformMath::QuietNaN<float>())
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(buffer.AddBlurPass(mask.Value(), blurred.Value(), 8, 8, 2));
    REQUIRE(buffer.Passes().Size() == 2);
    const UiSurfacePass& blur = buffer.Passes()[1];
    CHECK(blur.kind == UiSurfacePassKind::Blur);
    CHECK(blur.source == mask.Value() && blur.target == blurred.Value());
    CHECK(blur.sigma == 2);
    REQUIRE(renderer.DrawWindows(buffer));
    CHECK(renderer.Statistics().blurPassesDrawn == 1);
    CHECK(renderer.Statistics().passesSkipped == 0);
    // 원본이 해제된 흐림 pass는 그 pass만 건너뛴다.
    buffer.Clear();
    REQUIRE(buffer.AddRetainedPass(mask.Value(), 8, 8, {}, content));
    REQUIRE(buffer.AddBlurPass(mask.Value(), blurred.Value(), 8, 8, 2));
    renderer.ReleaseTexture(mask.Value());
    REQUIRE(renderer.DrawWindows(buffer));
    CHECK(renderer.Statistics().blurPassesDrawn == 1);
    CHECK(renderer.Statistics().passesSkipped == 2);
    renderer.ReleaseTexture(blurred.Value());
}

// 마스크 표면(45.6절 2·3·5항): 타깃 크기는 ceil(사각형 × 배율), 두 타깃은 표면 읽기 방식이고,
// Retained 뒤 Blur가 쌓이며 요소는 흐린 결과를 받는다. 흐림 하한 이하 σ는 결과 타깃을 돌려주고
// 마스크를 넘긴다. 내용을 대신하지 않는 표면은 안쪽 표면을 감싸지 않는다.
TEST(UiCore_SurfaceRecorderBuildsBlurredMaskSurfaces) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto root = SharedPtr<Element>::TryMake(allocator, allocator).Value();
    auto mask = SharedPtr<FakeMask>::TryMake(allocator, allocator).Value();
    auto inner = SharedPtr<FakeRetained>::TryMake(allocator, allocator).Value();
    root->SetGeometry(Size(100, 100));
    mask->SetGeometry(Size(40, 20));
    inner->SetGeometry(Size(10, 10));
    REQUIRE(mask->TryAddChild(inner));
    REQUIRE(root->TryAddChild(mask));
    SurfaceRecorder recorder(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    REQUIRE(recorder.Record(root, 1, 100, 100, buffer));
    const UiSurfacePass* retained = nullptr;
    const UiSurfacePass* blur = nullptr;
    for (const UiSurfacePass& pass : buffer.Passes()) {
        if (pass.kind == UiSurfacePassKind::Blur) {
            blur = &pass;
        } else if (pass.target != inner->managed) {
            retained = &pass;
        }
    }

    REQUIRE(retained && blur);
    // (40 + 2 × 4) × 2, (20 + 2 × 4) × 2다.
    CHECK(retained->width == 96 && retained->height == 56);
    CHECK(retained < blur);
    CHECK(blur->source == retained->target);
    CHECK(blur->width == 96 && blur->height == 56 && blur->sigma == 3);
    CHECK(mask->managed == blur->target);
    CHECK(renderer.DescribeTexture(retained->target).Value().sampling ==
          UiTextureSampling::AlphaMask);
    CHECK(renderer.DescribeTexture(blur->target).Value().sampling == UiTextureSampling::AlphaMask);
    CHECK(recorder.RenderTargetCount() == 3);
    // 안쪽 보관 표면은 감싸는 표면이 없어 다시 캡처하면 대상이 바뀐다(마스크가 감쌌다면 false).
    // 마스크는 그 handle을 복사해 그리므로 NeedsCapture가 거짓이어도 뒤이어 다시 캡처한다(10항).
    buffer.Clear();
    inner->capture = true;
    auto innerOnly = recorder.Record(root, 2, 100, 100, buffer);
    REQUIRE(innerOnly);
    CHECK(innerOnly.Value());
    REQUIRE(buffer.Passes().Size() == 3);
    CHECK(buffer.Passes()[0].target == inner->managed);
    CHECK(buffer.Passes()[2].target == mask->managed);
    inner->capture = false;
    // 바뀐 것이 없으면 pass가 없다. 호출자가 pass를 버렸다고 알리면 모두 다시 캡처한다.
    buffer.Clear();
    REQUIRE(recorder.Record(root, 3, 100, 100, buffer));
    CHECK(buffer.Passes().Size() == 0);
    recorder.InvalidateCaptures();
    REQUIRE(recorder.Record(root, 4, 100, 100, buffer));
    CHECK(buffer.Passes().Size() == 3);
    // 하한 이하 σ는 흐리지 않는다. 결과 타깃을 돌려주고 마스크를 넘긴다.
    buffer.Clear();
    mask->sigma = MinUiBlurSigma;
    mask->capture = true;
    REQUIRE(recorder.Record(root, 5, 100, 100, buffer));
    REQUIRE(buffer.Passes().Size() == 1);
    CHECK(buffer.Passes()[0].kind == UiSurfacePassKind::Retained);
    CHECK(mask->managed == buffer.Passes()[0].target);
    CHECK(recorder.RenderTargetCount() == 2);
    CHECK(renderer.LiveTextures() == 2);
}

// 머티리얼 값 읽기의 계약이다(Docs/Design/UiToolkit 41.11절 12항).
TEST(UiCore_MaterialValueRequests) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    auto material = renderer.CreateMaterial({});
    REQUIRE(material);
    Array<LinearColor> values(allocator);
    renderer.SetMaterialValue({}, ErrorCode::NotReady);
    auto request = renderer.RequestMaterialValues(material.Value(), 2, 3);
    REQUIRE(request);
    CHECK(renderer.TakeMaterialValues(request.Value(), values).Error() == ErrorCode::NotReady);
    CHECK(renderer.LiveMaterialValueRequests() == 1);
    renderer.SetMaterialValue({-0.5f, 2.0f, 0.25f, 1.0f});
    REQUIRE(renderer.TakeMaterialValues(request.Value(), values));
    CHECK(values.Size() == 6 && (values[5] == LinearColor{-0.5f, 2.0f, 0.25f, 1.0f}));
    CHECK(renderer.TakeMaterialValues(request.Value(), values).Error() == ErrorCode::NotFound);
    auto cancelled = renderer.RequestMaterialValues(material.Value(), 1, 1);
    REQUIRE(cancelled);
    renderer.CancelMaterialValues(cancelled.Value());
    CHECK(renderer.LiveMaterialValueRequests() == 0);
    CHECK(renderer.Statistics().materialValueRequests == 2);
}
