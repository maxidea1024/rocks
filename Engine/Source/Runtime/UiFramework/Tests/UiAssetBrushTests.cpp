#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/Overlay.h>

// 에셋 brush 계약 시험이다(Docs/Design/UiToolkit 41.16절 AB2): 가짜 해석기로 lease 수명(멱등
// 붙음·떨어져도 유지·소멸에 놓음), 늦게 단 해석기 재시도, Loading·Ready·Failed 그리기, Ready 뒤
// 다시 측정, 키 바꿈 동안 앞 그림, 동적 머티리얼 놓기, 해석기 먼저 부숨, 해석기 없음 Warning 한 번.
using namespace rocks;
using namespace rocks::ui;

namespace ui_asset_brush_tests_file {

constexpr UiAssetKey TextureKey{Guid{0xA1, 1}};
constexpr UiAssetKey MaterialKey{Guid{0xA2, 2}};
constexpr UiAssetKey OtherTextureKey{Guid{0xA3, 3}};
constexpr UiAssetKey BrokenKey{Guid{0xA4, 4}};
constexpr uint32 TextureWidth = 8;
constexpr uint32 TextureHeight = 4;
constexpr uint32 OtherTextureWidth = 12;
constexpr uint32 OtherTextureHeight = 6;
constexpr float MaterialImageSize = 16.0f;
constexpr Vec2 TextureSize{static_cast<float>(TextureWidth), static_cast<float>(TextureHeight)};
constexpr Vec2 OtherTextureSize{static_cast<float>(OtherTextureWidth),
                                static_cast<float>(OtherTextureHeight)};
constexpr float CanvasSize = 64.0f;

// 키마다 사용 수와 상태를 든 가짜 해석기다. 상태는 시험이 정한다(Set이 Revision을 올린다).
class FakeResolver final : public UiAssetResolver {
public:
    FakeResolver(Allocator& allocator, UiRenderer& renderer) noexcept
        : UiAssetResolver(allocator), allocator_(allocator), renderer_(renderer),
          entries_(allocator) {
    }

    ~FakeResolver() noexcept override {
        if (shutdownOnDestroy) {
            ShutdownLifetime();
        }
    }

    struct Entry {
        UiAssetKey key;
        uint32 uses = 0;
        uint32 acquires = 0;
        uint32 releases = 0;
        UiAssetState state;
    };

    void Set(UiAssetKey key, const UiAssetState& state) noexcept {
        if (Entry* entry = Lookup(key)) {
            entry->state = state;
            ++revision_;
        }
    }

    const Entry* Get(UiAssetKey key) const noexcept {
        for (const Entry& entry : entries_) {
            if (entry.key == key) {
                return &entry;
            }
        }

        return nullptr;
    }

    uint32 Uses(UiAssetKey key) const noexcept {
        const Entry* entry = Get(key);
        return entry ? entry->uses : 0;
    }

    uint32 Acquires(UiAssetKey key) const noexcept {
        const Entry* entry = Get(key);
        return entry ? entry->acquires : 0;
    }

    void Shutdown() noexcept {
        ShutdownLifetime();
    }

    // 상태를 바꾸지 않고 Revision만 올린다(다시 측정을 부른다).
    void Bump() noexcept {
        ++revision_;
    }

    // 참이면 OnAcquire가 OutOfMemory다.
    bool failAcquire = false;
    // 거짓이면 소멸자가 ShutdownLifetime을 부르지 않는다(기반 소멸자 경로).
    bool shutdownOnDestroy = true;

    UiAssetState Find(UiAssetKey key) const noexcept override {
        UiAssetState state;
        state.status = UiAssetStatus::Failed;
        if (IsShutDown()) {
            state.error = ErrorCode::Destroyed;
            return state;
        }

        const Entry* entry = Get(key);
        if (!entry || entry->uses == 0) {
            state.error = ErrorCode::NotFound;
            return state;
        }

        return entry->state;
    }

    Result<SharedPtr<MaterialBrush>> CreateDynamicMaterial(UiAssetKey key) noexcept override {
        using ResultType = Result<SharedPtr<MaterialBrush>>;
        const UiAssetState state = Find(key);
        if (state.status == UiAssetStatus::Loading) {
            return ResultType::Failure(ErrorCode::NotReady);
        }

        if (state.status == UiAssetStatus::Failed) {
            return ResultType::Failure(state.error == ErrorCode::NotFound ||
                                               state.error == ErrorCode::Destroyed
                                           ? state.error
                                           : ErrorCode::InvalidArgument);
        }

        if (state.kind != UiAssetKind::Material) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }

