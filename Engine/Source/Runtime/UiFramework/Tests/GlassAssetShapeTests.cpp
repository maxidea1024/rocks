#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Effects/GlassSurface.h>

// 텍스처 에셋 거리장 유리 모양 시험이다(Docs/Design/UiToolkit 43.8절 16 — LQ4d1): fieldTexture가
// 여백을 뺀 안쪽 uv·배율·spread로 기록되고 잘못된 값·출처 둘은 거부한다. GlassSurface는 모양 에셋
// lease로 읽고, 읽는 중·거리장 아님·해석기 없음이면 그리지 않는다(뒤 둘은 Warning 한 번). 화소는
// UiDemo self-test(VerifyGlassAsset)가 본다.
using namespace rocks;
using namespace rocks::ui;

namespace glass_asset_shape_tests_file {

constexpr UiAssetKey DropKey{Guid{0xD1, 1}};
constexpr UiAssetKey PlainKey{Guid{0xD2, 2}};
constexpr uint32 DropSpread = 4;
constexpr Vec2 DropContent{16, 8};
constexpr uint32 FieldTextureWidth = 24;
constexpr uint32 FieldTextureHeight = 16;
constexpr float GlassCanvasSize = 64.0f;

// 키마다 사용 수와 상태를 든 가짜 해석기다(Set이 Revision을 올린다).
class GlassShapeResolver final : public UiAssetResolver {
public:
    explicit GlassShapeResolver(Allocator& allocator) noexcept
        : UiAssetResolver(allocator), entries_(allocator) {
    }

    ~GlassShapeResolver() noexcept override {
        ShutdownLifetime();
    }

    struct Entry {
        UiAssetKey key;
        uint32 uses = 0;
        uint32 acquires = 0;
        UiAssetState state;
    };

    void Set(UiAssetKey key, const UiAssetState& state) noexcept {
        if (Entry* entry = Lookup(key)) {
            entry->state = state;
            ++revision_;
        }
    }

    uint32 Uses(UiAssetKey key) const noexcept {
        const Entry* entry = Get(key);
        return entry ? entry->uses : 0;
    }

    uint32 Acquires(UiAssetKey key) const noexcept {
        const Entry* entry = Get(key);
        return entry ? entry->acquires : 0;
    }

    UiAssetState Find(UiAssetKey key) const noexcept override {
        const Entry* entry = Get(key);
        if (!entry || entry->uses == 0) {
            UiAssetState state;
            state.status = UiAssetStatus::Failed;
            state.error = ErrorCode::NotFound;
            return state;
        }

        return entry->state;
    }

    Result<SharedPtr<MaterialBrush>> CreateDynamicMaterial(UiAssetKey) noexcept override {
        return Result<SharedPtr<MaterialBrush>>::Failure(ErrorCode::InvalidArgument);
    }

    uint64 Revision() const noexcept override {
        return revision_;
    }

protected:
    Result<void> OnAcquire(UiAssetKey key) noexcept override {
        Entry* entry = Lookup(key);
        if (!entry) {
            Entry made;
            made.key = key;
            if (auto added = entries_.TryPushBack(made); !added) {
                return added;
            }

            entry = &entries_.Last();
        }

        ++entry->uses;
        ++entry->acquires;
        return Result<void>::Success();
    }

    void OnRelease(UiAssetKey key) noexcept override {
        if (Entry* entry = Lookup(key)) {
            --entry->uses;
        }
    }

private:
    const Entry* Get(UiAssetKey key) const noexcept {
        for (const Entry& entry : entries_) {
            if (entry.key == key) {
                return &entry;
            }
        }

        return nullptr;
    }

    Entry* Lookup(UiAssetKey key) noexcept {
        return const_cast<Entry*>(Get(key));
    }

    Array<Entry> entries_;
    uint64 revision_ = 1;
};

// UiFramework.Glass Warning을 센다(이 범위 동안 Log::*가 여기로 간다).
struct GlassShapeWarnings {
    GlassShapeWarnings() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return sink.glass;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning && event.category == "UiFramework.Glass") {
                ++glass;
            }

            return Result<void>::Success();
        }

        uint32 glass = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// Null 렌더러·가짜 해석기·Application과 거리장 텍스처 하나다.
struct GlassShapeBench {
    GlassShapeBench() noexcept : renderer(allocator), resolver(allocator), app(allocator) {
    }

    bool Build() noexcept {
        const uint8 pixels[FieldTextureWidth * FieldTextureHeight * 4]{};
        auto made = renderer.CreateTexture(
            {.width = FieldTextureWidth, .height = FieldTextureHeight}, pixels);
        if (!made) {
            return false;
        }

        texture = made.Value();
        return true;
    }

