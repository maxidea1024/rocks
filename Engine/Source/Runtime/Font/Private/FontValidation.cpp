#include "FontChecker.h"

#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontConversions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontValidation.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

constexpr int32 MaxFontLineOverride = 100;
constexpr int32 MaxStrikeHeightPercent = 100;

bool IsLineOverrideInRange(int32 value) noexcept {
    return value >= -MaxFontLineOverride && value <= MaxFontLineOverride;
}

} // namespace

Result<void> ValidateFont(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle font, Array<FontIssue>& out) noexcept {
    auto borrowed = registry.Resolve<Font>(access, font);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    return FontChecker(registry, access, out).Check(*data.Value());
}

Result<void> ValidateFontFace(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle face, Array<FontFaceIssue>& out) noexcept {
    auto borrowed = registry.Resolve<FontFace>(access, face);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const FontFace& source = *data.Value();
    const auto addIf = [&out](bool wrong, FontFaceIssue issue) noexcept {
        return wrong ? out.TryPushBack(issue) : Result<void>::Success();
    };
    if (auto added =
            addIf(!IsLineOverrideInRange(source.ascentOverride), FontFaceIssue::AscentOutOfRange);
        !added) {
        return added;
    }

    if (auto added =
            addIf(!IsLineOverrideInRange(source.descentOverride), FontFaceIssue::DescentOutOfRange);
        !added) {
        return added;
    }

    if (auto added = addIf(source.strikeHeightPercent < 0 ||
                               source.strikeHeightPercent > MaxStrikeHeightPercent,
                           FontFaceIssue::StrikeHeightOutOfRange);
        !added) {
        return added;
    }

    return addIf(!text::IsValidFontDistanceFieldSettings(ToTextFont(source.distanceField)),
                 FontFaceIssue::InvalidDistanceField);
}

} // namespace rocks