        return MaterialBrush::TryCreate(renderer_, UiMaterialDesc{}, allocator_);
    }

    uint64 Revision() const noexcept override {
        return revision_;
    }

protected:
    Result<void> OnAcquire(UiAssetKey key) noexcept override {
        if (failAcquire) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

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
            ++entry->releases;
        }
    }

private:
    Entry* Lookup(UiAssetKey key) noexcept {
        for (Entry& entry : entries_) {
            if (entry.key == key) {
                return &entry;
            }
        }

        return nullptr;
    }

    Allocator& allocator_;
    UiRenderer& renderer_;
    Array<Entry> entries_;
    uint64 revision_ = 1;
};

// Image Warning을 센다(이 범위 동안 Log::*가 여기로 간다).
struct ImageWarnings {
    ImageWarnings() noexcept : logs(logAllocator, Config()), installed(logs) {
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
        return sink.image;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning && event.category == "UiFramework.Image") {
                ++image;
            }

            return Result<void>::Success();
        }

        uint32 image = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// Null 렌더러·가짜 해석기·Application과 텍스처 둘·머티리얼 하나다.
struct Bench {
    Bench() noexcept : renderer(allocator), resolver(allocator, renderer), app(allocator) {
    }

    bool Build() noexcept {
        const uint8 firstPixels[TextureWidth * TextureHeight * 4]{};
        const uint8 secondPixels[OtherTextureWidth * OtherTextureHeight * 4]{};
        auto first =
            renderer.CreateTexture({.width = TextureWidth, .height = TextureHeight}, firstPixels);
        auto second = renderer.CreateTexture(
            {.width = OtherTextureWidth, .height = OtherTextureHeight}, secondPixels);
        auto material = renderer.CreateMaterial(UiMaterialDesc{});
        if (!first || !second || !material) {
            return false;
        }

        texture = first.Value();
        otherTexture = second.Value();
        this->material = material.Value();
        return true;
    }

    UiAssetState ReadyTexture(UiTextureId id, uint32 width, uint32 height) const noexcept {
        UiAssetState state;
        state.status = UiAssetStatus::Ready;
        state.kind = UiAssetKind::Texture;
        state.texture = id;
        state.size = {static_cast<float>(width), static_cast<float>(height)};
        return state;
    }

    UiAssetState ReadyMaterial() const noexcept {
        UiAssetState state;
        state.status = UiAssetStatus::Ready;
        state.kind = UiAssetKind::Material;
        state.material = material;
        return state;
    }

    static UiAssetState Failed(ErrorCode error) noexcept {
        UiAssetState state;
        state.status = UiAssetStatus::Failed;
        state.error = error;
        return state;
    }

    // 한 프레임을 그려 상자 목록을 준다(실패하면 null).
    const PaintList* Paint() noexcept {
        auto painted = app.UpdatePaintCache(Geometry::Root({CanvasSize, CanvasSize}, {}), 1);
        return painted ? &painted.Value()->List() : nullptr;
    }

    SystemAllocator allocator;
    NullUiRenderer renderer;
    FakeResolver resolver;
    Application app;
    UiTextureId texture = NoUiTexture;
    UiTextureId otherTexture = NoUiTexture;
    UiMaterialId material = NoUiMaterial;
};

// 붙을 때 lease를 얻고(멱등), Loading은 그리지 않다가 Ready가 되면 다시 재서 텍스처 크기로
// 그린다. 떨어져도 lease를 쥐고, 소멸이 놓는다. mode None은 Image로 그린다.
TEST(UiFramework_ImageAssetBrushTexture) {
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    CHECK(bench.app.GetAssetResolver() == &bench.resolver);
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    CHECK(image.Value()->GetBrush().mode == BrushMode::None);

    // 붙기 전에는 얻지 않는다.
    image.Value()->SetAssetBrush(TextureKey);
    CHECK(image.Value()->GetAssetBrush() == TextureKey);
    CHECK(bench.resolver.Acquires(TextureKey) == 0);
    CHECK(image.Value()->GetAssetState().error == ErrorCode::NotFound);

    bench.app.SetRoot(image.Value());
    CHECK(bench.resolver.Acquires(TextureKey) == 1);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Boxes().Size() == 0);
    CHECK(image.Value()->GetDesiredSize() == Vec2{});

    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);
    CHECK(image.Value()->GetDesiredSize() == TextureSize);

    // 다시 붙어도 같은 lease다(멱등). 떨어진 동안에도 쥔다.
    auto other = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(other);
    bench.app.SetRoot(other.Value());
    CHECK(bench.resolver.Uses(TextureKey) == 1);
    bench.app.SetRoot(image.Value());
    CHECK(bench.resolver.Acquires(TextureKey) == 1);
    CHECK(bench.resolver.Uses(TextureKey) == 1);

    // brush imageSize가 있으면 그것이 크기다.
    Brush sized;
    sized.imageSize = {3, 5};
    REQUIRE(image.Value()->SetBrush(sized));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(image.Value()->GetDesiredSize() == sized.imageSize);

    bench.app.SetRoot(other.Value());
    image.Value().Reset();
    CHECK(bench.resolver.Uses(TextureKey) == 0);
    CHECK(bench.resolver.Get(TextureKey)->releases == 1);
}

