#include "FontAssetSelfTest.h"

#include "GalleryMaterials.h"

#include <Core/Diagnostics/Log.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiWorld/UiAssetFonts.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogFontAssetSelfTest{"UiDemo.SelfTest"};

// 문자 하나와 그것을 그려야 할 face다(이름은 글꼴 파일에 적힌 것).
struct ExpectedFontFace {
    uint32 codePoint;
    StringView family;
    StringView style;
    text::FontFaceDataKind kind;
};

constexpr ExpectedFontFace ExpectedFontFaces[] = {
    // 처음 쓸 때 전체를 읽는다(LazyLoad).
    {'L', "Roboto Condensed", "Bold Italic", text::FontFaceDataKind::Deferred},
    // 필요한 부분만 읽는다(Stream).
    {0xB808, "NanumGothic", "ExtraBold", text::FontFaceDataKind::Stream},
    // 에셋과 함께 읽었다(Inline). collection의 두 번째 face다.
    {0x0627, "Noto Naskh Arabic", "Regular", text::FontFaceDataKind::Memory}};
constexpr usize ExpectedFontFaceCount = sizeof(ExpectedFontFaces) / sizeof(ExpectedFontFaces[0]);
// 폭을 견주는 라틴 글자다.
constexpr StringView LatinProbe = "Level";
// 폭이 다르다고 볼 차이다(기본 글꼴 폭의 비율).
constexpr float LatinWidthDifference = 0.02f;

bool Fail(StringView step) noexcept {
    Log::Error(LogFontAssetSelfTest, "Font asset {Step} check failed", step);
    return false;
}

// 구간이 codePoint를 덮는 보조 typeface(없으면 기본 typeface)의 첫 face 자료다.
const text::FontFaceData* FaceData(const text::CompositeFontSpec& spec, uint32 codePoint) noexcept {
    Span<const text::CompositeTypefaceEntry> typeface = spec.defaultTypeface;
    for (const text::CompositeSubTypeface& sub : spec.subTypefaces) {
        for (const text::CodePointRange& range : sub.ranges) {
            if (codePoint >= range.first && codePoint <= range.last) {
                typeface = sub.typeface;
            }
        }
    }

    return typeface.IsEmpty() ? nullptr : typeface[0].face.data.Get();
}

// 쿠킹한 글꼴을 푼 조합이 문자마다 맞는 face와 로딩 방식인지 본다.
bool CheckResolvedFaces(Allocator& allocator, const text::CompositeFontSpec& spec) noexcept {
    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        return Fail("text backend");
    }

    auto faces = text::FontFaceCache::TryCreate(allocator, Move(backend.Value()));
    if (!faces) {
        return Fail("face cache");
    }

    auto font = text::ResolvedCompositeFont::TryCreate(allocator, *faces.Value(), spec);
    if (!font) {
        return Fail("composite font");
    }

    for (const ExpectedFontFace& expected : ExpectedFontFaces) {
        // 이름이 빈 typeface는 첫 entry다.
        const text::FontSelection selection =
            font.Value()->Select(expected.codePoint, StringView(), text::FontFallback::None);
        const text::FontFaceName name = faces.Value()->Name(selection.face);
        const text::FontFaceData* data = FaceData(spec, expected.codePoint);
        if (selection.glyphIndex == 0 || selection.codePoint != expected.codePoint ||
            name.family != expected.family || name.style != expected.style || data == nullptr ||
            data->Kind() != expected.kind) {
            Log::Error(LogFontAssetSelfTest,
                       "Code point {CodePoint} drew with glyph {Glyph} of '{Family}' '{Style}' "
                       "(data kind {Kind}), expected '{ExpectedFamily}' '{ExpectedStyle}' (data "
                       "kind {ExpectedKind})",
                       expected.codePoint, selection.glyphIndex, name.family, name.style,
                       data != nullptr ? static_cast<int32>(data->Kind()) : -1, expected.family,
                       expected.style, static_cast<int32>(expected.kind));
            return Fail("resolved face");
        }
    }

    return true;
}

// 글자를 놓은 폭이다(클러스터 전진 폭의 합).
float ShapedWidth(const TextLabel& label) noexcept {
    float width = 0;
    for (const text::TextCluster& cluster : label.ShapedClusters()) {
        width += cluster.advance;
    }

    return width;
}

