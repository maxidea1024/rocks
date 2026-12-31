#include "FontAssetBuild.h"

#include <UiSampleContent/EngineFontContent.h>

#include <Core/Containers/Array.h>
#include <Font/Font.generated.h>
#include <Object/ObjectRegistry.h>
#include <ToolFontSet/ToolFontSet.h>

namespace rocks::ui {

namespace {

constexpr EngineFontFace EngineFaceTable[] = {
    {"/Engine/Fonts/Faces/Roboto_Regular",
     AssetId{Guid{0x658a85a053ef4d5bull, 0x87506c27a5b1abc9ull}}, "/Roboto-Regular.ttf"},
    {"/Engine/Fonts/Faces/Roboto_Italic",
     AssetId{Guid{0x90b41ae0f70640c4ull, 0x9573f5e75d59966eull}}, "/Roboto-Italic.ttf"},
    {"/Engine/Fonts/Faces/Roboto_Bold", AssetId{Guid{0xbede62ca9efb4babull, 0x8fab328cb044cb41ull}},
     "/Roboto-Bold.ttf"},
    {"/Engine/Fonts/Faces/Roboto_BoldItalic",
     AssetId{Guid{0x981a1b7780af4ad8ull, 0xad6c124a16a36b10ull}}, "/Roboto-BoldItalic.ttf"},
    {"/Engine/Fonts/Faces/Roboto_BoldCondensed",
     AssetId{Guid{0x7b888b9254de42aeull, 0xaadf7b7b0c6b5082ull}}, "/RobotoCondensed-Bold.ttf"},
    {"/Engine/Fonts/Faces/Roboto_BoldCondensedItalic",
     AssetId{Guid{0x5cc053febe4b499dull, 0xb18acd1f3bb66187ull}},
     "/RobotoCondensed-BoldItalic.ttf"},
    {"/Engine/Fonts/Faces/Roboto_Black",
     AssetId{Guid{0xa99d1b1ca4534ffbull, 0x949f84a3e82eecc4ull}}, "/Roboto-Black.ttf"},
    {"/Engine/Fonts/Faces/Roboto_BlackItalic",
     AssetId{Guid{0x943b8564daf14229ull, 0xbf1286382f151472ull}}, "/Roboto-BlackItalic.ttf"},
    {"/Engine/Fonts/Faces/Roboto_Medium",
     AssetId{Guid{0x6c7f454aa2f24255ull, 0x96759359b03d8623ull}}, "/Roboto-Medium.ttf"},
    {"/Engine/Fonts/Faces/Roboto_Light",
     AssetId{Guid{0x2c2a771584384a26ull, 0xa8f0e856c8c2df94ull}}, "/Roboto-Light.ttf"},
    {"/Engine/Fonts/Faces/Roboto_VeryLight",
     AssetId{Guid{0x4c62ec0ec5d64a3eull, 0xafa2b9e1b0d48165ull}}, "/Roboto-Light.ttf",
     text::FontHinting::Auto},
    {"/Engine/Fonts/Faces/DroidSansMono",
     AssetId{Guid{0xc592b9b5ac034d8cull, 0x86568fff9495ca2bull}}, "/DroidSansMono.ttf"},
    {"/Engine/Fonts/Faces/DroidSansFallback",
     AssetId{Guid{0x39f5b07a7c7f4b7full, 0x9599bbae6df56ac5ull}}, "/DroidSansFallback.ttf"},
    {"/Engine/Fonts/Faces/NotoNaskhArabic",
     AssetId{Guid{0x9cdf6d8267274402ull, 0x8b44266e3a1c3ab4ull}}, "/NotoNaskhArabic-wght.ttf"}};

constexpr usize EngineFaceCount = sizeof(EngineFaceTable) / sizeof(EngineFaceTable[0]);

// 게임에 넣는 보조 typeface의 이름이다(ToolFontSet 순서에서 한글을 뺀 것).
constexpr StringView EngineSubTypefaceNames[] = {"Symbols", "Arabic"};
constexpr usize EngineSubTypefaceCount =
    sizeof(EngineSubTypefaceNames) / sizeof(EngineSubTypefaceNames[0]);

bool IsSameFace(const EngineFontFace& face, const ToolFontFace& tool) noexcept {
    return tool.hinting == face.hinting &&
           tool.path.EndsWith(face.fileName, StringComparison::CaseSensitive);
}

// 한글을 맡는 보조 typeface인지다. UE처럼 게임에는 넣지 않는다.
bool IsHangulSubTypeface(const ToolFontSubTypeface& sub) noexcept {
    constexpr uint32 FirstSyllable = 0xAC00;
    for (const text::CodePointRange& range : sub.ranges) {
        if (range.first <= FirstSyllable && FirstSyllable <= range.last) {
            return true;
        }
    }

    return false;
}

// tools에서 face와 짝인 것의 경로다. 없으면 비어 있다.
StringView FindSource(Span<const ToolFontFace> tools, const EngineFontFace& face) noexcept {
    for (const ToolFontFace& tool : tools) {
        if (IsSameFace(face, tool)) {
            return tool.path;
        }
    }

    return {};
}

// tools의 face마다 짝인 에셋(faces — EngineFontFaces 순)을 찾아 entries에 더한다.
Result<void> CollectEntries(Span<const ToolFontFace> tools, Span<const ObjectHandle> faces,
                            Array<FontEntrySource>& entries) noexcept {
    entries.Clear();
    for (const ToolFontFace& tool : tools) {
        usize index = 0;
        while (index < EngineFaceCount && !IsSameFace(EngineFaceTable[index], tool)) {
            ++index;
        }

        if (index == EngineFaceCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = entries.TryPushBack({tool.typeface, faces[index]}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Span<const EngineFontFace> EngineFontFaces() noexcept {
    return Span<const EngineFontFace>(EngineFaceTable, EngineFaceCount);
}

StringView EngineFontSourceFile(const EngineFontFace& face) noexcept {
    const ToolFontLayout& layout = ToolFontSet::Layout();
    StringView source = FindSource(layout.defaultTypeface, face);
    if (source.IsEmpty()) {
        source = FindSource(layout.fallbackTypeface, face);
    }

    for (usize index = 0; source.IsEmpty() && index < layout.subTypefaces.Size(); ++index) {
        source = FindSource(layout.subTypefaces[index].faces, face);
    }

    return source;
}

StringView EngineTextLibraryDataFile() noexcept {
    return ToolFontSet::Layout().icuData;
}

Result<void> BuildEngineFont(ObjectRegistry& objects, ObjectHandle font,
                             Span<const ObjectHandle> faces) noexcept {
    if (faces.Size() != EngineFaceCount) {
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
    const ToolFontLayout& layout = ToolFontSet::Layout();
    Array<FontEntrySource> entries(objects.ObjectAllocator());
    const auto addTypeface = [&](Span<const ToolFontFace> tools,
                                 TypefaceDesc& typeface) noexcept -> Result<void> {
        if (auto collected = CollectEntries(tools, faces, entries); !collected) {
            return collected;
        }

        return AddFontEntries(objects, access, font, typeface, entries.View());
    };
    if (auto added = addTypeface(layout.defaultTypeface, owner.compositeFont.defaultTypeface);
        !added) {
        return added;
    }

    if (auto added =
            addTypeface(layout.fallbackTypeface, owner.compositeFont.fallbackTypeface.typeface);
        !added) {
        return added;
    }

    usize count = 0;
    for (const ToolFontSubTypeface& sub : layout.subTypefaces) {
        if (IsHangulSubTypeface(sub)) {
            continue;
        }

        // 도구 글꼴에 보조가 늘면 이름을 정해야 한다.
        if (count == EngineSubTypefaceCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto collected = CollectEntries(sub.faces, faces, entries); !collected) {
            return collected;
        }

        if (auto added =
                AddFontSubTypeface(objects, access, font, owner, EngineSubTypefaceNames[count],
                                   sub.ranges, entries.View());
            !added) {
            return added;
        }

        ++count;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
