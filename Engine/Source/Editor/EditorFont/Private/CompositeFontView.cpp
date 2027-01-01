#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CompositeFontView.h"

#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/FontSubTypeface.h>
#include <Object/ObjectRegistry.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace composite_font_view_file {

Result<void> CopyEntries(const TypefaceDesc& typeface, FontFamilyView& out) noexcept {
    for (usize index = 0; index < typeface.entries.Size(); ++index) {
        const TypefaceEntryDesc& entry = typeface.entries[index];
        if (auto added = out.entries.TryPushBack({.name = entry.name,
                                                  .face = entry.face.Handle(),
                                                  .subFaceIndex = entry.subFaceIndex});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadSub(ObjectRegistry& registry, const ObjectAccessContext& access,
                     FontFamilyView& out) noexcept {
    auto borrowed = registry.Resolve<FontSubTypeface>(access, out.ref.sub);
    auto read =
        borrowed ? borrowed.Value().Get() : Result<FontSubTypeface*>::Failure(borrowed.Error());
    if (!read) {
        // 읽지 못하는 것은 빈 자리로 보인다. 검사가 까닭을 알린다.
        return Result<void>::Success();
    }

    const FontSubTypeface& sub = *read.Value();
    out.scalingFactor = sub.scalingFactor;
    Result<void> copied = CopyEntries(sub.typeface, out);
    if (copied) {
        copied = out.displayName.TryAssign(sub.editorName.View());
    }

    if (copied) {
        copied = out.cultures.TryAppend(sub.cultures.View());
    }

    return copied ? out.ranges.TryAppend(sub.characterRanges.View()) : Move(copied);
}

} // namespace composite_font_view_file

} // namespace

using namespace composite_font_view_file;

usize FontFamilyView::IndexOfName(Name name, usize except) const noexcept {
    for (usize index = 0; index < entries.Size(); ++index) {
        if (index != except && entries[index].name == name) {
            return index;
        }
    }

    return entries.Size();
}

const FontFamilyView* CompositeFontView::Find(const FontFamilyRef& family) const noexcept {
    for (const FontFamilyView& candidate : families) {
        if (candidate.ref.IsSame(family)) {
            return &candidate;
        }
    }

    return nullptr;
}

Result<void> ReadCompositeFont(const TransactionHistory& history, ObjectHandle font,
                               CompositeFontView& out) noexcept {
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    Allocator& allocator = out.families.GetAllocator();
    out.families.Clear();
    Array<ObjectHandle> subs(allocator);
    {
        auto borrowed = registry.Resolve<Font>(access, font);
        auto read = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const Font& value = *read.Value();
        const CompositeFontDesc& composite = value.compositeFont;
        out.defaultSize = value.defaultSize;
        out.usesDefaultStyle = value.runtimeSource == FontRuntimeSource::DefaultStyle;
        out.usesLineOverrides = composite.enableAscentDescentOverride;

        FontFamilyView primary(allocator);
        FontFamilyView fallback(allocator);
        fallback.ref.kind = FontFamilyKind::Fallback;
        fallback.scalingFactor = composite.fallbackTypeface.scalingFactor;
        Result<void> copied = CopyEntries(composite.defaultTypeface, primary);
        if (copied) {
            copied = CopyEntries(composite.fallbackTypeface.typeface, fallback);
        }

        if (copied) {
            copied = out.families.TryPushBack(Move(primary));
        }

        if (copied) {
            copied = out.families.TryPushBack(Move(fallback));
        }

        if (copied) {
            copied = subs.TryAppend(composite.subTypefaces.View());
        }

        if (!copied) {
            return copied;
        }
    }

    for (usize index = 0; index < subs.Size(); ++index) {
        FontFamilyView family(allocator);
        family.ref = {.kind = FontFamilyKind::Sub,
                      .sub = subs[index],
                      .subIndex = static_cast<uint32>(index)};
        if (!family.ref.sub.IsNull()) {
            if (auto read = ReadSub(registry, access, family); !read) {
                return read;
            }
        }

        if (auto added = out.families.TryPushBack(Move(family)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
