#include <UiSampleContent/GalleryFontSample.h>

#include <Core/Text/NamePool.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/FontSubTypeface.generated.h>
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
constexpr FontCodePointRange GalleryHangulRanges[] = {
    {0x1100, 0x11FF}, {0x3130, 0x318F}, {0xAC00, 0xD7A3}};
constexpr FontCodePointRange GalleryArabicRanges[] = {
    {0x0600, 0x06FF}, {0x0750, 0x077F}, {0x08A0, 0x08FF}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}};

// owner의 typeface에 face의 subFace를 가리키는 entry 하나를 더한다.
Result<void> AddGalleryEntry(ObjectRegistry& objects, const ObjectAccessContext& access,
                             ObjectHandle owner, TypefaceDesc& typeface, ObjectHandle face,
                             int32 subFace) noexcept {
    auto name = objects.Names()->TryIntern(GalleryFontEntryName);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto added = objects.AddElement(access, owner, typeface.entries);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    TypefaceEntryDesc& entry = typeface.entries[added.Value()];
    entry.name = name.Value();
    entry.subFaceIndex = subFace;
    return objects.SetElementReference(access, owner, typeface.entries, added.Value(), entry.face,
                                       face);
}

// font에 ranges를 맡는 보조 typeface를 더한다.
Result<void> AddGallerySubTypeface(ObjectRegistry& objects, const ObjectAccessContext& access,
                                   ObjectHandle font, Font& owner, StringView name,
                                   Span<const FontCodePointRange> ranges, ObjectHandle face,
                                   int32 subFace) noexcept {
    auto made = objects.NewObject<FontSubTypeface>(access, TypeIdOf<FontSubTypeface>(), font, name);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ObjectHandle handle = made.Value().Handle();
    auto borrow = objects.ResolveForWrite<FontSubTypeface>(access, handle);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    FontSubTypeface& sub = *borrow.Value().Get().Value();
    if (auto filled = sub.characterRanges.TryAppend(ranges); !filled) {
        return filled;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto named = sub.editorName.TryAssign(name); !named) {
        return named;
    }
#endif

    if (auto added = AddGalleryEntry(objects, access, handle, sub.typeface, face, subFace);
        !added) {
        return added;
    }

    return objects.AddReference(access, font, owner.compositeFont.subTypefaces, handle);
}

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
    if (auto added = AddGalleryEntry(objects, access, font, owner.compositeFont.defaultTypeface,
                                     faces[static_cast<usize>(GalleryFontScript::Latin)], 0);
        !added) {
        return added;
    }

    if (auto added =
            AddGallerySubTypeface(objects, access, font, owner, "Hangul", GalleryHangulRanges,
                                  faces[static_cast<usize>(GalleryFontScript::Hangul)], 0);
        !added) {
        return added;
    }

    return AddGallerySubTypeface(objects, access, font, owner, "Arabic", GalleryArabicRanges,
                                 faces[static_cast<usize>(GalleryFontScript::Arabic)],
                                 GalleryArabicSubFace);
}

} // namespace rocks::ui