    UiAssetState ReadyTexture(uint32 spread) const noexcept {
        UiAssetState state;
        state.status = UiAssetStatus::Ready;
        state.kind = UiAssetKind::Texture;
        state.texture = texture;
        state.size = {static_cast<float>(FieldTextureWidth),
                      static_cast<float>(FieldTextureHeight)};
        if (spread != 0) {
            state.distanceField = {.spread = spread, .contentSize = DropContent};
        }

        return state;
    }

    // 한 프레임을 그려 그리기 목록을 준다(실패하면 null).
    const PaintList* Paint() noexcept {
        auto painted =
            app.UpdatePaintCache(Geometry::Root({GlassCanvasSize, GlassCanvasSize}, {}), 1);
        return painted ? &painted.Value()->List() : nullptr;
    }

    SystemAllocator allocator;
    NullUiRenderer renderer;
    GlassShapeResolver resolver;
    Application app;
    UiTextureId texture = NoUiTexture;
};

GlassPaint TextureGlass(UiTextureId texture, Vec2 content, float spread) noexcept {
    GlassPaint glass;
    glass.shape.fieldTexture = {.texture = texture, .contentSize = content, .spreadPixels = spread};
    return glass;
}

} // namespace glass_asset_shape_tests_file

using namespace glass_asset_shape_tests_file;

// 텍스처 거리장은 여백을 뺀 안쪽 uv·(rect / 그림) 평균 배율·쿠킹 spread로 기록된다. resolver를
// 부르지 않는다.
TEST(UiFramework_GlassTextureShapeRecordsField) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const UiTextureId texture{0, 7};
    // 그림 100 x 50·spread 10이면 텍스처는 120 x 70이다. rect 200 x 100은 두 축 모두 2배다.
    REQUIRE(
        list.TryAddGlass(Geometry::Root({200, 100}, {}), TextureGlass(texture, {100, 50}, 10), 0));
    REQUIRE(list.Glass().Size() == 1);
    const GlassShapeField& field = list.Glass()[0].shape.field;
    CHECK(field.resource == texture);
    CHECK(field.uv ==
          Box2<float>({10.0f / 120.0f, 10.0f / 70.0f}, {110.0f / 120.0f, 60.0f / 70.0f}));
    CHECK(field.distanceScale == Vec2(2.0f, 2.0f));
    CHECK(field.spreadPixels == 10.0f);

    // 축마다 배율이 다르면 따로 싣는다(가로 1, 세로 3 — 43.10절 7).
    REQUIRE(
        list.TryAddGlass(Geometry::Root({100, 150}, {}), TextureGlass(texture, {100, 50}, 10), 0));
    CHECK(list.Glass()[1].shape.field.distanceScale == Vec2(1.0f, 3.0f));
}

