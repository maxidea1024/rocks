#include <ScreenCanvas/ScreenCanvas.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Assets/UiAssetResolver.h>

#include "ScreenCanvasTarget.h"

// 미리 구운 글꼴의 글자다(Docs/Design/ScreenCanvas 5.3절). 셰이핑 없이 글꼴의 문자 표로 놓고,
// 페이지 텍스처에서 떼어 그린다.
namespace rocks {

namespace {

constexpr LogCategory LogScreenCanvasText{"ScreenCanvas"};
// 96 DPI에서 1포인트의 픽셀 수다.
constexpr float PointsToPixels = 96.0f / 72.0f;
// 자간의 단위는 em의 천분의 1이다.
constexpr float LetterSpacingEm = 1000.0f;
// 거리장이 담은 거리 가운데 외곽선에 쓰는 비율이다. 끝까지 쓰면 칸 전체가 칠해진다.
constexpr float MaxOutlineRadius = 0.95f;

} // namespace

ScreenCanvasFont* ScreenCanvas::FontOf(const ScreenTextOptions& options) noexcept {
    if (options.font.font.IsNull()) {
        return nullptr;
    }

    auto used = target_.fonts.Use(AssetId{options.font.font.id});
    if (!used) {
        Note(used.Error());
        return nullptr;
    }

    ScreenCanvasFont* const font = used.Value();
    return font != nullptr && font->state == ScreenCanvasFontState::OnDemand ? nullptr : font;
}

bool ScreenCanvas::LayText(ScreenCanvasFont& font, StringView text,
                           const ScreenTextOptions& options) noexcept {
    const float pixels = options.font.size * options.scale * PointsToPixels;
    const float em = font.metrics.EmSize();
    if (!math::IsFinite(pixels) || pixels <= 0.0f || em <= 0.0f) {
        Note(ErrorCode::InvalidArgument);
        return false;
    }

    if (options.wrapWidth != 0.0f && !font.warnedWrap) {
        font.warnedWrap = true;
        Log::Warning(LogScreenCanvasText,
                     "Prebaked font {Font} does not wrap lines; the wrap width is ignored",
                     AssetId{options.font.font.id});
    }

    PrebakedTextOptions place;
    place.scale = Vec2(pixels / em, pixels / em);
    place.horizontalSpacing = static_cast<float>(options.font.letterSpacing) / LetterSpacingEm * em;
    const Result<void> laid = LayPrebakedText(font.metrics, text, place, font.layout);
    Note(laid);
    return laid.IsOk();
}

bool ScreenCanvas::FindPages(ScreenCanvasFont& font) noexcept {
    font.textures.Clear();
    if (auto sized = font.textures.TryResize(font.pages.Size()); !sized) {
        Note(sized);
        return false;
    }

    // 쓰는 페이지가 모두 준비되어야 그린다. 글자 일부만 보이는 일이 없다. 준비되지 않은 것이 있어도
    // 나머지를 읽기 시작하게 끝까지 본다.
    bool ready = true;
    for (const PrebakedTextQuad& quad : font.layout.quads) {
        ui::UiTextureId& texture = font.textures[quad.page];
        if (texture.IsNull()) {
            ui::UiAssetState state;
            ready = FindImage(ui::UiAssetKey{font.pages[quad.page].value}, false, state) && ready;
            texture = state.texture;
        }
    }

    return ready;
}

void ScreenCanvas::DrawQuads(const ScreenCanvasFont& font, Vec2 position, LinearColor color,
                             const ui::PaintDistanceField& field, float margin) noexcept {
    // 한 번에 기록하는 마스크 글자 수다.
    constexpr usize BatchQuads = 32;
    constexpr usize QuadPoints = 6;
    ScreenVertex points[BatchQuads * QuadPoints];
    usize used = 0;
    const Span<const PrebakedTextQuad> quads = font.layout.quads.View();
    for (usize index = 0; index < quads.Size(); ++index) {
        const PrebakedTextQuad& quad = quads[index];
        const Vec2 min = position + quad.position;
        const Vec2 max = min + quad.size;
        if (field.mode != ui::PaintDistanceFieldMode::None) {
            ui::PaintBox box;
            const Vec2 grow(margin, margin);
            const Vec2 uvGrow = quad.uv.Size() * margin / quad.size;
            box.geometry = PlaceOf(Box2<float>(min - grow, max + grow));
            box.color = color;
            box.resource = font.textures[quad.page];
            box.uvStart = quad.uv.min - uvGrow;
            box.uvEnd = quad.uv.max + uvGrow;
            box.distanceField = field;
            Note(target_.list.TryAddBox(box));
            continue;
        }

        // 상자는 픽셀에 맞추므로 배율을 곱한 글자의 폭이 들쭉날쭉해진다. 삼각형은 맞추지 않는다.
        const ScreenVertex corners[] = {{min, color, quad.uv.min},
                                        {{max.x, min.y}, color, {quad.uv.max.x, quad.uv.min.y}},
                                        {max, color, quad.uv.max},
                                        {{min.x, max.y}, color, {quad.uv.min.x, quad.uv.max.y}}};
        for (const uint32 corner : {0u, 1u, 2u, 0u, 2u, 3u}) {
            points[used++] = corners[corner];
        }

        const bool last = index + 1 == quads.Size() || quads[index + 1].page != quad.page;
        if (last || used == BatchQuads * QuadPoints) {
            DrawMesh(Span<const ScreenVertex>(points, used),
                     {.resource = font.textures[quad.page]});
            used = 0;
        }
    }
}

void ScreenCanvas::DrawPrebakedText(ScreenCanvasFont& font, StringView text, Vec2 position,
                                    const ScreenTextOptions& options) noexcept {
    if (!LayText(font, text, options) || !FindPages(font)) {
        return;
    }

    position.x -= options.centerX ? font.layout.size.x * 0.5f : 0.0f;
    position.y -= options.centerY ? font.layout.size.y * 0.5f : 0.0f;

    const float radius = font.metrics.DistanceFieldRadius();
    const float pixels = options.font.size * options.scale * PointsToPixels;
    ui::PaintDistanceField fill;
    if (radius > 0.0f) {
        fill.mode = ui::PaintDistanceFieldMode::Sdf;
        // 거리장 페이지는 한 채널(R)로 쿠킹된다.
        fill.multichannel = false;
        fill.pixelSpread = 2.0f * radius;
        fill.emSpread = 2.0f * radius / font.metrics.EmSize();
        fill.bias = 0.5f;
        fill.emSize = pixels;
    }

    const ui::FontOutline& outline = options.font.outline;
    const bool outlined = outline.IsVisible() && radius > 0.0f;
    if (outline.IsVisible() && !outlined && !font.warnedOutline) {
        font.warnedOutline = true;
        Log::Warning(LogScreenCanvasText,
                     "Prebaked font {Font} has no distance field, so its text is drawn without an "
                     "outline",
                     AssetId{options.font.font.id});
    }

    ui::PaintDistanceField edge = fill;
    float margin = 0.0f;
    if (outlined) {
        const float texel = pixels / font.metrics.EmSize();
        const float width = outline.size / texel;
        edge.bias = 0.5f - 0.5f * math::Min(width / radius, MaxOutlineRadius);
        // 칸은 글자에 꼭 맞으므로 외곽선만큼 넓힌다.
        margin = math::Min(width, PrebakedFontMetrics::DistanceFieldMargin) * texel;
    }

    if (options.shadow) {
        const bool thick = outlined && outline.applyToDropShadows;
        DrawQuads(font, position + options.shadowOffset, options.shadowColor, thick ? edge : fill,
                  thick ? margin : 0.0f);
    }

    if (outlined) {
        DrawQuads(font, position,
                  outline.color.Resolve(target_.list.Theme(), target_.list.ColorContext()), edge,
                  margin);
    }

    DrawQuads(font, position, options.color, fill, 0.0f);
}

} // namespace rocks
