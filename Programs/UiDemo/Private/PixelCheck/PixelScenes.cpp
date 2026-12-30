#include "PixelScenes.h"

#include "PixelCanvas.h"
#include "PixelClipScenes.h"
#include "PixelTextScenes.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/Brush.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::ui {

namespace {

// 장면 크기다(작게 — 기준 PNG를 저장소에 둔다).
constexpr uint32 PixelSceneWidth = 128;
constexpr uint32 PixelSceneHeight = 96;

// 회전 장면의 각도(도)와 피벗(가운데)이다.
constexpr float PixelRotationDegrees = 15.0f;
constexpr Vec2 PixelCenterPivot{0.5f, 0.5f};

// Overlay 층 장면의 zOrder다(추가 순서와 다르게 줘 zOrder가 앞뒤를 정하는지 본다).
constexpr int32 PixelBackLayer = 0;
constexpr int32 PixelMiddleLayer = 1;
constexpr int32 PixelFrontLayer = 2;
// Overlay 층 상자의 모서리 반경이다.
constexpr float PixelLayerRadius = 4;

// 장면 색이다(선형).
constexpr LinearColor PixelBlue{0.1f, 0.3f, 0.9f, 1};
constexpr LinearColor PixelOrange{0.95f, 0.45f, 0.05f, 1};
constexpr LinearColor PixelGreen{0.1f, 0.7f, 0.25f, 1};
constexpr LinearColor PixelWhite{1, 1, 1, 1};
constexpr LinearColor PixelHalfWhite{1, 1, 1, 0.5f};
constexpr LinearColor PixelDark{0.02f, 0.02f, 0.03f, 1};
constexpr LinearColor PixelYellow{0.95f, 0.85f, 0.1f, 1};
constexpr LinearColor PixelRed{0.9f, 0.1f, 0.1f, 1};
constexpr LinearColor PixelLayerRed{0.9f, 0.1f, 0.1f, 0.8f};
constexpr LinearColor PixelLayerGreen{0.1f, 0.8f, 0.2f, 0.6f};
constexpr LinearColor PixelLayerBlue{0.1f, 0.2f, 0.9f, 0.7f};

// geometry 안 (x, y)에서 시작하는 width × height 자식 영역이다.
Geometry PixelArea(const Geometry& geometry, float x, float y, float width, float height) noexcept {
    return geometry.MakeChild({width, height}, {1, 0, 0, 1, x, y}, {}, {});
}

Result<void> PaintRoundedBoxes(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    constexpr float UniformRadius = 8;
    constexpr Vec4 MixedRadii{2, 12, 2, 12};
    constexpr float OutlineWidth = 2;
    constexpr float PillOutlineWidth = 1.5f;
    constexpr float RoundRadius = 16;
    if (auto added =
            list.TryAddBrush(PixelArea(geometry, 8, 8, 48, 32),
                             Brush::RoundedBox(PixelBlue, UniformRadius), PixelWhite, layer);
        !added) {
        return added;
    }

    if (auto added =
            list.TryAddBrush(PixelArea(geometry, 64, 8, 56, 32),
                             Brush::RoundedBox(PixelOrange, MixedRadii, PixelWhite, OutlineWidth),
                             PixelWhite, layer);
        !added) {
        return added;
    }

    if (auto added = list.TryAddBrush(PixelArea(geometry, 8, 52, 72, 24),
                                      Brush::PillBox(PixelGreen, PixelDark, PillOutlineWidth),
                                      PixelWhite, layer);
        !added) {
        return added;
    }

    return list.TryAddBrush(PixelArea(geometry, 88, 48, 32, 32),
                            Brush::RoundedBox(PixelHalfWhite, RoundRadius), PixelWhite, layer);
}

Result<void> PaintLines(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    constexpr float PolylineThickness = 2;
    constexpr float DashedThickness = 3;
    constexpr float DashLength = 6;
    const Vec2 polyline[] = {{8, 8}, {40, 40}, {72, 12}, {120, 44}};
    const Vec2 dashed[] = {{8, 60}, {120, 60}};
    // 필터 없는 1 px 선은 화소 가운데(x.5)에 둔다.
    const Vec2 crisp[] = {{100.5f, 68}, {100.5f, 92}};
    const Vec2 triangle[] = {{8, 92}, {40, 92}, {8, 68}};
    if (auto added = list.TryAddLines(
            geometry, polyline, {.color = PixelYellow, .thickness = PolylineThickness}, layer);
        !added) {
        return added;
    }

    if (auto added = list.TryAddLines(
            geometry, dashed,
            {.color = PixelWhite, .thickness = DashedThickness, .dashLength = DashLength}, layer);
        !added) {
        return added;
    }

    if (auto added =
            list.TryAddLines(geometry, crisp, {.color = PixelGreen, .antialias = false}, layer);
        !added) {
        return added;
    }

    return list.TryAddTriangles(geometry, triangle, PixelRed, layer);
}

Result<void> PaintVectorIcons(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    constexpr VectorImageKey Folder = VectorImageKey::FromPath("Common/Folder");
    constexpr VectorImageKey Check = VectorImageKey::FromPath("Common/Check");
    constexpr VectorImageKey Level = VectorImageKey::FromPath("UiDemo/Level");
    constexpr VectorImageKey Error = VectorImageKey::FromPath("Common/Error");
    if (auto added = list.TryAddBrush(PixelArea(geometry, 8, 8, 32, 32),
                                      Brush::Vector(Folder, {32, 32}), PixelWhite, layer);
        !added) {
        return added;
    }

    if (auto added =
            list.TryAddBrush(PixelArea(geometry, 52, 12, 24, 24),
                             Brush::Vector(Check, {24, 24}, PixelGreen), PixelWhite, layer);
        !added) {
        return added;
    }

    if (auto added = list.TryAddBrush(PixelArea(geometry, 8, 44, 48, 48),
                                      Brush::Vector(Level, {48, 48}), PixelWhite, layer);
        !added) {
        return added;
    }

    return list.TryAddBrush(PixelArea(geometry, 88, 20, 16, 16), Brush::Vector(Error, {16, 16}),
                            PixelWhite, layer);
}

Result<void> PaintRotated(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    constexpr float BoxRadius = 6;
    constexpr float BoxOutlineWidth = 2;
    constexpr float LineThickness = 3;
    const Vec2 cross[] = {{24, 48}, {104, 48}};
    if (auto added =
            list.TryAddBrush(PixelArea(geometry, 24, 24, 80, 48),
                             Brush::RoundedBox(PixelBlue, BoxRadius, PixelWhite, BoxOutlineWidth),
                             PixelWhite, layer);
        !added) {
        return added;
    }

    return list.TryAddLines(geometry, cross, {.color = PixelYellow, .thickness = LineThickness},
                            layer);
}

Result<void> PaintLayerRed(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return list.TryAddBrush(PixelArea(geometry, 8, 8, 72, 56),
                            Brush::RoundedBox(PixelLayerRed, PixelLayerRadius), PixelWhite, layer);
}

Result<void> PaintLayerGreen(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return list.TryAddBrush(PixelArea(geometry, 32, 24, 72, 56),
                            Brush::RoundedBox(PixelLayerGreen, PixelLayerRadius), PixelWhite,
                            layer);
}

Result<void> PaintLayerBlue(const Geometry& geometry, PaintList& list, int32 layer) noexcept {
    return list.TryAddBrush(PixelArea(geometry, 56, 40, 64, 48),
                            Brush::RoundedBox(PixelLayerBlue, PixelLayerRadius), PixelWhite, layer);
}

Result<SharedPtr<PixelCanvas>> MakePixelCanvas(Allocator& allocator, PixelPaint paint) noexcept {
    return SharedPtr<PixelCanvas>::TryMake(allocator, allocator, paint);
}

// 캔버스 하나를 품은 Overlay다(장면 루트 — 캔버스가 장면 전체를 받는다).
Result<SharedPtr<Element>> SingleCanvasScene(Allocator& allocator, PixelPaint paint) noexcept {
    using Built = Result<SharedPtr<Element>>;
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!root) {
        return Built::Failure(root.Error());
    }