// 출처 둘·반경·그림 크기·spread가 잘못되면 InvalidArgument이고 목록은 그대로다.
TEST(UiFramework_GlassTextureShapeRejects) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry geometry = Geometry::Root({40, 40}, {});
    const UiTextureId texture{0, 7};
    GlassPaint both = TextureGlass(texture, {16, 16}, 4);
    both.shape.fieldImage = VectorImageKey::FromPath("Test/Star");
    CHECK(list.TryAddGlass(geometry, both, 0).Error() == ErrorCode::InvalidArgument);
    GlassPaint rounded = TextureGlass(texture, {16, 16}, 4);
    rounded.shape.cornerRadius = {2, 0, 0, 0};
    CHECK(list.TryAddGlass(geometry, rounded, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(list.TryAddGlass(geometry, TextureGlass(texture, {0, 16}, 4), 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list.TryAddGlass(geometry, TextureGlass(texture, {16, -1}, 4), 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list.TryAddGlass(geometry, TextureGlass(texture, {16, 16}, 0), 0).Error() ==
          ErrorCode::InvalidArgument);
    // float 최댓값의 두 배는 +Inf다(IEEE-754).
    const float infinite = NumericLimits<float>::Max() * 2.0f;
    CHECK(list.TryAddGlass(geometry, TextureGlass(texture, {16, 16}, infinite), 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(list.Boxes().IsEmpty() && list.Glass().IsEmpty());
}

// 모양 에셋은 붙을 때 lease를 얻고, 읽는 중은 그리지 않다가 Ready 거리장이 되면 반경 0·그 텍스처로
// 그린다. 거리장이 아닌 텍스처는 Warning 한 번이고 그리지 않는다. 모양 이미지를 넣으면 lease를
// 놓는다.
TEST(UiFramework_GlassSurfaceShapeAssetDraws) {
    GlassShapeWarnings warnings;
    REQUIRE(warnings.started);
    GlassShapeBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    auto glass = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(glass);
    REQUIRE(glass.Value()->SetCornerRadius({6, 6, 6, 6}));
    CHECK(glass.Value()->SetShapeAsset(UiAssetKey{}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(glass.Value()->SetShapeAsset(DropKey));
    CHECK(glass.Value()->GetShapeAsset() == DropKey);
    CHECK(glass.Value()->GetShapeAssetState().error == ErrorCode::NotFound);

    bench.app.SetRoot(glass.Value());
    CHECK(bench.resolver.Acquires(DropKey) == 1);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Glass().IsEmpty());

    bench.resolver.Set(DropKey, bench.ReadyTexture(DropSpread));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Glass().Size() == 1);
    const GlassShape& shape = list->Glass()[0].shape;
    CHECK(shape.cornerRadius == Vec4{});
    CHECK(shape.fieldTexture.texture == bench.texture);
    CHECK(shape.fieldTexture.contentSize == DropContent);
    CHECK(shape.fieldTexture.spreadPixels == static_cast<float>(DropSpread));
    CHECK(shape.field.resource == bench.texture);
    CHECK(bench.resolver.Acquires(DropKey) == 1);
    CHECK(warnings.Count() == 0);

    // 거리장이 아닌 텍스처는 그리지 않고 Warning 한 번이다.
    bench.resolver.Set(DropKey, bench.ReadyTexture(0));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Glass().IsEmpty());
    bench.resolver.Set(DropKey, bench.ReadyTexture(0));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(warnings.Count() == 1);

    // 모양 이미지를 넣으면 에셋을 놓고(출처 하나), 에셋을 다시 넣으면 이미지를 지운다.
    REQUIRE(glass.Value()->SetShapeImage(VectorImageKey::FromPath("Test/Star")));
    CHECK(glass.Value()->GetShapeAsset().IsNull());
    CHECK(bench.resolver.Uses(DropKey) == 0);
    REQUIRE(glass.Value()->SetShapeAsset(PlainKey));
    CHECK(glass.Value()->GetShapeImage().IsNull());
    CHECK(bench.resolver.Uses(PlainKey) == 1);
    glass.Value()->ClearShapeAsset();
    CHECK(bench.resolver.Uses(PlainKey) == 0);
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Glass().Size() == 1);
    const Vec4 restoredRadius{6, 6, 6, 6};
    CHECK(list->Glass()[0].shape.cornerRadius == restoredRadius);

    // 출처를 둘 다 주면 만들기가 거부한다.
    auto conflicted = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(conflicted);
    GlassSurface::Args args;
    args.shapeImage = VectorImageKey::FromPath("Test/Star");
    args.shapeAsset = DropKey;
    CHECK(conflicted.Value()->Construct(Move(args)).Error() == ErrorCode::InvalidArgument);
    bench.app.SetRoot({});
}

// 해석기 없는 호스트는 Warning 한 번이고 그리지 않는다. 해석기를 늦게 달면 다음 측정에서 얻는다.
// 그 뒤 거리장이 아닌 텍스처는 원인이 달라 다시 Warning 한 번이다(43.10절 10).
TEST(UiFramework_GlassSurfaceShapeAssetLateResolver) {
    GlassShapeWarnings warnings;
    REQUIRE(warnings.started);
    GlassShapeBench bench;
    REQUIRE(bench.Build());
    auto glass = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(glass);
    REQUIRE(glass.Value()->SetShapeAsset(DropKey));
    bench.app.SetRoot(glass.Value());
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Glass().IsEmpty());
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(warnings.Count() == 1);

    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    bench.resolver.Set(DropKey, bench.ReadyTexture(DropSpread));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(bench.resolver.Acquires(DropKey) == 1);
    bench.resolver.Set(DropKey, bench.ReadyTexture(DropSpread));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Glass().Size() == 1);
    CHECK(list->Glass()[0].shape.field.resource == bench.texture);
    CHECK(warnings.Count() == 1);

    bench.resolver.Set(DropKey, bench.ReadyTexture(0));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Glass().IsEmpty());
    bench.resolver.Set(DropKey, bench.ReadyTexture(0));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(warnings.Count() == 2);
    REQUIRE(bench.app.SetAssetResolver(nullptr));
    bench.app.SetRoot({});
}

// 벡터 resolver가 없는 Application에서 모양 이미지 유리는 Warning 한 번 뒤 자기만 그리지 않고
// 그리기는 성공한다. 키가 바뀌면 다시 한 번 알린다(43.10절 11).
TEST(UiFramework_GlassSurfaceShapeImageFailureWarnsOnce) {
    GlassShapeWarnings warnings;
    REQUIRE(warnings.started);
    GlassShapeBench bench;
    auto glass = SharedPtr<GlassSurface>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(glass);
    REQUIRE(glass.Value()->SetShapeImage(VectorImageKey::FromPath("Test/Star")));
    bench.app.SetRoot(glass.Value());
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Glass().IsEmpty());
    glass.Value()->InvalidatePaint();
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(warnings.Count() == 1);

    REQUIRE(glass.Value()->SetShapeImage(VectorImageKey::FromPath("Test/Drop")));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Glass().IsEmpty());
    CHECK(warnings.Count() == 2);
    bench.app.SetRoot({});
}
