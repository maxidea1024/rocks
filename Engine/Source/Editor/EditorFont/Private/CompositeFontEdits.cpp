#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CompositeFontEdits.h"

#include "EditorFontLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/FontSubTypeface.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace composite_font_edits_file {

constexpr StringView CompositeField = "compositeFont";
constexpr StringView DefaultEntryName = "Font";
constexpr StringView SubTypefaceName = "SubTypeface";

Result<void> ToResult(const CommandResult& result) noexcept {
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    // 까닭만 있고 오류가 없는 거부도 있다.
    return Result<void>::Failure(result.error != ErrorCode::None ? result.error : ErrorCode::Busy);
}

FieldValue ScalingValue(Allocator& allocator, float value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Float32;
    field.float32 = value;
    return field;
}

bool IsValidScaling(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

} // namespace composite_font_edits_file

} // namespace

using namespace composite_font_edits_file;

CompositeFontEdits::CompositeFontEdits(Allocator& allocator,
                                       const CompositeFontEditArgs& args) noexcept
    : allocator_(allocator), args_(args) {
}

CompositeFontEdits::~CompositeFontEdits() noexcept {
    CancelScaling();
}

bool CompositeFontEdits::CanEdit() const noexcept {
    return !args_.document->IsReadOnly();
}

Result<void> CompositeFontEdits::CheckListed(const FontFamilyRef& family) const noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return read;
    }

    return view.Find(family) != nullptr ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::NotFound);
}

template <class T, class Write>
Result<void> CompositeFontEdits::EditObject(ObjectHandle object, StringView field, StringView title,
                                            uint64 transaction, Write&& write) noexcept {
    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const TransactionHistory& history = args_.document->History();
    ObjectRegistry& registry = history.Registry();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(registry, history.Access(), object, field, path); !parsed) {
        return parsed;
    }

    auto body = [&](ObjectHandle target) noexcept -> Result<bool> {
        auto borrowed = registry.ResolveForWrite<T>(history.Access(), target);
        auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
        return value ? write(*value.Value()) : Result<bool>::Failure(value.Error());
    };
    const Guid fields[] = {path.steps[0].fieldId};
    const ObjectHandle targets[] = {object};
    const CommandHeader header{.document = args_.document->Id(), .transactionId = transaction};
    return ToResult(args_.commands->EditFields(
        header, targets, fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&body](ObjectHandle target, uint32) noexcept { return body(target); }),
        title));
}

template <class Write>
Result<void> CompositeFontEdits::EditTypeface(const FontFamilyRef& family, StringView title,
                                              Write&& write) noexcept {
    if (family.kind == FontFamilyKind::Sub) {
        if (family.sub.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return EditObject<FontSubTypeface>(
            family.sub, "typeface", title, 0,
            [&](FontSubTypeface& sub) noexcept { return write(family.sub, sub.typeface); });
    }

    return EditObject<Font>(args_.font, CompositeField, title, 0, [&](Font& font) noexcept {
        CompositeFontDesc& composite = font.compositeFont;
        return write(args_.font, family.kind == FontFamilyKind::Default
                                     ? composite.defaultTypeface
                                     : composite.fallbackTypeface.typeface);
    });
}

template <class Write>
Result<void> CompositeFontEdits::EditEntry(const TypefaceEntryRef& entry, StringView title,
                                           Write&& write) noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return read;
    }

    // 명령을 열기 전에 본다. 연 뒤에 실패하면 실패한 편집으로 남는다.
    const FontFamilyView* const family = view.Find(entry.family);
    if (family == nullptr || entry.index >= family->entries.Size() ||
        !(family->entries[entry.index] == entry.seen)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return EditTypeface(entry.family, title, Forward<Write>(write));
}

template <class Write>
Result<void> CompositeFontEdits::EditSub(const FontFamilyRef& family, StringView field,
                                         StringView title, Write&& write) noexcept {
    if (family.kind != FontFamilyKind::Sub || family.sub.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto listed = CheckListed(family); !listed) {
        return listed;
    }

    return EditObject<FontSubTypeface>(family.sub, field, title, 0, Forward<Write>(write));
}

