#include "FontSpecBuilder.h"

#include "FontLog.h"

#include <AssetRuntime/OutermostPackage.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontConversions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/FontValidation.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

FontSpecBuilder::FontSpecBuilder(Allocator& allocator, FontAssetProvider& provider,
                                 const AssetLease& font, Span<const AssetLease> dependencies,
                                 ResolvedFontSpec& out) noexcept
    : allocator_(allocator), provider_(provider), registry_(provider.assets_.Registry()),
      font_(font), dependencies_(dependencies), added_(allocator), out_(out) {
}

Result<void> FontSpecBuilder::Build(ObjectHandle font) noexcept {
    if (auto checked = CheckFont(font); !checked) {
        return checked;
    }

    auto borrowed = registry_.Resolve<Font>(registry_.OwnerAccess(), font);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const Font& source = *data.Value();
    if (source.cacheType != FontCacheType::OnDemand) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (source.runtimeSource == FontRuntimeSource::DefaultStyle) {
        out_.usesHostDefault_ = true;
        return Result<void>::Success();
    }

    return AddComposite(source.compositeFont);
}

Result<void> FontSpecBuilder::CheckFont(ObjectHandle font) noexcept {
    Array<FontIssue> issues(allocator_);
    if (auto checked = ValidateFont(registry_, registry_.OwnerAccess(), font, issues); !checked) {
        return checked;
    }

    bool wrong = false;
    for (const FontIssue& issue : issues) {
        if (!IsFontError(issue.kind)) {
            continue;
        }

        wrong = true;
        Log::Error(LogFont,
                   "Font {Asset} can't be used: {Issue} ({Part}, sub typeface {SubTypeface}, item "
                   "{Item})",
                   font_.Asset(), DescribeFontIssue(issue.kind), FontIssuePartName(issue.part),
                   issue.subTypeface, issue.item);
    }

    return wrong ? Result<void>::Failure(ErrorCode::InvalidArgument) : Result<void>::Success();
}

Result<void> FontSpecBuilder::CheckFace(ObjectHandle face, AssetId asset) noexcept {
    Array<FontFaceIssue> issues(allocator_);
    if (auto checked = ValidateFontFace(registry_, registry_.OwnerAccess(), face, issues);
        !checked) {
        return checked;
    }

    for (const FontFaceIssue issue : issues) {
        Log::Error(LogFont, "Font face {Asset} of font {Font} can't be used: {Issue}", asset,
                   font_.Asset(), DescribeFontFaceIssue(issue));
    }

    return issues.IsEmpty() ? Result<void>::Success()
                            : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> FontSpecBuilder::AddComposite(const CompositeFontDesc& composite) noexcept {
    if (auto reserved = Reserve(composite); !reserved) {
        return reserved;
    }

    useLineOverrides_ = composite.enableAscentDescentOverride;
    auto main = AddTypeface(composite.defaultTypeface);
    if (!main) {
        return Result<void>::Failure(main.Error());
    }

    auto fallback = AddTypeface(composite.fallbackTypeface.typeface);
    if (!fallback) {
        return Result<void>::Failure(fallback.Error());
    }

    for (usize index = 0; index < composite.subTypefaces.Size(); ++index) {
        if (auto added = AddSubTypeface(composite.subTypefaces[index]); !added) {
            return added;
        }
    }

    out_.composite_.defaultTypeface = main.Value();
    out_.composite_.fallbackTypeface = fallback.Value();
    out_.composite_.fallbackScalingFactor = composite.fallbackTypeface.scalingFactor;
    out_.composite_.subTypefaces = out_.subTypefaces_.View();
    return Result<void>::Success();
}

Result<void> FontSpecBuilder::Reserve(const CompositeFontDesc& composite) noexcept {
    usize entries = composite.defaultTypeface.entries.Size() +
                    composite.fallbackTypeface.typeface.entries.Size();
    usize ranges = 0;
    usize cultures = 0;
    for (usize index = 0; index < composite.subTypefaces.Size(); ++index) {
        auto borrowed = registry_.Resolve<FontSubTypeface>(registry_.OwnerAccess(),
                                                           composite.subTypefaces[index]);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        entries += data.Value()->typeface.entries.Size();
        ranges += data.Value()->characterRanges.Size();
        cultures += data.Value()->cultures.Size();
    }

    if (auto reserved = out_.strings_.TryReserve(entries + cultures); !reserved) {
        return reserved;
    }

    if (auto reserved = out_.entries_.TryReserve(entries); !reserved) {
        return reserved;
    }

    if (auto reserved = out_.ranges_.TryReserve(ranges); !reserved) {
        return reserved;
    }

    if (auto reserved = out_.cultures_.TryReserve(cultures); !reserved) {
        return reserved;
    }

    return out_.subTypefaces_.TryReserve(composite.subTypefaces.Size());
}

Result<void> FontSpecBuilder::AddSubTypeface(ObjectHandle subTypeface) noexcept {
    auto borrowed = registry_.Resolve<FontSubTypeface>(registry_.OwnerAccess(), subTypeface);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const FontSubTypeface& source = *data.Value();
    auto typeface = AddTypeface(source.typeface);
    if (!typeface) {
        return Result<void>::Failure(typeface.Error());
    }

    const usize firstRange = out_.ranges_.Size();
    for (const FontCodePointRange& range : source.characterRanges) {
        if (auto added = out_.ranges_.TryPushBack({.first = range.first, .last = range.last});
            !added) {
            return added;
        }
    }

    const usize firstCulture = out_.cultures_.Size();
    for (const Name culture : source.cultures) {
        auto text = AddName(culture);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = out_.cultures_.TryPushBack(text.Value()); !added) {
            return added;
        }
    }

    text::CompositeSubTypeface made;
    made.typeface = typeface.Value();
    made.scalingFactor = source.scalingFactor;
    made.ranges = out_.ranges_.View().Slice(firstRange, source.characterRanges.Size());
    made.cultures = out_.cultures_.View().Slice(firstCulture, source.cultures.Size());
    return out_.subTypefaces_.TryPushBack(made);
}