// 해석기 없는 호스트는 Warning 한 번이고 그리지 않는다. 해석기를 늦게 달면 다음 측정에서 얻는다.
TEST(UiFramework_ImageAssetBrushLateResolver) {
    ImageWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(TextureKey);
    bench.app.SetRoot(image.Value());
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Boxes().Size() == 0);
    REQUIRE(bench.Paint() != nullptr);
    CHECK(warnings.Count() == 1);

    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    REQUIRE(bench.Paint() != nullptr);
    CHECK(bench.resolver.Acquires(TextureKey) == 1);
    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);
    CHECK(warnings.Count() == 1);

    // 해석기를 떼도 쥔 lease로 그린다(종료 과정 — Warning 없음).
    REQUIRE(bench.app.SetAssetResolver(nullptr));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Boxes().Size() == 1);
    CHECK(warnings.Count() == 1);
}

// 키를 바꾸면 새 키가 Ready·Failed가 될 때까지 앞 그림과 lease를 유지하고, 그 뒤 앞 lease를
// 놓는다. 앞 키로 되돌아오면 읽던 lease만 놓고, null 키는 바로 모두 놓는다.
TEST(UiFramework_ImageAssetBrushKeySwitch) {
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(TextureKey);
    bench.app.SetRoot(image.Value());
    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    REQUIRE(bench.Paint() != nullptr);

    // 다른 텍스처로 바꾸는 동안은 앞 그림이다.
    image.Value()->SetAssetBrush(OtherTextureKey);
    CHECK(bench.resolver.Uses(OtherTextureKey) == 1);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);
    CHECK(bench.resolver.Uses(TextureKey) == 1);

    bench.resolver.Set(OtherTextureKey, bench.ReadyTexture(bench.otherTexture, OtherTextureWidth,
                                                           OtherTextureHeight));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.otherTexture);
    CHECK(image.Value()->GetDesiredSize() == OtherTextureSize);
    CHECK(bench.resolver.Uses(TextureKey) == 0);

    // 바꾸다가 앞 키로 되돌아오면 읽던 lease만 놓는다(TextureKey를 다시 읽는 중으로 둔다).
    bench.resolver.Set(TextureKey, {});
    image.Value()->SetAssetBrush(TextureKey);
    CHECK(bench.resolver.Uses(TextureKey) == 1);
    CHECK(image.Value()->GetAssetState().texture == bench.otherTexture);
    image.Value()->SetAssetBrush(OtherTextureKey);
    CHECK(bench.resolver.Uses(TextureKey) == 0);
    CHECK(bench.resolver.Uses(OtherTextureKey) == 1);

    // Failed가 되면 옮기고 그리지 않는다.
    image.Value()->SetAssetBrush(BrokenKey);
    bench.resolver.Set(BrokenKey, Bench::Failed(ErrorCode::NotFound));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Boxes().Size() == 0);
    CHECK(image.Value()->GetAssetState().status == UiAssetStatus::Failed);
    CHECK(bench.resolver.Uses(OtherTextureKey) == 0);
    CHECK(image.Value()->GetDesiredSize() == Vec2{});

    // null 키는 바로 놓는다.
    image.Value()->SetAssetBrush({});
    CHECK(bench.resolver.Uses(BrokenKey) == 0);
}