Result<uint32> CompositeFontEdits::AppendEntry(const FontFamilyRef& family, Name name,
                                               StringView title) noexcept {
    const TransactionHistory& history = args_.document->History();
    uint32 at = 0;
    const auto edited = EditTypeface(
        family, title, [&](ObjectHandle owner, TypefaceDesc& typeface) noexcept -> Result<bool> {
            auto index = history.Registry().AddElement(history.Access(), owner, typeface.entries);
            if (!index) {
                return Result<bool>::Failure(index.Error());
            }

            typeface.entries[index.Value()].name = name;
            at = static_cast<uint32>(index.Value());
            return Result<bool>::Success(true);
        });
    return edited ? Result<uint32>::Success(at) : Result<uint32>::Failure(edited.Error());
}

Result<uint32> CompositeFontEdits::AddEntry(const FontFamilyRef& family) noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return Result<uint32>::Failure(read.Error());
    }

    const FontFamilyView* const shown = view.Find(family);
    if (shown == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    NamePool& names = *args_.document->History().Registry().Names();
    auto name = names.TryIntern(DefaultEntryName);
    // entry마다 이름이 하나이므로 수보다 많이 시도할 일이 없다.
    for (usize number = 2; name && shown->IndexOfName(name.Value()) != shown->entries.Size();
         ++number) {
        const auto text = TryFormat(allocator_, "{}_{}", DefaultEntryName, number);
        if (!text) {
            return Result<uint32>::Failure(text.Error());
        }

        name = names.TryIntern(text.Value().View());
    }

    return name ? AppendEntry(family, name.Value(), "Add Font")
                : Result<uint32>::Failure(name.Error());
}

Result<uint32> CompositeFontEdits::AddOverride(const FontFamilyRef& family, Name name) noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return Result<uint32>::Failure(read.Error());
    }

    const FontFamilyView* const shown = view.Find(family);
    if (shown == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    if (shown->IndexOfName(name) != shown->entries.Size()) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    return AppendEntry(family, name, "Add Font Override");
}

Result<void> CompositeFontEdits::RemoveEntry(const TypefaceEntryRef& entry) noexcept {
    const TransactionHistory& history = args_.document->History();
    return EditEntry(entry, "Delete Font",
                     [&](ObjectHandle owner, TypefaceDesc& typeface) noexcept -> Result<bool> {
                         const auto removed = history.Registry().RemoveElementAt(
                             history.Access(), owner, typeface.entries, entry.index);
                         return removed ? Result<bool>::Success(true)
                                        : Result<bool>::Failure(removed.Error());
                     });
}

Result<void> CompositeFontEdits::RenameEntry(const TypefaceEntryRef& entry,
                                             StringView name) noexcept {
    const auto interned = args_.document->History().Registry().Names()->TryIntern(name);
    if (!interned) {
        return Result<void>::Failure(interned.Error());
    }

    return EditEntry(entry, "Rename Font",
                     [&](ObjectHandle, TypefaceDesc& typeface) noexcept -> Result<bool> {
                         Name& target = typeface.entries[entry.index].name;
                         const bool changes = !(target == interned.Value());
                         target = interned.Value();
                         return Result<bool>::Success(changes);
                     });
}

Result<void> CompositeFontEdits::SetEntryFace(const TypefaceEntryRef& entry,
                                              ObjectHandle face) noexcept {
    const TransactionHistory& history = args_.document->History();
    return EditEntry(entry, "Set Font Face Asset",
                     [&](ObjectHandle owner, TypefaceDesc& typeface) noexcept -> Result<bool> {
                         TypefaceEntryDesc& target = typeface.entries[entry.index];
                         if (target.face.Handle() == face) {
                             return Result<bool>::Success(false);
                         }

                         const auto set = history.Registry().SetElementReference(
                             history.Access(), owner, typeface.entries, entry.index, target.face,
                             face);
                         if (!set) {
                             return Result<bool>::Failure(set.Error());
                         }

                         target.subFaceIndex = 0;
                         return Result<bool>::Success(true);
                     });
}

Result<void> CompositeFontEdits::SetEntrySubFace(const TypefaceEntryRef& entry,
                                                 int32 subFaceIndex) noexcept {
    return EditEntry(entry, "Change Sub-Face",
                     [&](ObjectHandle, TypefaceDesc& typeface) noexcept -> Result<bool> {
                         int32& target = typeface.entries[entry.index].subFaceIndex;
                         const bool changes = target != subFaceIndex;
                         target = subFaceIndex;
                         return Result<bool>::Success(changes);
                     });
}