Result<Span<const text::CompositeTypefaceEntry>>
FontSpecBuilder::AddTypeface(const TypefaceDesc& typeface) noexcept {
    using Out = Result<Span<const text::CompositeTypefaceEntry>>;
    const usize first = out_.entries_.Size();
    for (usize index = 0; index < typeface.entries.Size(); ++index) {
        const TypefaceEntryDesc& entry = typeface.entries[index];
        auto name = AddName(entry.name);
        if (!name) {
            return Out::Failure(name.Error());
        }

        auto face = DescribeFace(entry.face.Handle(), entry.subFaceIndex);
        if (!face) {
            return Out::Failure(face.Error());
        }

        if (auto added =
                out_.entries_.TryPushBack({.name = name.Value(), .face = Move(face.Value())});
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(out_.entries_.View().Slice(first, typeface.entries.Size()));
}

Result<text::FontFaceDesc> FontSpecBuilder::DescribeFace(ObjectHandle face,
                                                         int32 subFaceIndex) noexcept {
    using Out = Result<text::FontFaceDesc>;
    auto lease = FindLease(face);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    if (auto checked = CheckFace(face, lease.Value()->Asset()); !checked) {
        return Out::Failure(checked.Error());
    }

    auto borrowedFace = registry_.Resolve<FontFace>(registry_.OwnerAccess(), face);
    if (!borrowedFace) {
        return Out::Failure(borrowedFace.Error());
    }

    auto faceData = borrowedFace.Value().Get();
    if (!faceData) {
        return Out::Failure(faceData.Error());
    }

    auto borrowedPackage =
        registry_.Resolve<Package>(registry_.OwnerAccess(), lease.Value()->Package());
    if (!borrowedPackage) {
        return Out::Failure(borrowedPackage.Error());
    }

    auto package = borrowedPackage.Value().Get();
    if (!package) {
        return Out::Failure(package.Error());
    }

    const FontFace& source = *faceData.Value();
    auto data = provider_.AcquireFace(*lease.Value(), *package.Value(), source);
    if (!data) {
        return Out::Failure(data.Error());
    }

    text::FontFaceDesc desc;
    desc.data = Move(data.Value());
    desc.subFaceIndex = subFaceIndex;
    desc.hinting = ToTextFont(source.hinting);
    desc.layoutMethod = ToTextFont(source.layoutMethod);
    // 쓰지 않는 값은 비워 둔다. 값이 다르면 다른 face로 치기 때문이다.
    if (useLineOverrides_ && source.overrideAscent) {
        desc.overrideAscent = true;
        desc.ascentOverride = source.ascentOverride;
    }

    if (useLineOverrides_ && source.overrideDescent) {
        desc.overrideDescent = true;
        desc.descentOverride = source.descentOverride;
    }

    desc.distanceField = ToTextFont(source.distanceField);
    return Out::Success(Move(desc));
}

Result<StringView> FontSpecBuilder::AddName(Name name) noexcept {
    using Out = Result<StringView>;
    if (name.IsNone()) {
        return Out::Success(StringView());
    }

    NamePool* names = registry_.Names();
    if (names == nullptr) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    auto text = names->Acquire(name);
    if (!text) {
        return Out::Failure(text.Error());
    }

    String copy(allocator_);
    if (auto assigned = copy.TryAssign(text.Value().View()); !assigned) {
        return Out::Failure(assigned.Error());
    }

    if (auto added = out_.strings_.TryPushBack(Move(copy)); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(out_.strings_.Last().View());
}

Result<const AssetLease*> FontSpecBuilder::FindLease(ObjectHandle face) noexcept {
    using Out = Result<const AssetLease*>;
    // 에셋 번호로 찾지 않는다. 같은 번호의 옛 판과 새 판이 함께 있을 수 있다.
    auto package = registry_.GetOutermost(registry_.OwnerAccess(), face);
    if (!package) {
        return Out::Failure(package.Error());
    }

    if (font_.Package() == package.Value()) {
        return Out::Success(&font_);
    }

    const Span<const AssetLease> added = added_.View();
    for (const Span<const AssetLease> leases : {dependencies_, added}) {
        for (const AssetLease& lease : leases) {
            if (lease.Package() == package.Value()) {
                return Out::Success(&lease);
            }
        }
    }

    auto asset = OutermostPackageId(registry_, registry_.OwnerAccess(), face);
    if (!asset) {
        return Out::Failure(asset.Error());
    }

    auto lease = provider_.assets_.AcquireResidentLease(asset.Value());
    const ErrorCode error = !lease                                       ? lease.Error()
                            : lease.Value().Package() == package.Value() ? ErrorCode::None
                                                                         : ErrorCode::NotFound;
    if (error != ErrorCode::None) {
        Log::Error(LogFont,
                   "Font {Font} can't use a face of {Asset}: its package isn't loaded "
                   "({Error})",
                   font_.Asset(), asset.Value(), ErrorCodeName(error));
        return Out::Failure(error);
    }

    if (auto kept = added_.TryPushBack(Move(lease.Value())); !kept) {
        return Out::Failure(kept.Error());
    }

    return Out::Success(&added_.Last());
}

} // namespace rocks
