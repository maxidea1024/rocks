#include "EffectsPage.h"

#include "GalleryMaterials.h"
#include "GalleryTextures.h"
#include "LineSample.h"
#include "ShadowRows.h"

#include <UiFramework/Effects/BackgroundBlur.h>
#include <UiFramework/Effects/CachePanel.h>
#include <UiFramework/Effects/GlassGroup.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Effects/Viewport.h>

namespace rocks::ui::gallery {

namespace {

constexpr Vec2 SliderSize{160, 20};
constexpr float EffectsStageRadius = 4;
constexpr Vec4 BlurInset{40, 20, 40, 20};
// 색 줄은 무대 가운데 띠로 둔다.
constexpr Vec4 StripeInset{0, 30, 0, 30};
// Viewport 위 UI 버튼의 크기다(장면이 보이도록 가운데 작게 둔다).
constexpr Vec2 SceneButtonSize{120, 24};
// 흐림 강도(픽셀) 범위와 기본값이다.
constexpr float MaximumBlur = 20;
constexpr float DefaultBlur = 6;
// 리테이너 effect tint 견본 색이다.
constexpr LinearColor OffscreenTint{1.0f, 0.8f, 0.6f, 1.0f};
// Liquid glass 무대 크기와 유리 셋(알약·원·둥근 판)의 자리(x, y, 폭, 높이)다(43.6절).
constexpr Vec2 GlassStageSize{360, 110};
constexpr Vec4 GlassPillRect{16, 35, 120, 40};
constexpr Vec4 GlassCircleRect{152, 27, 56, 56};
constexpr Vec4 GlassPanelRect{222, 17, 124, 76};
constexpr float GlassPanelRadius = 18;
constexpr Vec4 GlassLabelInset{12, 10, 12, 10};
// 맑은 유리 견본(흐림 없음·분산 큼)의 분산이다.
constexpr float ClearGlassDispersion = 0.08f;
// 합쳐지는 유리 행(43.7절): 왼쪽 알약과 오른쪽 판 사이를 원이 슬라이더로 오간다. 원이 x 130이면
// 알약과 틈 4, x 206이면 판과 틈 4라 이어지고, 가운데서는 떨어진다(합칠 거리 24).
constexpr Vec4 GroupPillRect{16, 35, 110, 40};
constexpr Vec4 GroupPanelRect{250, 25, 94, 60};
constexpr float GroupPanelRadius = 16;
constexpr float GroupMoverSize = 40;
constexpr float GroupMoverTop = 35;
constexpr float GroupMoverNearX = 130;
constexpr float GroupMoverFarX = 206;
constexpr float GroupMergeDistance = 24;
// 임의 모양 유리 행(43.8절 8): 별·하트 SVG 유리와, 그룹 안에서 원과 이어지는 별(틈 6, 합칠 거리
// 24).
constexpr VectorImageKey GlassStarImage = VectorImageKey::FromPath("UiDemo/GlassStar");
constexpr VectorImageKey GlassHeartImage = VectorImageKey::FromPath("UiDemo/GlassHeart");
constexpr Vec4 ShapeStarRect{14, 8, 94, 94};
constexpr Vec4 ShapeHeartRect{116, 12, 90, 90};
constexpr Vec4 ShapeCircleRect{218, 36, 40, 40};
constexpr Vec4 ShapeGroupStarRect{264, 16, 80, 80};
// 텍스처 거리장 유리 행(43.8절 16): 물방울 텍스처(T_UiGlassDrop — 128 x 128, spread 32) 유리와,
// 그룹 안에서 원과 이어지는 물방울(물방울 둥근 몸통과 틈 약 12, 합칠 거리 24).
constexpr Vec4 AssetDropRect{40, 6, 98, 98};
constexpr Vec4 AssetCircleRect{200, 40, 40, 40};
constexpr Vec4 AssetGroupDropRect{236, 10, 90, 90};
// 흐림 뒤 줄무늬 색 순서다.
constexpr ThemeSlot StripeColors[] = {ThemeSlot::AccentBlue,   ThemeSlot::AccentGreen,
                                      ThemeSlot::AccentOrange, ThemeSlot::AccentPurple,
                                      ThemeSlot::AccentPink,   ThemeSlot::AccentYellow};

} // namespace

Result<SharedPtr<Element>> MakeEffectStage(GalleryContext& context,
                                           const SharedPtr<Element>& content, Vec2 size) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    const ThemeColors& theme = DefaultThemeColors();
    auto result = frame.Value()->Construct(
        {.content = content,
         .brush = Brush::RoundedBox(theme.Get(ThemeSlot::Recessed), EffectsStageRadius,
                                    theme.Get(ThemeSlot::Dropdown), 1.0f)});
    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    frame.Value()->SetClipToBounds(true);
    return Sized(context, frame.Value(), size);
}