Result<void> CompositeFontEdits::SetScaling(const FontFamilyRef& family, float scaling) noexcept {
    if (!IsValidScaling(scaling) || family.kind == FontFamilyKind::Default) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto assign = [scaling](float& target) noexcept {
        const bool changes = target != scaling;
        target = scaling;
        return Result<bool>::Success(changes);
    };
    constexpr StringView Title = "Set Scaling Factor";
    return family.kind == FontFamilyKind::Fallback
               ? EditObject<Font>(args_.font, CompositeField, Title, 0,
                                  [&](Font& font) noexcept {
                                      return assign(
                                          font.compositeFont.fallbackTypeface.scalingFactor);
                                  })
               : EditSub(family, "scalingFactor", Title,
                         [&](FontSubTypeface& sub) noexcept { return assign(sub.scalingFactor); });
}

Result<void> CompositeFontEdits::BeginScaling(const FontFamilyRef& family) noexcept {
    if (drag_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (family.kind == FontFamilyKind::Default ||
        (family.kind == FontFamilyKind::Sub && family.sub.IsNull())) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto listed = CheckListed(family); !listed) {
        return listed;
    }

    const TransactionHistory& history = args_.document->History();
    const bool isFallback = family.kind == FontFamilyKind::Fallback;
    const ObjectHandle targets[] = {isFallback ? args_.font : family.sub};
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(
            history.Registry(), history.Access(), targets[0],
            isFallback ? StringView("compositeFont.fallbackTypeface.scalingFactor")
                       : StringView("scalingFactor"),
            path);
        !parsed) {
        return parsed;
    }

    const CommandResult begun = args_.commands->BeginInteractive(
        {.document = args_.document->Id()}, targets, path.View(), "Set Scaling Factor");
    if (begun.IsSuccess()) {
        drag_ = begun.transactionId;
    }

    return ToResult(begun);
}

void CompositeFontEdits::UpdateScaling(float scaling) noexcept {
    if (drag_ == 0 || !IsValidScaling(scaling)) {
        return;
    }

    const CommandHeader header{.document = args_.document->Id(), .transactionId = drag_};
    const CommandResult updated =
        args_.commands->UpdateInteractive(header, ScalingValue(allocator_, scaling));
    if (updated.issue == CommandIssue::TransactionMismatch) {
        // 밖에서 끌기를 끝냈다(문서를 닫는 중 등).
        drag_ = 0;
    }
}

