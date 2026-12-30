#include "FontAssetBuild.h"

#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/FontSubTypeface.generated.h>
#include <Object/ObjectRegistry.h>

namespace rocks::ui {

Result<void> AddFontEntries(ObjectRegistry& objects, const ObjectAccessContext& access,
                            ObjectHandle owner, TypefaceDesc& typeface,
                            Span<const FontEntrySource> entries) noexcept {
    for (const FontEntrySource& source : entries) {
        auto name = objects.Names()->TryIntern(source.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto added = objects.AddElement(access, owner, typeface.entries);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        TypefaceEntryDesc& entry = typeface.entries[added.Value()];
        entry.name = name.Value();
        entry.subFaceIndex = source.subFace;
        if (auto set = objects.SetElementReference(access, owner, typeface.entries, added.Value(),
                                                   entry.face, source.face);
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> AddFontSubTypeface(ObjectRegistry& objects, const ObjectAccessContext& access,
                                ObjectHandle font, Font& owner, StringView name,
                                Span<const text::CodePointRange> ranges,
                                Span<const FontEntrySource> entries) noexcept {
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
    for (const text::CodePointRange& range : ranges) {
        if (auto filled = sub.characterRanges.TryPushBack({range.first, range.last}); !filled) {
            return filled;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto named = sub.editorName.TryAssign(name); !named) {
        return named;
    }
#endif

    if (auto added = AddFontEntries(objects, access, handle, sub.typeface, entries); !added) {
        return added;
    }

    return objects.AddReference(access, font, owner.compositeFont.subTypefaces, handle);
}

} // namespace rocks::ui
