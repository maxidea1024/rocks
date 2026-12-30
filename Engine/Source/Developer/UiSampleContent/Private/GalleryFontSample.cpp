#include "FontAssetBuild.h"

#include <UiSampleContent/GalleryFontSample.h>

#include <Font/Font.generated.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

namespace {

constexpr usize GalleryFaceCount = static_cast<usize>(GalleryFontScript::Count);

constexpr GalleryFontFace GalleryFaceTable[GalleryFaceCount] = {
    {"/Game/Fonts/RobotoCondensed_BoldItalic",
     AssetId{Guid{0x0b70a0015c3e4d21ull, 0x9f6a0000000000a4ull}},
     "Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
     "RobotoCondensed-BoldItalic.ttf",
     "LazyLoad"},
    {"/Game/Fonts/NanumGothic_ExtraBold",
     AssetId{Guid{0x0b70a0015c3e4d21ull, 0x9f6a0000000000a5ull}},
     "Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/ofl/nanumgothic/"
     "NanumGothic-ExtraBold.ttf",
     "Stream"},
    {"/Game/Fonts/RobotoArabic", AssetId{Guid{0x0b70a0015c3e4d21ull, 0x9f6a0000000000a6ull}},
     "Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-NotoNaskhArabic.ttc",
     "Inline"}};

constexpr StringView GalleryFontEntryName = "Default";

// 보조 typeface의 문자 구간이다(한글 자모·호환 자모·음절, 아랍 문자와 표현형).
constexpr text::CodePointRange GalleryHangulRanges[] = {
    {0x1100, 0x11FF}, {0x3130, 0x318F}, {0xAC00, 0xD7A3}};
constexpr text::CodePointRange GalleryArabicRanges[] = {
    {0x0600, 0x06FF}, {0x0750, 0x077F}, {0x08A0, 0x08FF}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}};

} // namespace

Span<const GalleryFontFace> GalleryFontFaces() noexcept {
    return Span<const GalleryFontFace>(GalleryFaceTable, GalleryFaceCount);
}

Result<void> BuildGalleryFont(ObjectRegistry& objects, ObjectHandle font,
                              Span<const ObjectHandle> faces) noexcept {
    if (faces.Size() != GalleryFaceCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ObjectHandle face : faces) {
        if (face.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (objects.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<Font>(access, font);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    Font& owner = *borrow.Value().Get().Value();
    const FontEntrySource latin[] = {
        {GalleryFontEntryName, faces[static_cast<usize>(GalleryFontScript::Latin)]}};
    if (auto added =
            AddFontEntries(objects, access, font, owner.compositeFont.defaultTypeface, latin);
        !added) {
        return added;
    }

    const FontEntrySource hangul[] = {
        {GalleryFontEntryName, faces[static_cast<usize>(GalleryFontScript::Hangul)]}};
    if (auto added =
            AddFontSubTypeface(objects, access, font, owner, "Hangul", GalleryHangulRanges, hangul);
        !added) {
        return added;
    }

    const FontEntrySource arabic[] = {{GalleryFontEntryName,
                                       faces[static_cast<usize>(GalleryFontScript::Arabic)],
                                       GalleryArabicSubFace}};
    return AddFontSubTypeface(objects, access, font, owner, "Arabic", GalleryArabicRanges, arabic);
}

} // namespace rocks::ui
