#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontTypeEdits.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/FontSubTypeface.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// Docs/Design/Font 17.6절.
namespace rocks::editor {

namespace {

namespace font_type_edits_file {

Result<Guid> FieldIdOf(const TransactionHistory& history, ObjectHandle font,
                       StringView field) noexcept {
    PropertyPathBuffer path;
    const auto parsed = ParsePropertyPath(history.Registry(), history.Access(), font, field, path);
    return parsed ? Result<Guid>::Success(path.steps[0].fieldId)
                  : Result<Guid>::Failure(parsed.Error());
}

// 조합 글꼴을 빈 값으로 한다. 참조는 객체 밖에 임시 값을 만들지 않고 제자리에서 뗀다.
Result<void> ClearComposite(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle font, CompositeFontDesc& composite) noexcept {
    TypefaceDesc* const typefaces[] = {&composite.defaultTypeface,
                                       &composite.fallbackTypeface.typeface};
    for (TypefaceDesc* const typeface : typefaces) {
        if (auto cleared = registry.ClearElements(access, font, typeface->entries); !cleared) {
            return cleared;
        }
    }

    composite.fallbackTypeface.scalingFactor = 1.0f;
    composite.enableAscentDescentOverride = true;
    return registry.AssignReferences(access, font, composite.subTypefaces, {});
}

Result<void> ClearPrebaked(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle font, PrebakedFontData& prebaked) noexcept {
    if (auto cleared = registry.AssignReferences(access, font, prebaked.pages, {}); !cleared) {
        return cleared;
    }

    // 비운 참조 배열은 그대로 두고 나머지 값만 새 것으로 한다.
    const PrebakedFontData empty(registry.ObjectAllocator());
    prebaked.characters.Clear();
    prebaked.pageInfos.Clear();
    prebaked.codePointMap.Clear();
    prebaked.distanceFieldRadius = empty.distanceFieldRadius;
    prebaked.emScale = empty.emScale;
    prebaked.ascent = empty.ascent;
    prebaked.descent = empty.descent;
    prebaked.leading = empty.leading;
    prebaked.kerning = empty.kerning;
    return Result<void>::Success();
}

} // namespace font_type_edits_file

} // namespace

using namespace font_type_edits_file;

Result<void> MakeFontOnDemand(EditDocument& document, EditCommands& commands,
                              ObjectHandle font) noexcept {
    if (document.IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const TransactionHistory& history = document.History();
    ObjectRegistry& registry = history.Registry();
    const auto type = FieldIdOf(history, font, "cacheType");
    const auto prebaked = FieldIdOf(history, font, "prebaked");
    if (!type || !prebaked) {
        return Result<void>::Failure(!type ? type.Error() : prebaked.Error());
    }

    const Guid fields[] = {type.Value(), prebaked.Value()};
    const ObjectHandle targets[] = {font};
    const auto edit = [&](ObjectHandle target) noexcept -> Result<bool> {
        auto borrowed = registry.ResolveForWrite<Font>(history.Access(), target);
        auto value = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        if (value.Value()->cacheType == FontCacheType::OnDemand) {
            return Result<bool>::Success(false);
        }

        value.Value()->cacheType = FontCacheType::OnDemand;
        const auto cleared =
            ClearPrebaked(registry, history.Access(), target, value.Value()->prebaked);
        return cleared ? Result<bool>::Success(true) : Result<bool>::Failure(cleared.Error());
    };
    const CommandResult edited = commands.EditFields(
        {.document = document.Id()}, targets, fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&edit](ObjectHandle target, uint32) noexcept { return edit(target); }),
        FontTypeEditTitle);
    if (edited.IsSuccess()) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(edited.error != ErrorCode::None ? edited.error : ErrorCode::Busy);
}

PrebakedSwitchEdits::PrebakedSwitchEdits(Allocator& allocator, EditorPackageSet& packages,
                                         ObjectHandle font) noexcept
    : packages_(packages), font_(font), removed_(allocator) {
}

Result<void> PrebakedSwitchEdits::BeforeImport(TransactionHistory& history) noexcept {
    removed_.Clear();
    if (auto recorded = history.RecordObject(font_); !recorded) {
        return recorded;
    }

    ObjectRegistry& registry = history.Registry();
    auto borrowed = registry.ResolveForWrite<Font>(history.Access(), font_);
    auto value = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Font& font = *value.Value();
    const ObjectRefArray<FontSubTypeface>& subs = font.compositeFont.subTypefaces;
    for (usize index = 0; index < subs.Size(); ++index) {
        const ObjectHandle sub = subs[index];
        // 같은 객체가 두 번 있는 목록도 지울 때는 한 번이다.
        bool isNew = !sub.IsNull();
        for (const ObjectHandle before : removed_) {
            isNew = isNew && !(before == sub);
        }

        if (isNew) {
            if (auto kept = removed_.TryPushBack(sub); !kept) {
                return kept;
            }
        }
    }

    font.cacheType = FontCacheType::Prebaked;
    return ClearComposite(registry, history.Access(), font_, font.compositeFont);
}

Result<void> PrebakedSwitchEdits::AfterImport(TransactionHistory& history) noexcept {
    if (removed_.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto field = FieldIdOf(history, font_, "compositeFont");
    if (!field) {
        return Result<void>::Failure(field.Error());
    }

    Array<AssetSubobjectRemoval> objects(removed_.GetAllocator());
    for (const ObjectHandle sub : removed_) {
        if (auto added = objects.TryPushBack({sub, {font_, field.Value()}}); !added) {
            return added;
        }
    }

    return DestroyAssetSubobjectsRecorded(history, packages_, objects.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
