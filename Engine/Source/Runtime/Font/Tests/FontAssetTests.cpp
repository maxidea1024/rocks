#include "FontAssetScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Font/FontConversions.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>

// 글꼴 에셋의 기본값과 저장 시험이다(Docs/Design/Font 10장 FV8).
using namespace rocks;
namespace font_asset_tests_file {

namespace {

using font_test::FontAssetScene;

constexpr uint8 FaceBytes[] = {0x00, 0x01, 0x00, 0x00, 0x7f, 0x80, 0xff};

// scene의 두 에셋의 모든 칸을 기본값과 다르게 채운다.
void FillEveryField(FontAssetScene& scene, asset_test::TestBulkSource& bulk) noexcept {
    FontFace& face = scene.EditFace();
    face.hinting = FontHinting::Monochrome;
    face.loadingPolicy = FontLoadingPolicy::Stream;
    face.layoutMethod = FontLayoutMethod::BoundingBox;
    face.overrideAscent = true;
    face.ascentOverride = -100;
    face.overrideDescent = true;
    face.descentOverride = 100;
    face.strikeHeightPercent = 45;
    face.distanceField.enabled = true;
    face.distanceField.sdfPpem = FontDistanceFieldPpem(8, 9, 10);
    face.distanceField.msdfPpem = FontDistanceFieldPpem(11, 12, 256);
    face.distanceField.overrideModes = true;
    face.distanceField.modeOverride.msdf = FontRasterMode::Sdf;
    face.distanceField.modeOverride.sdf = FontRasterMode::SdfApproximation;
    face.distanceField.modeOverride.sdfApproximation = FontRasterMode::Bitmap;
    face.sourceData = bulk.Add(1, FaceBytes);
#if ROCKS_WITH_EDITOR_DATA
    face.subFaceCount = 3;
#endif

    scene.AddDefaultEntry("Regular");
    scene.AddDefaultEntry("Bold", 2);
    scene.AddEntry<Font>(scene.font, scene.EditFont().compositeFont.fallbackTypeface.typeface,
                         "Fallback", scene.face, 1);
    const ObjectHandle sub = scene.AddSub("Hangul");
    REQUIRE(scene.ready);
    scene.AddEntry<FontSubTypeface>(sub, scene.EditSub(sub).typeface, "Regular", scene.face, 1);
    scene.AddPage({});
    scene.AddPage(scene.page);
    REQUIRE(scene.ready);

    FontSubTypeface& subTypeface = scene.EditSub(sub);
    subTypeface.scalingFactor = 1.25f;
    REQUIRE(subTypeface.characterRanges.TryPushBack(FontCodePointRange(0xAC00, 0xD7A3)));
    REQUIRE(subTypeface.characterRanges.TryPushBack(FontCodePointRange(0x10FFFF, 0x10FFFF)));
    REQUIRE(subTypeface.cultures.TryPushBack(scene.Intern("ko")));
    Font& font = scene.EditFont();
    font.cacheType = FontCacheType::Prebaked;
    font.runtimeSource = FontRuntimeSource::DefaultStyle;
    font.compositeFont.fallbackTypeface.scalingFactor = 0.75f;
    font.compositeFont.enableAscentDescentOverride = false;
    font.defaultSize = 1000;
    font.defaultTypeface = scene.Intern("Bold");
    FontCharacter character;
    character.startU = 1;
    character.startV = 2;
    character.sizeU = 3;
    character.sizeV = 4;
    character.pageIndex = 1;
    character.verticalOffset = -5;
    REQUIRE(font.prebaked.characters.TryPushBack(FontCharacter()));
    REQUIRE(font.prebaked.characters.TryPushBack(character));
    // UTF-16 한 단위에 들지 않는 문자다(FD7).
    REQUIRE(font.prebaked.codePointMap.Insert(uint32{0x1F600}, uint16{1}));
    font.prebaked.emScale = 1.5f;
    font.prebaked.ascent = 12.0f;
    font.prebaked.descent = 3.0f;
    font.prebaked.leading = 0.5f;
    font.prebaked.kerning = -1;
    font.scalingFactor = 2.0f;
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(subTypeface.editorName.TryAssign("Hangul"));
    PrebakedFontImportOptions& options = font.importOptions;
    options.face.asset = asset_test::FixedId(FontAssetScene::FacePackage);
    REQUIRE(options.sourceFile.TryAssign("Fonts/Pixel.ttf"));
    options.subFaceIndex = 1;
    options.height = 24.0f;
    options.antialiasing = false;
    options.bold = true;
    options.italic = true;
    options.underline = true;
    options.alphaOnly = true;
    options.foregroundColor = LinearColor(0.25f, 0.5f, 0.75f, 1.0f);
    options.dropShadow = true;
    options.characterSet = FontImportCharacterSet::Symbol;
    REQUIRE(options.characters.TryAssign("가나"));
    REQUIRE(options.unicodeRanges.TryPushBack(FontCodePointRange(0x20, 0x7E)));
    REQUIRE(options.charactersFile.TryAssign("Fonts/Used.txt"));
    options.printableOnly = true;
    options.includeAsciiRange = false;
    options.pageWidth = 512;
    options.pageMaxHeight = 1024;
    options.padding.x = 2;
    options.padding.y = 3;
    options.extendBox.top = 1;
    options.extendBox.bottom = 2;
    options.extendBox.left = 3;
    options.extendBox.right = 4;
    options.kerning = 5;
    options.distanceFieldAlpha = true;
    options.distanceFieldScale = 8;
    options.distanceFieldScanRadiusScale = 0.5f;
#endif
}

// registry에서 package의 대표 에셋을 찾는다.
template <class T>
T* Representative(ObjectRegistry& registry, ObjectHandle package) noexcept {
    auto found = registry.FindObject(registry.OwnerAccess(), package, StringView());
    return found ? asset_test::Pointer<T>(registry, found.Value()) : nullptr;
}

// scene의 세 패키지를 다른 Registry로 옮긴 것이다. 차례는 scene.packages와 같다.
struct LoadedPackages {
    RootRef<Object> roots[3];
    ObjectHandle handles[3];
};

// scene을 kind 형식으로 저장하고 env.target에 로드한다.
bool SaveAndLoad(FontAssetScene& scene, asset_test::TestBulkSource& bulk, PackageKind kind,
                 LoadedPackages& out) noexcept {
    asset_test::AssetEnv& env = scene.env;
    PackageWriteOptions options =
        kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
    options.bulkSource = &bulk;
    const uint64 ids[] = {FontAssetScene::FacePackage, FontAssetScene::PagePackage,
                          FontAssetScene::FontPackage};
    asset_test::TestResolver resolver;
    for (usize index = 0; index < 3; ++index) {
        Array<uint8> files[1] = {
            asset_test::Write(env.allocator, *env.source, scene.packages[index].Handle(), options)};
        if (files[0].IsEmpty() ||
            !asset_test::LoadAll(env, *env.target, files, kind, &resolver,
                                 Span<RootRef<Object>>(&out.roots[index], 1),
                                 Span<ObjectHandle>(&out.handles[index], 1))) {
            return false;
        }

        resolver.Add(asset_test::FixedId(ids[index]), out.handles[index]);
    }

    return true;
}

} // namespace

TEST(Font_DefaultsMatchUnreal) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    const FontFace& face = scene.EditFace();
    CHECK(face.hinting == FontHinting::Default);
    CHECK(face.loadingPolicy == FontLoadingPolicy::LazyLoad);
    CHECK(face.layoutMethod == FontLayoutMethod::Metrics);
    CHECK(!face.overrideAscent && face.ascentOverride == 0);
    CHECK(!face.overrideDescent && face.descentOverride == 0);
    CHECK(face.strikeHeightPercent == 60);
    CHECK(face.sourceData.IsEmpty());
    // 에셋의 거리장 기본값은 TextLayout의 기본값과 같다.
    CHECK(ToTextFont(face.distanceField) == text::FontDistanceFieldSettings());