Result<void> CompositeFontEdits::EndScaling(float scaling) noexcept {
    if (drag_ == 0) {
        return Result<void>::Success();
    }

    if (!IsValidScaling(scaling)) {
        CancelScaling();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const CommandHeader header{.document = args_.document->Id(), .transactionId = drag_};
    const CommandResult ended =
        args_.commands->CommitInteractive(header, ScalingValue(allocator_, scaling));
    if (ended.IsSuccess()) {
        drag_ = 0;
        return Result<void>::Success();
    }

    // 확정하지 못한 끌기를 두면 다른 편집을 모두 막는다.
    CancelScaling();
    return ToResult(ended);
}

void CompositeFontEdits::CancelScaling() noexcept {
    if (drag_ == 0) {
        return;
    }

    const CommandHeader header{.document = args_.document->Id(), .transactionId = drag_};
    drag_ = 0;
    const CommandResult canceled = args_.commands->CancelInteractive(header);
    if (!canceled.IsSuccess() && canceled.issue != CommandIssue::TransactionMismatch) {
        Log::Warning(LogEditorFont, "The scaling factor drag could not be canceled ({Issue})",
                     CommandIssueName(canceled.issue));
    }
}

Result<ObjectHandle> CompositeFontEdits::AddSubFamily() noexcept {
    using Added = Result<ObjectHandle>;
    if (!CanEdit()) {
        return Added::Failure(ErrorCode::PermissionDenied);
    }

    TransactionHistory& history = args_.document->History();
    ObjectRegistry& registry = history.Registry();
    PropertyPathBuffer path;
    if (auto parsed =
            ParsePropertyPath(registry, history.Access(), args_.font, CompositeField, path);
        !parsed) {
        return Added::Failure(parsed.Error());
    }

    // 지운 것의 이름은 다시 쓸 수 있다. 쓰지 않는 첫 이름을 고른다.
    String name(allocator_);
    Result<void> named = name.TryAssign(SubTypefaceName);
    for (usize number = 2; named; ++number) {
        const auto taken = registry.FindChild(history.Access(), args_.font, name.View());
        if (!taken) {
            if (taken.Error() != ErrorCode::NotFound) {
                named = Result<void>::Failure(taken.Error());
            }

            break;
        }

        auto next = TryFormat(allocator_, "{}_{}", SubTypefaceName, number);
        if (next) {
            name = Move(next.Value());
        } else {
            named = Result<void>::Failure(next.Error());
        }
    }

    if (!named) {
        return Added::Failure(named.Error());
    }

    const DocumentId document = args_.document->Id();
    const CommandResult begun =
        args_.commands->BeginTransaction({.document = document}, "Add Sub-Font Family");
    if (!begun.IsSuccess()) {
        return Added::Failure(ToResult(begun).Error());
    }

    CommandResult last{};
    const auto made = NewAssetSubobjectRecorded<FontSubTypeface>(
        history, *args_.packages, args_.font, name.View(), {args_.font, path.steps[0].fieldId});
    Result<void> added =
        made ? EditObject<Font>(args_.font, CompositeField, {}, begun.transactionId,
                                [&](Font& font) noexcept -> Result<bool> {
                                    const auto listed = registry.AddReference(
                                        history.Access(), args_.font,
                                        font.compositeFont.subTypefaces, made.Value());
                                    return listed ? Result<bool>::Success(true)
                                                  : Result<bool>::Failure(listed.Error());
                                })
             : Result<void>::Failure(made.Error());
    if (!added) {
        last.status = CommandStatus::Failed;
        last.error = added.Error();
    }

    const auto finished = ToResult(FinishCommandScope(
        *args_.commands, document, begun.transactionId, last, "add a sub-font family"));
    return finished ? Added::Success(made.Value()) : Added::Failure(finished.Error());
}

Result<void> CompositeFontEdits::RemoveSubFamily(const FontFamilyRef& family) noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return read;
    }

    if (family.kind != FontFamilyKind::Sub || view.Find(family) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    TransactionHistory& history = args_.document->History();
    ObjectRegistry& registry = history.Registry();
    PropertyPathBuffer path;
    if (auto parsed =
            ParsePropertyPath(registry, history.Access(), args_.font, CompositeField, path);
        !parsed) {
        return parsed;
    }

    const DocumentId document = args_.document->Id();
    const CommandResult begun =
        args_.commands->BeginTransaction({.document = document}, "Delete Sub-Font Family");
    if (!begun.IsSuccess()) {
        return ToResult(begun);
    }

    // 목록에서 먼저 빼고 객체를 마지막에 지운다(AssetSubobjectEdits.h). 같은 객체가 목록에 두 번
    // 있으면 모두 뺀다: 남은 참조가 있으면 지울 수 없다.
    Result<void> removed = EditObject<Font>(
        args_.font, CompositeField, {}, begun.transactionId,
        [&](Font& font) noexcept -> Result<bool> {
            ObjectRefArray<FontSubTypeface>& subs = font.compositeFont.subTypefaces;
            for (usize index = subs.Size(); index > 0; --index) {
                const usize at = index - 1;
                if (family.sub.IsNull() ? at != family.subIndex : !(subs[at] == family.sub)) {
                    continue;
                }

                if (auto taken = registry.RemoveReferenceAt(history.Access(), args_.font, subs, at);
                    !taken) {
                    return Result<bool>::Failure(taken.Error());
                }
            }

            return Result<bool>::Success(true);
        });
    if (removed && !family.sub.IsNull()) {
        const AssetSubobjectRemoval objects[] = {{family.sub, {args_.font, path.steps[0].fieldId}}};
        removed = DestroyAssetSubobjectsRecorded(history, *args_.packages, objects);
    }

    CommandResult last{};
    if (!removed) {
        last.status = CommandStatus::Failed;
        last.error = removed.Error();
    }

    return ToResult(FinishCommandScope(*args_.commands, document, begun.transactionId, last,
                                       "delete a sub-font family"));
}

