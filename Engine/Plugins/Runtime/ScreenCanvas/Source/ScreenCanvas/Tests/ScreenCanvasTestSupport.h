#pragma once

#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScreenCanvas/Private/ScreenCanvasCVars.h>
#include <ScreenCanvas/Private/ScreenCanvasTarget.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <TestSupport/Test.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiWorld/UiAssetBrushes.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/ScreenDrawContext.h>
#include <UiWorld/Tests/DebugTextTestSupport.h>
#include <UiWorld/Tests/IdleViewportHost.h>

// 화면에 바로 그리기 시험의 환경이다(Docs/Design/ScreenCanvas 10장). 화면은 200×100 픽셀이고, 깊이
// ViewDepth에서 월드 1 cm가 1 픽셀이다.
namespace rocks::screen_canvas_tests {

using ui::debug_text_layer_tests::At;
using ui::debug_text_layer_tests::LayerShaper;
using ui::debug_text_layer_tests::LayerView;
using ui::debug_text_layer_tests::ViewHeight;
using ui::debug_text_layer_tests::ViewWidth;

inline constexpr LinearColor Red{1.0f, 0.0f, 0.0f, 1.0f};
inline constexpr LinearColor Blue{0.0f, 0.0f, 1.0f, 1.0f};
inline constexpr AssetId TextureAsset{{1, 1}};
inline constexpr AssetId MaterialAsset{{2, 2}};

// 게임처럼 이 스레드에 설정 문맥을 묶는다. 플레이어의 화면을 그리는 환경이 맨 앞에 둔다.
struct CanvasSettings {
    CanvasSettings() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, SettingsContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(RegisterScreenCanvasCVars(*config));
        REQUIRE(config->Sync());
    }

    ~CanvasSettings() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    CanvasSettings(const CanvasSettings&) = delete;
    CanvasSettings& operator=(const CanvasSettings&) = delete;

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    static constexpr ContextId SettingsContext{0x53434346, 1};

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// 머티리얼 하나를 빼면 모두 텍스처인 해석기다. ready 전에는 읽는 중이다.
class CanvasAssets final : public ui::UiAssetResolver {
public:
    using UiAssetResolver::UiAssetResolver;

    ~CanvasAssets() noexcept override {
        ShutdownLifetime();
    }

    ui::UiAssetState Find(ui::UiAssetKey key) const noexcept override {
        ui::UiAssetState state;
        if (failed) {
            state.status = ui::UiAssetStatus::Failed;
            state.error = ErrorCode::NotFound;
        } else if (ready) {
            state.status = ui::UiAssetStatus::Ready;
            const bool texture =
                !(key.id == MaterialAsset.value) && ui::RuntimeMaterialOf(key).IsNull();
            state.kind = texture ? ui::UiAssetKind::Texture : ui::UiAssetKind::Material;
            state.texture = key.id == TextureAsset.value ? ui::UiTextureId{5, 1}
                            : texture                    ? ui::UiTextureId{7, 1}
                                                         : ui::NoUiTexture;
            state.material = texture ? ui::NoUiMaterial : ui::UiMaterialId{6, 1};
            state.size = texture ? Vec2(32.0f, 16.0f) : Vec2{};
        }

        return state;
    }

    Result<SharedPtr<ui::MaterialBrush>> CreateDynamicMaterial(ui::UiAssetKey) noexcept override {
        return Result<SharedPtr<ui::MaterialBrush>>::Failure(ErrorCode::Unsupported);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    bool ready = true;
    bool failed = false;
    uint32 acquired = 0;
    uint32 released = 0;

protected:
    Result<void> OnAcquire(ui::UiAssetKey) noexcept override {
        ++acquired;
        return Result<void>::Success();
    }

    void OnRelease(ui::UiAssetKey) noexcept override {
        ++released;
    }
};

// 창도 World도 없이 기록만 보는 canvas다. 이 플레이어의 화면은 창의 (200, 0)에서 시작한다.
struct CanvasBench {
    CanvasBench() noexcept
        : viewport(allocator, host), list(allocator), labels(allocator, ui::LabelSharing::PerFrame),
          images(allocator), fonts(allocator), assets(allocator), context{viewport, {}, 1, {}, {}},
          target{context.view, list, labels, images, fonts, 2.0f, {}, 1} {
        const ui::DebugTextView screen = LayerView();
        context.view.viewProjection = screen.viewProjection;
        context.view.rectMin = Vec2(ViewWidth, 0.0f);
        context.view.rectSize = screen.rectSize;
        auto made = SharedPtr<LayerShaper>::TryMake(allocator, allocator);
        REQUIRE(made);
        shaper = made.Value();
        labels.SetTextShaper(shaper);
        REQUIRE(labels.Begin());
        images.Begin(&assets);
    }

    Span<const ui::PaintBox> Boxes() const noexcept {
        return list.Boxes();
    }

    // index번째 기록이 이 플레이어의 화면에서 차지하는 자리다.
    Box2<float> RectAt(usize index) const noexcept {
        const auto bounds = list.Boxes()[index].geometry.WindowBounds();
        CHECK(bounds);
        return bounds ? Box2<float>(bounds.Value().min - context.view.rectMin,
                                    bounds.Value().max - context.view.rectMin)
                      : Box2<float>{};
    }

    SystemAllocator allocator;
    IdleViewportHost host;
    GameViewportUi viewport;
    ui::PaintList list;
    ui::ShapedLabelPool labels;
    ScreenCanvasImages images;
    ScreenCanvasFonts fonts;
    CanvasAssets assets;
    SharedPtr<LayerShaper> shaper;
    ui::ScreenDrawContext context;
    ScreenCanvasTarget target;
};

inline bool IsRect(const Box2<float>& rect, Vec2 min, Vec2 max) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(rect.min.x - min.x) < Tolerance && math::Abs(rect.min.y - min.y) < Tolerance &&
           math::Abs(rect.max.x - max.x) < Tolerance && math::Abs(rect.max.y - max.y) < Tolerance;
}

} // namespace rocks::screen_canvas_tests