// 머티리얼 에셋은 brush material로 그리고, GetDynamicMaterial이 동적 인스턴스를 끼운다. 키를 바꾸면
// 새 키가 옮겨질 때 그것을 놓는다. 오류: 키 없음·텍스처 InvalidArgument, 읽는 중 NotReady.
TEST(UiFramework_ImageAssetBrushDynamicMaterial) {
    Bench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    auto none = image.Value()->GetDynamicMaterial();
    REQUIRE(!none);
    CHECK(none.Error() == ErrorCode::InvalidArgument);

    Brush sized;
    sized.mode = BrushMode::None;
    sized.imageSize = {MaterialImageSize, MaterialImageSize};
    REQUIRE(image.Value()->SetBrush(sized));
    image.Value()->SetAssetBrush(MaterialKey);
    bench.app.SetRoot(image.Value());
    auto loading = image.Value()->GetDynamicMaterial();
    REQUIRE(!loading);
    CHECK(loading.Error() == ErrorCode::NotReady);

    bench.resolver.Set(MaterialKey, bench.ReadyMaterial());
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].material == bench.material);
    CHECK(image.Value()->GetDesiredSize() == sized.imageSize);

    const usize before = bench.renderer.LiveMaterials();
    auto dynamic = image.Value()->GetDynamicMaterial();
    REQUIRE(dynamic);
    CHECK(bench.renderer.LiveMaterials() == before + 1);
    const UiMaterialId dynamicId = dynamic.Value()->Id();
    auto again = image.Value()->GetDynamicMaterial();
    REQUIRE(again);
    CHECK(again.Value().Get() == dynamic.Value().Get());
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].material == dynamicId);
    dynamic.Value().Reset();
    again.Value().Reset();

    // 텍스처 키로 바꾸는 동안은 동적 머티리얼로 그리고, 옮기면 놓는다.
    image.Value()->SetAssetBrush(TextureKey);
    auto switching = image.Value()->GetDynamicMaterial();
    REQUIRE(switching);
    switching.Value().Reset();
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].material == dynamicId);
    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);
    CHECK(list->Boxes()[0].material == NoUiMaterial);
    CHECK(!image.Value()->GetMaterialBrush());
    CHECK(bench.renderer.LiveMaterials() == before);
    CHECK(bench.resolver.Uses(MaterialKey) == 0);

    auto texture = image.Value()->GetDynamicMaterial();
    REQUIRE(!texture);
    CHECK(texture.Error() == ErrorCode::InvalidArgument);
}

// 해석기가 먼저 부서지면(Shutdown) lease는 무동작이고 상태는 Failed(Destroyed)다. 이후 Acquire는
// Destroyed, null 키는 InvalidArgument다.
TEST(UiFramework_ImageAssetBrushResolverFirst) {
    Bench bench;
    REQUIRE(bench.Build());
    auto nullKey = bench.resolver.Acquire({});
    REQUIRE(!nullKey);
    CHECK(nullKey.Error() == ErrorCode::InvalidArgument);

    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(TextureKey);
    bench.app.SetRoot(image.Value());
    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    REQUIRE(bench.Paint() != nullptr);

    auto lease = bench.resolver.Acquire(TextureKey);
    REQUIRE(lease);
    CHECK(lease.Value().IsHeld() && lease.Value().IsResolverAlive());
    CHECK(bench.resolver.Uses(TextureKey) == 2);
    UiAssetLease moved = Move(lease.Value());
    CHECK(!lease.Value().IsHeld());
    moved.Release();
    CHECK(bench.resolver.Uses(TextureKey) == 1);

    REQUIRE(bench.app.SetAssetResolver(nullptr));
    bench.resolver.Shutdown();
    CHECK(image.Value()->GetAssetState().error == ErrorCode::Destroyed);
    auto late = bench.resolver.Acquire(TextureKey);
    REQUIRE(!late);
    CHECK(late.Error() == ErrorCode::Destroyed);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(list->Boxes().Size() == 0);
    auto dynamic = image.Value()->GetDynamicMaterial();
    REQUIRE(!dynamic);
    CHECK(dynamic.Error() == ErrorCode::Destroyed);

    // 남은 lease 소멸은 무동작이다(사용 수가 그대로).
    image.Value()->SetAssetBrush({});
    CHECK(bench.resolver.Uses(TextureKey) == 1);
}

