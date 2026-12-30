#include "FontChecker.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Name.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontFace.generated.h>
#include <Font/FontSubTypeface.generated.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>

namespace rocks {

namespace {

constexpr uint32 MaxFontCodePoint = 0x10FFFF;
constexpr int32 MinDefaultFontSize = 1;
constexpr int32 MaxDefaultFontSize = 1000;

// 참조를 읽지 못한 까닭이 데이터의 잘못인지다. 나머지는 읽기 자체의 실패다.
bool IsBrokenFontReference(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle ||
           error == ErrorCode::TypeMismatch;
}

} // namespace

Result<void> FontChecker::Add(Kind kind, usize item) noexcept {
    return issues_.TryPushBack(FontIssue{kind, part_, subTypeface_, static_cast<uint32>(item)});
}

Result<void> FontChecker::AddIf(bool condition, Kind kind, usize item) noexcept {
    return condition ? Add(kind, item) : Result<void>::Success();
}

Result<void> FontChecker::Check(const Font& font) noexcept {
    part_ = Part::Font;
    if (auto added =
            AddIf(font.defaultSize < MinDefaultFontSize || font.defaultSize > MaxDefaultFontSize,
                  Kind::DefaultSizeOutOfRange);
        !added) {
        return added;
    }

    if (font.cacheType == FontCacheType::Prebaked) {
        if (auto checked = CheckScaling(font.scalingFactor); !checked) {
            return checked;
        }

        return CheckPrebaked(font.prebaked);
    }

    return font.runtimeSource == FontRuntimeSource::Asset ? CheckComposite(font.compositeFont)
                                                          : Result<void>::Success();
}

Result<void> FontChecker::CheckComposite(const CompositeFontDesc& composite) noexcept {
    part_ = Part::DefaultTypeface;
    if (auto added = AddIf(composite.defaultTypeface.entries.IsEmpty(), Kind::EmptyDefaultTypeface);
        !added) {
        return added;
    }

    if (auto checked = CheckEntries(composite.defaultTypeface); !checked) {
        return checked;
    }

    part_ = Part::FallbackTypeface;
    if (auto checked = CheckScaling(composite.fallbackTypeface.scalingFactor); !checked) {
        return checked;
    }

    if (auto checked = CheckEntries(composite.fallbackTypeface.typeface); !checked) {
        return checked;
    }

    part_ = Part::SubTypeface;
    for (usize index = 0; index < composite.subTypefaces.Size(); ++index) {
        subTypeface_ = static_cast<uint32>(index);
        if (auto checked = CheckSubTypeface(composite.subTypefaces[index]); !checked) {
            return checked;
        }
    }

    subTypeface_ = 0;
    return Result<void>::Success();
}

Result<void> FontChecker::CheckSubTypeface(ObjectHandle subTypeface) noexcept {
    if (subTypeface.IsNull()) {
        return Add(Kind::EmptySubTypeface);
    }

    auto borrowed = registry_.Resolve<FontSubTypeface>(access_, subTypeface);
    if (!borrowed) {
        return IsBrokenFontReference(borrowed.Error()) ? Add(Kind::EmptySubTypeface)
                                                       : Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const FontSubTypeface& source = *data.Value();
    if (auto added = AddIf(source.typeface.entries.IsEmpty(), Kind::EmptySubTypeface); !added) {
        return added;
    }

    if (auto checked = CheckScaling(source.scalingFactor); !checked) {
        return checked;
    }

    if (auto checked = CheckEntries(source.typeface); !checked) {
        return checked;
    }

    for (usize index = 0; index < source.characterRanges.Size(); ++index) {
        const FontCodePointRange range = source.characterRanges[index];
        if (auto added = AddIf(range.first > range.last || range.last > MaxFontCodePoint,
                               Kind::InvalidCharacterRange, index);
            !added) {
            return added;
        }
    }

    for (usize index = 0; index < source.cultures.Size(); ++index) {
        const Name culture = source.cultures[index];
        if (culture.IsNone()) {
            if (auto added = Add(Kind::EmptyCulture, index); !added) {
                return added;
            }

            continue;
        }

        bool repeated = false;
        for (usize earlier = 0; earlier < index && !repeated; ++earlier) {
            repeated = source.cultures[earlier] == culture;
        }

        if (auto added = AddIf(repeated, Kind::RepeatedCulture, index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FontChecker::CheckEntries(const TypefaceDesc& typeface) noexcept {
    for (usize index = 0; index < typeface.entries.Size(); ++index) {
        const TypefaceEntryDesc& entry = typeface.entries[index];
        bool repeated = false;
        for (usize earlier = 0; earlier < index && !repeated; ++earlier) {
            repeated = typeface.entries[earlier].name == entry.name;
        }

        if (auto added = AddIf(repeated, Kind::RepeatedEntryName, index); !added) {
            return added;
        }

        if (auto checked = CheckFace(entry.face.Handle(), entry.subFaceIndex, index); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<void> FontChecker::CheckFace(ObjectHandle face, int32 subFaceIndex, usize item) noexcept {
    if (face.IsNull()) {
        return Add(Kind::UnreadableFace, item);
    }

    auto borrowed = registry_.Resolve<FontFace>(access_, face);
    if (!borrowed) {
        return IsBrokenFontReference(borrowed.Error()) ? Add(Kind::UnreadableFace, item)
                                                       : Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    // 음수는 수를 몰라도 잘못이다. 쿠킹한 face는 수를 갖고 있지 않다.
#if ROCKS_WITH_EDITOR_DATA
    const int32 count = data.Value()->subFaceCount;
#else
    constexpr int32 count = 0;
#endif
    if (subFaceIndex < 0 || (count > 0 && subFaceIndex >= count)) {
        return Add(Kind::SubFaceOutOfRange, item);
    }

    return AddIf(count <= 0, Kind::SubFaceCountUnknown, item);
}

Result<void> FontChecker::CheckScaling(float scaling) noexcept {
    return AddIf(!math::IsFinite(scaling) || scaling <= 0.0f, Kind::ScalingNotPositive);
}

Result<void> FontChecker::CheckPrebaked(const PrebakedFontData& prebaked) noexcept {
    part_ = Part::Prebaked;
    const bool finite = math::IsFinite(prebaked.emScale) && math::IsFinite(prebaked.ascent) &&
                        math::IsFinite(prebaked.descent) && math::IsFinite(prebaked.leading);
    if (auto added = AddIf(!finite, Kind::MetricNotFinite); !added) {
        return added;
    }

    for (usize index = 0; index < prebaked.pages.Size(); ++index) {
        const ObjectHandle page = prebaked.pages[index];
        bool readable = !page.IsNull();
        if (readable) {
            auto borrowed = registry_.Resolve<Texture2D>(access_, page);
            if (!borrowed && !IsBrokenFontReference(borrowed.Error())) {
                return Result<void>::Failure(borrowed.Error());
            }

            readable = static_cast<bool>(borrowed);
        }

        if (auto added = AddIf(!readable, Kind::UnreadablePage, index); !added) {
            return added;
        }
    }

    for (usize index = 0; index < prebaked.characters.Size(); ++index) {
        const FontCharacter& character = prebaked.characters[index];
        if (auto added = AddIf(character.pageIndex >= prebaked.pages.Size(),
                               Kind::CharacterPageOutOfRange, index);
            !added) {
            return added;
        }

        const bool negative = character.startU < 0 || character.startV < 0 || character.sizeU < 0 ||
                              character.sizeV < 0;
        if (auto added = AddIf(negative, Kind::NegativeCharacterBox, index); !added) {
            return added;
        }
    }

    for (const auto& mapping : prebaked.codePointMap) {
        if (auto added =
                AddIf(mapping.key > MaxFontCodePoint || mapping.value >= prebaked.characters.Size(),
                      Kind::InvalidCodePointMapping, mapping.key);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