// asset 레이블이 쓴 face가 문자 수만큼이고, 같은 글을 기본 글꼴로 놓은 host 레이블의 face와 하나도
// 겹치지 않는지 본다.
bool CheckLabelFaces(const TextLabel& asset, const TextLabel& host) noexcept {
    SlotHandle used[ExpectedFontFaceCount] = {};
    usize count = 0;
    for (const LabelGlyph& glyph : asset.ShapedGlyphs()) {
        const SlotHandle face = glyph.glyph.source.face;
        for (const LabelGlyph& other : host.ShapedGlyphs()) {
            if (other.glyph.source.face == face) {
                return false;
            }
        }

        bool seen = false;
        for (usize index = 0; index < count; ++index) {
            seen = seen || used[index] == face;
        }

        if (seen) {
            continue;
        }

        if (count == ExpectedFontFaceCount) {
            return false;
        }

        used[count++] = face;
    }

    return count == ExpectedFontFaceCount && !host.ShapedGlyphs().IsEmpty();
}

} // namespace

bool VerifyFontAssets(Application& app, DockManager& area, GalleryWindow& gallery,
                      GalleryMaterials* materials, ManualClock& clock,
                      const Geometry& viewport) noexcept {
    const FontAssetSample& sample = gallery.FontAssets();
    if (materials == nullptr) {
        return sample.notice ? true : Fail("notice");
    }

    GalleryContext& context = gallery.Context();
    // 창 묶음의 프레임처럼 준비된 글꼴을 반영하고 배치한다.
    const auto frame = [&]() noexcept {
        clock.Advance(0);
        app.BeginFrame();
        const uint64 generation = context.text.ShapingGeneration(materials->FontSource());
        const bool reshape = context.text.BeginFrame();
        if (reshape || context.text.ShapingGeneration(materials->FontSource()) != generation) {
            app.InvalidateTextShaping();
        }

        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    if (sample.notice || !sample.normal || !sample.large || !sample.outlined) {
        return Fail("sample");
    }

    if (!area.ActivateTab(GalleryWindow::TextTab) || !frame() || !materials->SettleAssets() ||
        !frame()) {
        return Fail("tab");
    }

    const UiFontState state = materials->Fonts()->Find(materials->AssetKey(GalleryAsset::Font));
    if (state.status != UiAssetStatus::Ready || state.spec == nullptr) {
        return Fail("font state");
    }

    if (!CheckResolvedFaces(context.allocator, *state.spec)) {
        return false;
    }

    struct Check {
        const TextLabel& label;
        float size;
    };

    const Check checks[] = {{*sample.normal, NormalFontSize},
                            {*sample.large, LargeFontSize},
                            {*sample.outlined, LargeFontSize}};
    for (const Check& check : checks) {
        auto host = MakeText(context, context.strings.Get("sample.bidi"), {.size = check.size});
        if (!host || check.label.IsTextPending() || !CheckLabelFaces(check.label, *host.Value())) {
            return Fail("label face");
        }
    }

    auto host = MakeText(context, LatinProbe, LargeFont);
    auto asset = SharedPtr<TextLabel>::TryMake(context.allocator, context.allocator);
    if (!host || !asset ||
        !sample.shaper->ShapeStyled(
            *asset.Value(), LatinProbe,
            {.size = LargeFontSize, .font = materials->AssetKey(GalleryAsset::Font)})) {
        return Fail("Latin text");
    }

    const float hostWidth = ShapedWidth(*host.Value());
    const float assetWidth = ShapedWidth(*asset.Value());
    const float difference =
        assetWidth > hostWidth ? assetWidth - hostWidth : hostWidth - assetWidth;
    if (assetWidth <= 0 || difference <= hostWidth * LatinWidthDifference) {
        Log::Error(LogFontAssetSelfTest,
                   "Latin text is {AssetWidth} wide with the font asset and {HostWidth} with the "
                   "tool font",
                   assetWidth, hostWidth);
        return Fail("Latin width");
    }

    return area.ActivateTab(GalleryWindow::WidgetsTab) && frame();
}

} // namespace rocks::ui::gallery