    auto canvas = MakePixelCanvas(allocator, paint);
    if (!canvas) {
        return Built::Failure(canvas.Error());
    }

    if (auto added = root.Value()->TryAddChild(canvas.Value()); !added) {
        return Built::Failure(added.Error());
    }

    return Built::Success(SharedPtr<Element>(Move(root.Value())));
}

Result<SharedPtr<Element>> BuildRoundedBoxes(Allocator& allocator, FontText&) noexcept {
    return SingleCanvasScene(allocator, &PaintRoundedBoxes);
}

Result<SharedPtr<Element>> BuildLines(Allocator& allocator, FontText&) noexcept {
    return SingleCanvasScene(allocator, &PaintLines);
}

Result<SharedPtr<Element>> BuildVectorIcons(Allocator& allocator, FontText&) noexcept {
    return SingleCanvasScene(allocator, &PaintVectorIcons);
}

// 캔버스에 15° render 변환(가운데 피벗)을 건다(UE RenderTransform — 배치는 바꾸지 않는다).
Result<SharedPtr<Element>> BuildRotation(Allocator& allocator, FontText&) noexcept {
    using Built = Result<SharedPtr<Element>>;
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!root) {
        return Built::Failure(root.Error());
    }

    auto canvas = MakePixelCanvas(allocator, &PaintRotated);
    if (!canvas) {
        return Built::Failure(canvas.Error());
    }

    const float angle = math::DegreesToRadians(PixelRotationDegrees);
    const float c = math::Cos(angle);
    const float s = math::Sin(angle);
    if (auto set = canvas.Value()->SetRenderTransform({c, -s, s, c, 0, 0}, PixelCenterPivot);
        !set) {
        return Built::Failure(set.Error());
    }

    if (auto added = root.Value()->TryAddChild(canvas.Value()); !added) {
        return Built::Failure(added.Error());
    }

    return Built::Success(SharedPtr<Element>(Move(root.Value())));
}