namespace {

// 체크무늬와 색 줄 뒤 그림이다(흐림·유리가 경계를 뭉개고 휘는 것이 잘 보인다).
Result<SharedPtr<Overlay>> MakeEffectBackdrop(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto stripes = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto checker = SharedPtr<Image>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(overlay, stripes, checker); error != ErrorCode::None) {
        return Result<SharedPtr<Overlay>>::Failure(error);
    }

    Brush pattern;
    pattern.resource = context.textures.Checker();
    Result<void> result = checker.Value()->SetBrush(pattern);
    for (usize i = 0; result && i < sizeof(StripeColors) / sizeof(StripeColors[0]); ++i) {
        auto block = MakeBlock(context, "|||", StripeColors[i]);
        result = block ? stripes.Value()->TryAddSlot(block.Value(),
                                                     {.rule = StackSizeRule::Fill, .weight = 1})
                       : Result<void>::Failure(block.Error());
    }

    if (result) {
        result = overlay.Value()->TryAddSlot(checker.Value(), 0);
    }

    if (result) {
        auto band = PadContent(context, stripes.Value(), StripeInset);
        result = band ? overlay.Value()->TryAddSlot(band.Value(), 1)
                      : Result<void>::Failure(band.Error());
    }

    if (!result) {
        return Result<SharedPtr<Overlay>>::Failure(result.Error());
    }

    return overlay;
}

// 뒤 그림 위에 흐림 상자를 겹친다. lowQuality면 흐림 대신 대체 brush를 그린다.
Result<SharedPtr<BackgroundBlur>> MakeBlur(GalleryContext& context, bool lowQuality,
                                           SharedPtr<Element>& stage) noexcept {
    Allocator& allocator = context.allocator;
    auto overlay = MakeEffectBackdrop(context);
    auto blur = SharedPtr<BackgroundBlur>::TryMake(allocator, allocator);
    auto label = MakeText(context, lowQuality ? "Low quality fallback" : "Blurred backdrop");
    if (const ErrorCode error = FirstError(overlay, blur, label); error != ErrorCode::None) {
        return Result<SharedPtr<BackgroundBlur>>::Failure(error);
    }

    const ThemeColors& theme = DefaultThemeColors();
    const LinearColor fallback = theme.Get(ThemeSlot::Panel);
    Result<void> result =
        blur.Value()->Construct({.content = label.Value(),
                                 .strength = DefaultBlur,
                                 .cornerRadius = {EffectsStageRadius, EffectsStageRadius,
                                                  EffectsStageRadius, EffectsStageRadius},
                                 .lowQuality = lowQuality,
                                 .fallback = Brush::RoundedBox(fallback, EffectsStageRadius)});
    auto inset = result ? PadContent(context, blur.Value(), BlurInset)
                        : Result<SharedPtr<Element>>::Failure(result.Error());
    if (!inset) {
        return Result<SharedPtr<BackgroundBlur>>::Failure(inset.Error());
    }

    result = overlay.Value()->TryAddSlot(inset.Value(), 2);
    auto made = result ? MakeEffectStage(context, overlay.Value())
                       : Result<SharedPtr<Element>>::Failure(result.Error());
    if (!made) {
        return Result<SharedPtr<BackgroundBlur>>::Failure(made.Error());
    }

    stage = made.Value();
    return blur;
}

// 유리 하나를 만든다. label이 비지 않으면 안쪽 여백을 두고 글자를 싣는다.
Result<SharedPtr<GlassSurface>> MakeGlass(GalleryContext& context, float radius, StringView label,
                                          const Optional<GlassStyle>& style) noexcept {
    Allocator& allocator = context.allocator;
    auto glass = SharedPtr<GlassSurface>::TryMake(allocator, allocator);
    if (!glass) {
        return glass;
    }

    SharedPtr<Element> content;
    if (!label.IsEmpty()) {
        auto text = MakeText(context, label);
        auto padded = text ? PadContent(context, text.Value(), GlassLabelInset)
                           : Result<SharedPtr<Element>>::Failure(text.Error());
        if (!padded) {
            return Result<SharedPtr<GlassSurface>>::Failure(padded.Error());
        }

        content = padded.Value();
    }

    auto built = glass.Value()->Construct(
        {.content = content, .cornerRadius = {radius, radius, radius, radius}, .style = style});
    if (!built) {
        return Result<SharedPtr<GlassSurface>>::Failure(built.Error());
    }

    return glass;
}