// 같은 키를 그리는 중에 호스트 해석기를 바꾸면 새 해석기가 Ready가 될 때까지 옛 그림을 유지한다.
// 붙은 Application 수를 센다.
TEST(UiFramework_ImageAssetBrushResolverSwap) {
    Bench bench;
    REQUIRE(bench.Build());
    FakeResolver second(bench.allocator, bench.renderer);
    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    CHECK(bench.resolver.AttachedHostCount() == 1);
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(TextureKey);
    bench.app.SetRoot(image.Value());
    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    REQUIRE(bench.Paint() != nullptr);

    REQUIRE(bench.app.SetAssetResolver(&second));
    CHECK(bench.resolver.AttachedHostCount() == 0);
    CHECK(second.AttachedHostCount() == 1);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(second.Uses(TextureKey) == 1);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);
    CHECK(bench.resolver.Uses(TextureKey) == 1);

    second.Set(TextureKey,
               bench.ReadyTexture(bench.otherTexture, OtherTextureWidth, OtherTextureHeight));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.otherTexture);
    CHECK(bench.resolver.Uses(TextureKey) == 0);

    // Application 소멸이 붙은 수를 내린다.
    bench.app.SetRoot({});
    image.Value().Reset();
    {
        Application other(bench.allocator);
        REQUIRE(other.SetAssetResolver(&second));
        CHECK(second.AttachedHostCount() == 2);
    }

    CHECK(second.AttachedHostCount() == 1);
    REQUIRE(bench.app.SetAssetResolver(nullptr));
    CHECK(second.AttachedHostCount() == 0);
}

// 해석기를 뗀 채 다른 키로 바꾸면 앞 그림을 그리되 Warning을 한 번 남긴다. 앞 키로 되돌아올 때 그
// lease의 해석기가 죽었으면 호스트 해석기에서 다시 얻는다.
TEST(UiFramework_ImageAssetBrushDetachedSwitch) {
    ImageWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    FakeResolver second(bench.allocator, bench.renderer);
    REQUIRE(bench.app.SetAssetResolver(&bench.resolver));
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(TextureKey);
    bench.app.SetRoot(image.Value());
    bench.resolver.Set(TextureKey, bench.ReadyTexture(bench.texture, TextureWidth, TextureHeight));
    REQUIRE(bench.Paint() != nullptr);

    REQUIRE(bench.app.SetAssetResolver(nullptr));
    REQUIRE(bench.Paint() != nullptr);
    CHECK(warnings.Count() == 0);
    image.Value()->SetAssetBrush(OtherTextureKey);
    const PaintList* list = bench.Paint();
    REQUIRE(list != nullptr);
    CHECK(warnings.Count() == 1);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.texture);

    // 앞 키의 해석기가 죽은 뒤 되돌아오면 지금 호스트 해석기에서 얻는다.
    REQUIRE(bench.app.SetAssetResolver(&second));
    bench.resolver.Shutdown();
    image.Value()->SetAssetBrush(TextureKey);
    CHECK(second.Uses(TextureKey) == 1);
    second.Set(TextureKey,
               bench.ReadyTexture(bench.otherTexture, OtherTextureWidth, OtherTextureHeight));
    list = bench.Paint();
    REQUIRE(list != nullptr);
    REQUIRE(list->Boxes().Size() == 1);
    CHECK(list->Boxes()[0].resource == bench.otherTexture);
    REQUIRE(bench.app.SetAssetResolver(nullptr));
}

// lease 얻기 실패는 Warning 한 번이고, 다음 Revision의 다시 측정에서 다시 얻는다. 소멸자가
// ShutdownLifetime을 부르지 않는 해석기도 기반 소멸자가 남은 lease를 무동작으로 만든다.
TEST(UiFramework_ImageAssetBrushAcquireRetry) {
    ImageWarnings warnings;
    REQUIRE(warnings.started);
    Bench bench;
    REQUIRE(bench.Build());
    auto resolver =
        UniquePtr<FakeResolver>::TryMake(bench.allocator, bench.allocator, bench.renderer);
    REQUIRE(resolver);
    FakeResolver& fake = *resolver.Value();
    fake.failAcquire = true;
    fake.shutdownOnDestroy = false;
    REQUIRE(bench.app.SetAssetResolver(&fake));
    auto image = SharedPtr<Image>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(TextureKey);
    bench.app.SetRoot(image.Value());
    REQUIRE(bench.Paint() != nullptr);
    fake.Bump();
    REQUIRE(bench.Paint() != nullptr);
    CHECK(warnings.Count() == 1);
    CHECK(fake.Acquires(TextureKey) == 0);

    fake.failAcquire = false;
    fake.Bump();
    REQUIRE(bench.Paint() != nullptr);
    CHECK(fake.Acquires(TextureKey) == 1);

    REQUIRE(bench.app.SetAssetResolver(nullptr));
    resolver.Value().Reset();
    CHECK(image.Value()->GetAssetState().error == ErrorCode::Destroyed);
    image.Value()->SetAssetBrush({});
    CHECK(warnings.Count() == 1);
}

} // namespace ui_asset_brush_tests_file