    const Font& font = scene.EditFont();
    CHECK(font.cacheType == FontCacheType::OnDemand);
    CHECK(font.runtimeSource == FontRuntimeSource::Asset);
    CHECK(font.compositeFont.defaultTypeface.entries.IsEmpty());
    CHECK(font.compositeFont.fallbackTypeface.typeface.entries.IsEmpty());
    CHECK(font.compositeFont.fallbackTypeface.scalingFactor == 1.0f);
    CHECK(font.compositeFont.subTypefaces.IsEmpty());
    CHECK(font.compositeFont.enableAscentDescentOverride);
    CHECK(font.defaultSize == 9 && font.defaultTypeface.IsNone());
    CHECK(font.scalingFactor == 1.0f && font.prebaked.kerning == 0);
    CHECK(font.prebaked.characters.IsEmpty() && font.prebaked.pages.IsEmpty());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(face.subFaceCount == 0);
    const PrebakedFontImportOptions& options = font.importOptions;
    CHECK(options.height == 16.0f && options.antialiasing && options.includeAsciiRange);
    CHECK(!options.bold && !options.italic && !options.underline && !options.alphaOnly);
    CHECK(!options.dropShadow && !options.printableOnly && !options.distanceFieldAlpha);
    CHECK(options.foregroundColor == LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
    CHECK(options.characterSet == FontImportCharacterSet::Default);
    CHECK(options.pageWidth == 256 && options.pageMaxHeight == 256);
    CHECK(options.padding.x == 1 && options.padding.y == 1);
    CHECK(options.extendBox == FontBoxExtension() && options.kerning == 0);
    CHECK(options.distanceFieldScale == 16 && options.distanceFieldScanRadiusScale == 1.0f);
#endif
}

TEST(Font_SettingsConvertToTextLayout) {
    CHECK(ToTextFont(FontHinting::AutoLight) == text::FontHinting::AutoLight);
    CHECK(ToTextFont(FontHinting::None) == text::FontHinting::None);
    CHECK(ToTextFont(FontLayoutMethod::BoundingBox) == text::FontLayoutMethod::BoundingBox);
    CHECK(ToTextFont(FontRasterMode::SdfApproximation) == text::FontRasterMode::SdfApproximation);

    FontDistanceFieldSettings settings;
    settings.enabled = true;
    settings.sdfPpem = FontDistanceFieldPpem(8, 9, 10);
    settings.msdfPpem = FontDistanceFieldPpem(11, 12, 13);
    settings.overrideModes = true;
    settings.modeOverride.msdf = FontRasterMode::Bitmap;
    settings.modeOverride.sdf = FontRasterMode::Msdf;
    settings.modeOverride.sdfApproximation = FontRasterMode::Sdf;
    const text::FontDistanceFieldSettings converted = ToTextFont(settings);
    CHECK(converted.enabled && converted.overrideModes);
    CHECK((converted.sdfPpem == text::FontDistanceFieldPpem{8, 9, 10}));
    CHECK((converted.msdfPpem == text::FontDistanceFieldPpem{11, 12, 13}));
    CHECK(converted.modeOverride.msdf == text::FontRasterMode::Bitmap);
    CHECK(converted.modeOverride.sdf == text::FontRasterMode::Msdf);
    CHECK(converted.modeOverride.sdfApproximation == text::FontRasterMode::Sdf);
}

// 모든 칸이 에디터 패키지와 쿠킹 패키지를 거쳐도 그대로다. 저장하지 않는 칸과 에디터 칸만 다르다.
TEST(Font_EveryFieldSurvivesPackages) {
    for (PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        FontAssetScene scene;
        REQUIRE(scene.ready);
        asset_test::TestBulkSource bulk;
        FillEveryField(scene, bulk);
        REQUIRE(scene.ready);

        LoadedPackages loadedPackages;
        REQUIRE(SaveAndLoad(scene, bulk, kind, loadedPackages));
        const ObjectHandle(&handles)[3] = loadedPackages.handles;
        ObjectRegistry& target = *scene.env.target;
        const FontFace* face = Representative<FontFace>(target, handles[0]);
        const Font* font = Representative<Font>(target, handles[2]);
        REQUIRE(face != nullptr && font != nullptr);

        const FontFace& sourceFace = scene.EditFace();
        CHECK(face->hinting == sourceFace.hinting);
        CHECK(face->loadingPolicy == sourceFace.loadingPolicy);
        CHECK(face->layoutMethod == sourceFace.layoutMethod);
        CHECK(face->overrideAscent && face->ascentOverride == -100);
        CHECK(face->overrideDescent && face->descentOverride == 100);
        CHECK(face->strikeHeightPercent == 45);
        CHECK(face->distanceField == sourceFace.distanceField);
        CHECK(face->sourceData.SameContent(sourceFace.sourceData));
        auto bytes = asset_test::Pointer<Package>(target, handles[0])->BulkBytes(face->sourceData);
        REQUIRE(bytes);
        CHECK(asset_test::SameBytes(bytes.Value(), FaceBytes));

        const auto holds = [&](const StructRefArray<TypefaceEntryDesc>& entries, usize index,
                               StringView name, int32 subFace) noexcept {
            return index < entries.Size() && entries[index].name == scene.Intern(name) &&
                   entries[index].subFaceIndex == subFace &&
                   asset_test::Pointer<FontFace>(target, entries[index].face.Handle()) == face;
        };
        const CompositeFontDesc& composite = font->compositeFont;
        CHECK(composite.defaultTypeface.entries.Size() == 2);
        CHECK(holds(composite.defaultTypeface.entries, 0, "Regular", 0));
        CHECK(holds(composite.defaultTypeface.entries, 1, "Bold", 2));
        CHECK(composite.fallbackTypeface.typeface.entries.Size() == 1);
        CHECK(holds(composite.fallbackTypeface.typeface.entries, 0, "Fallback", 1));
        CHECK(composite.fallbackTypeface.scalingFactor == 0.75f);
        CHECK(!composite.enableAscentDescentOverride);
        REQUIRE(composite.subTypefaces.Size() == 1);
        const FontSubTypeface* sub =
            asset_test::Pointer<FontSubTypeface>(target, composite.subTypefaces[0]);
        REQUIRE(sub != nullptr);
        CHECK(sub->typeface.entries.Size() == 1 && holds(sub->typeface.entries, 0, "Regular", 1));
        CHECK(sub->scalingFactor == 1.25f);
        REQUIRE(sub->characterRanges.Size() == 2 && sub->cultures.Size() == 1);
        CHECK(sub->characterRanges[0] == FontCodePointRange(0xAC00, 0xD7A3));
        CHECK(sub->characterRanges[1] == FontCodePointRange(0x10FFFF, 0x10FFFF));
        CHECK(sub->cultures[0] == scene.Intern("ko"));

        CHECK(font->cacheType == FontCacheType::Prebaked);
        CHECK(font->runtimeSource == FontRuntimeSource::DefaultStyle);
        CHECK(font->defaultSize == 1000 && font->defaultTypeface == scene.Intern("Bold"));
        CHECK(font->scalingFactor == 2.0f);
        const PrebakedFontData& prebaked = font->prebaked;
        REQUIRE(prebaked.characters.Size() == 2 && prebaked.pages.Size() == 2);
        CHECK(prebaked.characters[0] == FontCharacter());
        CHECK(prebaked.characters[1] == scene.EditFont().prebaked.characters[1]);
        CHECK(prebaked.pages[0].IsNull());
        CHECK(asset_test::Pointer<Texture2D>(target, prebaked.pages[1]) ==
              Representative<Texture2D>(target, handles[1]));
        const uint16* mapped = prebaked.codePointMap.Find(0x1F600);
        CHECK(prebaked.codePointMap.Count() == 1 && mapped != nullptr && *mapped == 1);
        CHECK(prebaked.emScale == 1.5f && prebaked.ascent == 12.0f);
        CHECK(prebaked.descent == 3.0f && prebaked.leading == 0.5f && prebaked.kerning == -1);

#if ROCKS_WITH_EDITOR_DATA
        const bool editor = kind == PackageKind::Editor;
        CHECK(face->subFaceCount == (editor ? 3 : 0));
        CHECK(sub->editorName.View() == (editor ? StringView("Hangul") : StringView()));
        const PrebakedFontImportOptions& loaded = font->importOptions;
        CHECK(loaded.height == (editor ? 24.0f : 16.0f));
        if (!editor) {
            continue;
        }

        CHECK(loaded.face.asset == asset_test::FixedId(FontAssetScene::FacePackage));
        CHECK(loaded.sourceFile.View() == "Fonts/Pixel.ttf" && loaded.subFaceIndex == 1);
        CHECK(!loaded.antialiasing && loaded.bold && loaded.italic && loaded.underline);
        CHECK(loaded.alphaOnly && loaded.dropShadow && loaded.printableOnly);
        CHECK(!loaded.includeAsciiRange && loaded.distanceFieldAlpha);
        CHECK(loaded.foregroundColor == LinearColor(0.25f, 0.5f, 0.75f, 1.0f));
        CHECK(loaded.characterSet == FontImportCharacterSet::Symbol);
        CHECK(loaded.characters.View() == "가나");
        CHECK(loaded.unicodeRanges.Size() == 1 &&
              loaded.unicodeRanges[0] == FontCodePointRange(0x20, 0x7E));
        CHECK(loaded.charactersFile.View() == "Fonts/Used.txt");
        CHECK(loaded.pageWidth == 512 && loaded.pageMaxHeight == 1024);
        CHECK(loaded.padding == scene.EditFont().importOptions.padding);
        CHECK(loaded.extendBox == scene.EditFont().importOptions.extendBox);
        CHECK(loaded.kerning == 5 && loaded.distanceFieldScale == 8);
        CHECK(loaded.distanceFieldScanRadiusScale == 0.5f);
#endif
    }
}

// 잘못된 글꼴도 저장되고(FD28), 다시 읽은 것은 고쳐지지 않은 채 같은 잘못을 알린다.
TEST(Font_WrongFontsSurvivePackages) {
    for (PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        for (FontCacheType cacheType : {FontCacheType::OnDemand, FontCacheType::Prebaked}) {
            FontAssetScene scene;
            REQUIRE(scene.ready);
            Font& font = scene.EditFont();
            font.cacheType = cacheType;
            font.defaultSize = 0;
            font.scalingFactor = -1.0f;
            font.compositeFont.fallbackTypeface.scalingFactor = 0.0f;
            scene.AddEntry<Font>(scene.font, font.compositeFont.fallbackTypeface.typeface, "Same",
                                 {});
            scene.AddEntry<Font>(scene.font, font.compositeFont.fallbackTypeface.typeface, "Same",
                                 {});
            FontSubTypeface& sub = scene.EditSub(scene.AddSub("Wrong"));
            sub.scalingFactor = -2.0f;
            REQUIRE(sub.characterRanges.TryPushBack(FontCodePointRange(2, 1)));
            REQUIRE(sub.cultures.TryPushBack(Name()));
            ObjectRegistry& source = scene.Registry();
            REQUIRE(asset_test::WithBorrow<Font>(source, scene.font, [&](Font& data) noexcept {
                return source
                    .AddReference(source.OwnerAccess(), scene.font, data.compositeFont.subTypefaces,
                                  ObjectHandle())
                    .IsOk();
            }));
            scene.AddPage({});
            FontCharacter character;
            character.pageIndex = 7;
            character.sizeU = -1;
            REQUIRE(font.prebaked.characters.TryPushBack(character));
            REQUIRE(font.prebaked.codePointMap.Insert(uint32{0x110000}, uint16{9}));
            FontFace& face = scene.EditFace();
            face.ascentOverride = 500;
            face.strikeHeightPercent = -7;
            const Array<FontIssue> before = scene.Issues();
            REQUIRE(scene.ready && before.Size() > 3);

            asset_test::TestBulkSource bulk;
            LoadedPackages loaded;
            REQUIRE(SaveAndLoad(scene, bulk, kind, loaded));
            ObjectRegistry& target = *scene.env.target;
            const ObjectAccessContext& access = target.OwnerAccess();
            auto loadedFont = target.FindObject(access, loaded.handles[2], StringView());
            REQUIRE(loadedFont);
            Array<FontIssue> after(scene.env.allocator);
            REQUIRE(ValidateFont(target, access, loadedFont.Value(), after));
            REQUIRE(after.Size() == before.Size());
            for (usize index = 0; index < before.Size(); ++index) {
                CHECK(after[index] == before[index]);
            }

            const FontFace* loadedFace = Representative<FontFace>(target, loaded.handles[0]);
            REQUIRE(loadedFace != nullptr);
            CHECK(loadedFace->ascentOverride == 500 && loadedFace->strikeHeightPercent == -7);
        }
    }
}

} // namespace font_asset_tests_file