// 뒤 그림 위에 유리 셋(알약·원·둥근 판)을 둔 무대다. style이 비면 테마 "Glass"를 따른다.
Result<SharedPtr<Element>> MakeGlassStage(GalleryContext& context,
                                          const Optional<GlassStyle>& style) noexcept {
    Allocator& allocator = context.allocator;
    auto backdrop = MakeEffectBackdrop(context);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto pill = MakeGlass(context, GlassPillRect.w * 0.5f, "Glass", style);
    auto circle = MakeGlass(context, GlassCircleRect.w * 0.5f, {}, style);
    auto panel = MakeGlass(context, GlassPanelRadius, "Liquid", style);
    if (const ErrorCode error = FirstError(backdrop, canvas, pill, circle, panel);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    const auto place = [&](const SharedPtr<Element>& glass, Vec4 rect) noexcept {
        return canvas.Value()->TryAddSlot(
            glass, {.anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = rect, .alignment = {0, 0}});
    };
    Result<void> result = place(pill.Value(), GlassPillRect);
    if (result) {
        result = place(circle.Value(), GlassCircleRect);
    }

    if (result) {
        result = place(panel.Value(), GlassPanelRect);
    }

    if (result) {
        result = backdrop.Value()->TryAddSlot(canvas.Value(), 2);
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeEffectStage(context, backdrop.Value(), GlassStageSize);
}

// 합쳐지는 유리 무대다. 움직이는 원의 왼쪽 x를 x에 둔 슬롯이다.
CanvasSlot GroupMoverSlot(float x) noexcept {
    return {.anchorMin = {0, 0},
            .anchorMax = {0, 0},
            .offset = {x, GroupMoverTop, GroupMoverSize, GroupMoverSize},
            .alignment = {0, 0}};
}

// GlassGroup 안에 알약·원·판을 둔 무대다(43.7절 5). canvas·mover는 슬라이더가 원을 옮길 때 쓴다.
Result<SharedPtr<Element>> MakeGlassGroupStage(GalleryContext& context,
                                               SharedPtr<AnchorCanvas>& canvasOut,
                                               SharedPtr<GlassSurface>& moverOut) noexcept {
    Allocator& allocator = context.allocator;
    auto backdrop = MakeEffectBackdrop(context);
    auto group = SharedPtr<GlassGroup>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto pill = MakeGlass(context, GroupPillRect.w * 0.5f, "Merge", {});
    auto mover = MakeGlass(context, GroupMoverSize * 0.5f, {}, {});
    auto panel = MakeGlass(context, GroupPanelRadius, "Group", {});
    if (const ErrorCode error = FirstError(backdrop, group, canvas, pill, mover, panel);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    GlassStyle style;
    style.mergeDistance = GroupMergeDistance;
    const auto place = [&](const SharedPtr<Element>& glass, Vec4 rect) noexcept {
        return canvas.Value()->TryAddSlot(
            glass, {.anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = rect, .alignment = {0, 0}});
    };
    Result<void> result = place(pill.Value(), GroupPillRect);
    if (result) {
        result = canvas.Value()->TryAddSlot(mover.Value(), GroupMoverSlot(GroupMoverNearX));
    }

    if (result) {
        result = place(panel.Value(), GroupPanelRect);
    }

    if (result) {
        result = group.Value()->Construct({.content = canvas.Value(), .style = style});
    }

    if (result) {
        result = backdrop.Value()->TryAddSlot(group.Value(), 2);
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    canvasOut = canvas.Value();
    moverOut = mover.Value();
    return MakeEffectStage(context, backdrop.Value(), GlassStageSize);
}

// 모양 이미지 유리 하나를 만든다(반경 없음 — 그림 덮임이 모양이다).
Result<SharedPtr<GlassSurface>> MakeShapedGlass(GalleryContext& context,
                                                VectorImageKey image) noexcept {
    auto glass = SharedPtr<GlassSurface>::TryMake(context.allocator, context.allocator);
    if (!glass) {
        return glass;
    }

    auto built = glass.Value()->Construct({.shapeImage = image});
    if (!built) {
        return Result<SharedPtr<GlassSurface>>::Failure(built.Error());
    }

    return glass;
}

// 모양 에셋 유리 하나를 만든다(반경 없음 — 텍스처 거리장이 모양이다).
Result<SharedPtr<GlassSurface>> MakeAssetGlass(GalleryContext& context, UiAssetKey key) noexcept {
    auto glass = SharedPtr<GlassSurface>::TryMake(context.allocator, context.allocator);
    if (!glass) {
        return glass;
    }

    auto built = glass.Value()->Construct({.shapeAsset = key});
    if (!built) {
        return Result<SharedPtr<GlassSurface>>::Failure(built.Error());
    }

    return glass;
}

// 물방울 텍스처 거리장 유리와, GlassGroup 안에서 원과 이어지는 물방울을 둔 무대다(43.8절 16).
Result<SharedPtr<Element>> MakeGlassAssetStage(GalleryContext& context, UiAssetKey drop) noexcept {
    Allocator& allocator = context.allocator;
    auto backdrop = MakeEffectBackdrop(context);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto group = SharedPtr<GlassGroup>::TryMake(allocator, allocator);
    auto groupCanvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto single = MakeAssetGlass(context, drop);
    auto circle = MakeGlass(context, AssetCircleRect.w * 0.5f, {}, {});
    auto groupDrop = MakeAssetGlass(context, drop);
    if (const ErrorCode error =
            FirstError(backdrop, canvas, group, groupCanvas, single, circle, groupDrop);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    const auto place = [](AnchorCanvas& target, const SharedPtr<Element>& glass,
                          Vec4 rect) noexcept {
        return target.TryAddSlot(
            glass, {.anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = rect, .alignment = {0, 0}});
    };
    GlassStyle style;
    style.mergeDistance = GroupMergeDistance;
    Result<void> result = place(*canvas.Value(), single.Value(), AssetDropRect);
    if (result) {
        result = place(*groupCanvas.Value(), circle.Value(), AssetCircleRect);
    }

    if (result) {
        result = place(*groupCanvas.Value(), groupDrop.Value(), AssetGroupDropRect);
    }

    if (result) {
        result = group.Value()->Construct({.content = groupCanvas.Value(), .style = style});
    }

    if (result) {
        result = backdrop.Value()->TryAddSlot(canvas.Value(), 2);
    }

    if (result) {
        result = backdrop.Value()->TryAddSlot(group.Value(), 3);
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeEffectStage(context, backdrop.Value(), GlassStageSize);
}

// 별·하트 SVG 유리와, GlassGroup 안에서 원과 이어지는 별을 둔 무대다(43.8절 8).
Result<SharedPtr<Element>> MakeGlassShapeStage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    auto backdrop = MakeEffectBackdrop(context);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto group = SharedPtr<GlassGroup>::TryMake(allocator, allocator);
    auto groupCanvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    auto star = MakeShapedGlass(context, GlassStarImage);
    auto heart = MakeShapedGlass(context, GlassHeartImage);
    auto circle = MakeGlass(context, ShapeCircleRect.w * 0.5f, {}, {});
    auto groupStar = MakeShapedGlass(context, GlassStarImage);
    if (const ErrorCode error =
            FirstError(backdrop, canvas, group, groupCanvas, star, heart, circle, groupStar);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    const auto place = [](AnchorCanvas& target, const SharedPtr<Element>& glass,
                          Vec4 rect) noexcept {
        return target.TryAddSlot(
            glass, {.anchorMin = {0, 0}, .anchorMax = {0, 0}, .offset = rect, .alignment = {0, 0}});
    };
    GlassStyle style;
    style.mergeDistance = GroupMergeDistance;
    Result<void> result = place(*canvas.Value(), star.Value(), ShapeStarRect);
    if (result) {
        result = place(*canvas.Value(), heart.Value(), ShapeHeartRect);
    }

    if (result) {
        result = place(*groupCanvas.Value(), circle.Value(), ShapeCircleRect);
    }

    if (result) {
        result = place(*groupCanvas.Value(), groupStar.Value(), ShapeGroupStarRect);
    }

    if (result) {
        result = group.Value()->Construct({.content = groupCanvas.Value(), .style = style});
    }

    if (result) {
        result = backdrop.Value()->TryAddSlot(canvas.Value(), 2);
    }

    if (result) {
        result = backdrop.Value()->TryAddSlot(group.Value(), 3);
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return MakeEffectStage(context, backdrop.Value(), GlassStageSize);
}

} // namespace

Result<EffectsPage> BuildEffectsPage(GalleryContext& context, GalleryWidgetHost& host) noexcept {
    Allocator& allocator = context.allocator;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context);
    auto materials = UniquePtr<UiMaterialSample>::TryMake(allocator);
    auto assets = UniquePtr<AssetBrushSample>::TryMake(allocator);
    if (!grid || !materials || !assets) {
        return Result<EffectsPage>::Failure(!grid        ? grid.Error()
                                            : !materials ? materials.Error()
                                                         : assets.Error());
    }

    GalleryGrid& rows = *grid.Value();
    BuildStatus status;

    // 배경 흐림: 강도 슬라이더로 바꾼다.
    {
        SharedPtr<Element> stage;
        auto blur = MakeBlur(context, false, stage);
        auto slider = SharedPtr<Slider>::TryMake(allocator, allocator);
        if (status.Take(blur) && status.Take(slider)) {
            auto set = slider.Value()->SetValue(DefaultBlur / MaximumBlur);
            slider.Value()->SetOnChanged(Delegate<void(float)>::CreateLambda(
                [target = WeakPtr<BackgroundBlur>(blur.Value())](float value) noexcept {
                    if (auto locked = target.Lock()) {
                        (void)locked->SetStrength(value * MaximumBlur);
                    }
                }));
            auto sized = Sized(context, slider.Value(), SliderSize);
            if (status.Take(set) && status.Take(sized)) {
                const SharedPtr<Element> parts[] = {stage, sized.Value()};
                rows.AddRow("Background Blur", "BackgroundBlur::SetStrength", parts);
            }
        }

        SharedPtr<Element> lowStage;
        auto low = MakeBlur(context, true, lowStage);
        if (status.Take(low)) {
            rows.AddRow("Background Blur (low quality)", "BackgroundBlur lowQuality + fallback",
                        lowStage);
        }
    }

    // Liquid glass(Docs/Design/UiToolkit 43.6절): 테마 "Glass"와 흐림 없는 맑은 유리(색 분산 큼).
    {
        auto themed = MakeGlassStage(context, {});
        if (status.Take(themed)) {
            rows.AddRow("Liquid Glass", "GlassSurface (theme \"Glass\")", themed.Value());
        }

        GlassStyle clear;
        clear.blurStrength = 0;
        clear.dispersion = ClearGlassDispersion;
        clear.tint = {1, 1, 1, 0};
        auto clearStage = MakeGlassStage(context, clear);
        if (status.Take(clearStage)) {
            rows.AddRow("Liquid Glass (clear)", "GlassSurface::SetStyle (no blur, dispersion)",
                        clearStage.Value());
        }

        // 합쳐지는 유리(43.7절): 슬라이더가 원을 알약(이어짐)에서 판(이어짐) 쪽으로 옮긴다.
        SharedPtr<AnchorCanvas> canvas;
        SharedPtr<GlassSurface> mover;
        auto groupStage = MakeGlassGroupStage(context, canvas, mover);
        auto slider = SharedPtr<Slider>::TryMake(allocator, allocator);
        if (status.Take(groupStage) && status.Take(slider)) {
            slider.Value()->SetOnChanged(Delegate<void(float)>::CreateLambda(
                [canvasRef = WeakPtr<AnchorCanvas>(canvas),
                 moverRef = WeakPtr<GlassSurface>(mover)](float value) noexcept {
                    auto lockedCanvas = canvasRef.Lock();
                    auto lockedMover = moverRef.Lock();
                    if (lockedCanvas && lockedMover) {
                        const float x =
                            GroupMoverNearX + (GroupMoverFarX - GroupMoverNearX) * value;
                        (void)lockedCanvas->SetSlot(*lockedMover, GroupMoverSlot(x));
                    }
                }));
            auto sized = Sized(context, slider.Value(), SliderSize);
            if (status.Take(sized)) {
                const SharedPtr<Element> parts[] = {groupStage.Value(), sized.Value()};
                rows.AddRow("Liquid Glass (group)", "GlassGroup (mergeDistance 24)", parts);
            }
        }

        // 임의 모양(43.8절 8): SVG 덮임의 거리장이 유리 모양이다.
        auto shapeStage = MakeGlassShapeStage(context);
        if (status.Take(shapeStage)) {
            rows.AddRow("Liquid Glass (shape)", "GlassSurface::SetShapeImage (SVG star, heart)",
                        shapeStage.Value());
        }

        // 텍스처 거리장(43.8절 16): 쿠킹이 있을 때만 — 없으면 Asset Brush 묶음이 쿠킹 안내를
        // 보인다.
        GalleryMaterials* materials = context.materials;
        if (materials != nullptr && materials->IsLoaded() &&
            materials->AssetResolver() != nullptr) {
            auto assetStage =
                MakeGlassAssetStage(context, materials->AssetKey(GalleryAsset::GlassDropTexture));
            if (status.Take(assetStage)) {
                rows.AddRow("Liquid Glass (asset)",
                            "GlassSurface::SetShapeAsset (T_UiGlassDrop distance field)",
                            assetStage.Value());
            }
        }
    }

    // 리테이너: 그린 결과를 표면에 보관하고 effect tint를 곱한다.
    {
        auto offscreen = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
        auto block = MakeBlock(context, "Retained surface", ThemeSlot::AccentGreen);
        if (status.Take(offscreen) && status.Take(block)) {
            auto built = offscreen.Value()->Construct(
                {.content = block.Value(), .effectTint = OffscreenTint});
            auto stage = built ? MakeEffectStage(context, offscreen.Value())
                               : Result<SharedPtr<Element>>::Failure(built.Error());
            if (status.Take(stage)) {
                rows.AddRow("Offscreen Layer", "OffscreenLayer (effect tint)", stage.Value());
            }
        }
    }

    // 캐시 영역: 하위 트리의 그리기 기록을 재사용한다.
    {
        auto cache = SharedPtr<CachePanel>::TryMake(allocator, allocator);
        auto block = MakeBlock(context, "Cached subtree", ThemeSlot::AccentPink);
        if (status.Take(cache) && status.Take(block)) {
            auto added = cache.Value()->TryAddChild(block.Value());
            auto stage = added ? MakeEffectStage(context, cache.Value())
                               : Result<SharedPtr<Element>>::Failure(added.Error());
            if (status.Take(stage)) {
                rows.AddRow("Cache Panel", "CachePanel (cached paint list)", stage.Value());
            }
        }
    }

    // Viewport: 장면 텍스처(절차 생성 그라디언트) 위에 UI 자식을 올린다.
    {
        auto viewport = SharedPtr<Viewport>::TryMake(allocator, allocator);
        auto overlay = MakeTextButton(context, "UI over scene");
        if (status.Take(viewport) && status.Take(overlay)) {
            // 버튼은 앵커 배치로 가운데 작게 두어 뒤 장면이 보이게 한다.
            auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
            auto placed = canvas ? canvas.Value()->TryAddSlot(
                                       overlay.Value(),
                                       {.anchorMin = {0.5f, 0.5f},
                                        .anchorMax = {0.5f, 0.5f},
                                        .offset = {0, 0, SceneButtonSize.x, SceneButtonSize.y}})
                                 : Result<void>::Failure(canvas.Error());
            auto built = placed
                             ? viewport.Value()->Construct({.content = canvas.Value(),
                                                            .scene = context.textures.Gradient()})
                             : Move(placed);
            auto stage = built ? MakeEffectStage(context, viewport.Value())
                               : Result<SharedPtr<Element>>::Failure(built.Error());
            if (status.Take(stage)) {
                rows.AddRow("Viewport", "Viewport (scene texture + UI)", stage.Value());
            }
        }
    }

    // 선·삼각형 그리기(Docs/Design/UiToolkit 30.5절 UW4h1b)다.
    {
        auto lines = SharedPtr<LineSample>::TryMake(context.allocator, context.allocator);
        if (status.Take(lines)) {
            rows.AddRow("Lines", "PaintList::TryAddLines / TryAddTriangles", lines.Value());
        }
    }

    // 상자 그림자(Docs/Design/UiToolkit 45.3절 10항)다.
    AddBoxShadowRows(context, rows, status);
    // UI 머티리얼(Docs/Design/UiToolkit 41.15절 b7b1)이다.
    AddUiMaterialRows(context, host, rows, status, *materials.Value());
    // 에셋 brush(Docs/Design/UiToolkit 41.16절 10항)다.
    AddAssetBrushRows(context, host, rows, status, *assets.Value());

    if (!status.Ok()) {
        return Result<EffectsPage>::Failure(status.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<EffectsPage>::Failure(root.Error());
    }

    return Result<EffectsPage>::Success(
        {root.Value(), Move(grid.Value()), Move(materials.Value()), Move(assets.Value())});
}

} // namespace rocks::ui::gallery