Result<void> CompositeFontEdits::SetDisplayName(const FontFamilyRef& family,
                                                StringView name) noexcept {
    return EditSub(family, "editorName", "Set Font Family Display Name",
                   [&](FontSubTypeface& sub) noexcept -> Result<bool> {
                       if (sub.editorName.View() == name) {
                           return Result<bool>::Success(false);
                       }

                       const auto assigned = sub.editorName.TryAssign(name);
                       return assigned ? Result<bool>::Success(true)
                                       : Result<bool>::Failure(assigned.Error());
                   });
}

Result<void> CompositeFontEdits::SetCultures(const FontFamilyRef& family,
                                             StringView cultures) noexcept {
    ObjectRegistry& registry = args_.document->History().Registry();
    NamePool& names = *registry.Names();
    // 객체의 필드로 옮기므로 객체의 allocator로 만든다(이동 대입은 allocator도 옮긴다).
    Array<Name> wanted(registry.ObjectAllocator());
    StringView rest = cultures;
    while (!rest.IsEmpty()) {
        const usize found = rest.Find(";");
        const usize end = found == StringView::NotFound ? rest.ByteCount() : found;
        const StringView part = rest.SliceBytes(0, end).TrimAscii();
        const usize next = found == StringView::NotFound ? end : end + 1;
        rest = rest.SliceBytes(next, rest.ByteCount() - next);
        if (part.IsEmpty()) {
            continue;
        }

        const auto name = names.TryIntern(part);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        bool isRepeated = false;
        for (const Name& before : wanted) {
            isRepeated = isRepeated || before == name.Value();
        }

        if (!isRepeated) {
            if (auto added = wanted.TryPushBack(name.Value()); !added) {
                return added;
            }
        }
    }

    return EditSub(family, "cultures", "Set Cultures",
                   [&](FontSubTypeface& sub) noexcept -> Result<bool> {
                       bool isSame = sub.cultures.Size() == wanted.Size();
                       for (usize index = 0; isSame && index < wanted.Size(); ++index) {
                           isSame = sub.cultures[index] == wanted[index];
                       }

                       if (!isSame) {
                           sub.cultures = Move(wanted);
                       }

                       return Result<bool>::Success(!isSame);
                   });
}

Result<void> CompositeFontEdits::AddRange(const FontFamilyRef& family) noexcept {
    return EditSub(family, "characterRanges", "Add Character Range",
                   [](FontSubTypeface& sub) noexcept -> Result<bool> {
                       const auto added = sub.characterRanges.TryPushBack(FontCodePointRange{});
                       return added ? Result<bool>::Success(true)
                                    : Result<bool>::Failure(added.Error());
                   });
}

Result<void> CompositeFontEdits::RemoveRange(const FontFamilyRef& family, uint32 index,
                                             const FontCodePointRange& seen) noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return read;
    }

    const FontFamilyView* const shown = view.Find(family);
    if (shown == nullptr || index >= shown->ranges.Size() || !(shown->ranges[index] == seen)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return EditSub(family, "characterRanges", "Delete Character Range",
                   [index](FontSubTypeface& sub) noexcept -> Result<bool> {
                       const auto removed = sub.characterRanges.TryRemoveAt(index);
                       return removed ? Result<bool>::Success(true)
                                      : Result<bool>::Failure(removed.Error());
                   });
}

Result<void> CompositeFontEdits::SetRange(const FontFamilyRef& family, uint32 index,
                                          const FontCodePointRange& seen,
                                          const FontCodePointRange& range) noexcept {
    CompositeFontView view(allocator_);
    if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        return read;
    }

    const FontFamilyView* const shown = view.Find(family);
    if (shown == nullptr || index >= shown->ranges.Size() || !(shown->ranges[index] == seen)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return EditSub(family, "characterRanges", "Update Character Range",
                   [&](FontSubTypeface& sub) noexcept -> Result<bool> {
                       FontCodePointRange& target = sub.characterRanges[index];
                       const bool changes = !(target == range);
                       target = range;
                       return Result<bool>::Success(changes);
                   });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