// 반투명 둥근 상자 셋을 Overlay 층으로 겹친다. 추가 순서(초록 → 파랑 → 빨강)와 zOrder(빨강 0,
// 초록 1, 파랑 2)가 달라 zOrder가 앞뒤를 정한다(파랑이 맨 앞).
Result<SharedPtr<Element>> BuildOverlayLayers(Allocator& allocator, FontText&) noexcept {
    using Built = Result<SharedPtr<Element>>;
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!root) {
        return Built::Failure(root.Error());
    }

    struct Layer {
        PixelPaint paint;
        int32 zOrder;
    };

    const Layer layers[] = {{&PaintLayerGreen, PixelMiddleLayer},
                            {&PaintLayerBlue, PixelFrontLayer},
                            {&PaintLayerRed, PixelBackLayer}};
    for (const Layer& layer : layers) {
        auto canvas = MakePixelCanvas(allocator, layer.paint);
        if (!canvas) {
            return Built::Failure(canvas.Error());
        }

        if (auto added = root.Value()->TryAddSlot(canvas.Value(), layer.zOrder); !added) {
            return Built::Failure(added.Error());
        }
    }

    return Built::Success(SharedPtr<Element>(Move(root.Value())));
}

constexpr PixelScene PixelSceneTable[] = {
    {"RoundedBoxes", PixelSceneWidth, PixelSceneHeight, &BuildRoundedBoxes},
    {"Lines", PixelSceneWidth, PixelSceneHeight, &BuildLines},
    {"VectorIcons", PixelSceneWidth, PixelSceneHeight, &BuildVectorIcons},
    {"Rotation15", PixelSceneWidth, PixelSceneHeight, &BuildRotation},
    {"OverlayLayers", PixelSceneWidth, PixelSceneHeight, &BuildOverlayLayers},
    {"ClipModes", PixelClipModesWidth, PixelSceneHeight, &BuildPixelClipModes, &MaskPixelClipModes},
    {"RotatedBarrier", PixelSceneWidth, PixelSceneHeight, &BuildPixelRotatedBarrier,
     &MaskPixelRotatedBarrier},
    {"DeferredLayers", PixelSceneWidth, PixelSceneHeight, &BuildPixelDeferredLayers,
     &MaskPixelDeferredLayers},
    {"OffscreenLayerSurface", PixelSceneWidth, PixelSceneHeight, &BuildPixelOffscreenLayer,
     &MaskPixelOffscreenLayer, PixelSceneSurfaces::Require},
    {"OffscreenLayerDirect", PixelSceneWidth, PixelSceneHeight, &BuildPixelOffscreenLayer,
     &MaskPixelOffscreenLayer, PixelSceneSurfaces::Skip},
    {"DistanceFieldModes", PixelTextSceneWidth, PixelTextModesHeight, &BuildPixelTextModes, nullptr,
     PixelSceneSurfaces::Record, PixelSceneFont::DistanceField},
    {"DistanceFieldTransforms", PixelTextSceneWidth, PixelTextTransformsHeight,
     &BuildPixelTextTransforms, nullptr, PixelSceneSurfaces::Record, PixelSceneFont::DistanceField},
    {"BitmapBesideDistanceField", PixelTextBesideWidth, PixelTextBesideHeight,
     &BuildPixelTextBeside, nullptr, PixelSceneSurfaces::Record, PixelSceneFont::DistanceField},
};

} // namespace

Span<const PixelScene> PixelScenes() noexcept {
    return PixelSceneTable;
}

} // namespace rocks::ui
