#include "TextEntryWriting.h"

#include "TextFileWriting.h"

#include <Core/Containers/Array.h>
#include <Platform/Fatal.h>

namespace rocks {

namespace {

constexpr char EntryPathSeparator = '/';
constexpr StringView EntryPathSeparatorText = "/";

// 확정할 때 바꾸는 필드 수(text·translatedFrom·state·accepted), 지울 때 바꾸는 필드 수(state)와
// 빼는 필드다.
constexpr usize EntryOverrideCount = 4;
constexpr usize EntryClearOverrideCount = 1;
constexpr StringView EntryClearedFields[] = {TextFileTextField, TextFileTranslatedFromField,
                                             TextFileAcceptedField};

// path의 마지막 `/` 다음 자리다(없으면 0).
usize EntryNameStart(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != EntryPathSeparator) {
        --start;
    }

    return start;
}

} // namespace

StringView TextPathFolder(StringView path) noexcept {
    const usize start = EntryNameStart(path);
    return path.SliceBytes(0, start == 0 ? 0 : start - 1);
}

StringView TextPathName(StringView path) noexcept {
    const usize start = EntryNameStart(path);
    return path.SliceBytes(start, path.ByteCount() - start);
}

bool RejectedTextScopes::Contains(TextCatalogScope scope) const noexcept {
    switch (scope) {
    case TextCatalogScope::Metadata:
        return metadata;
    case TextCatalogScope::Assets:
        return assets;
    case TextCatalogScope::Code:
        break;
    }

    return code;
}

RejectedTextScopes FindRejectedTextScopes(const TextCatalogInspection& inspection,
                                          const CultureTag& culture) noexcept {
    RejectedTextScopes scopes;
    for (const usize file : inspection.rejectedFiles) {
        const StringView folder = TextPathFolder(inspection.files[file].View());
        const bool inCulture = TextPathName(TextPathFolder(folder)) == culture.View();
        if (TextPathName(folder) == culture.View()) {
            scopes.code = true;
        } else if (TextPathName(folder) == TextCatalogMetadataFolder && inCulture) {
            scopes.metadata = true;
        } else if (TextPathName(folder) == TextCatalogAssetsFolder && inCulture) {
            scopes.assets = true;
        }
    }

    return scopes;
}

Result<StringView> AppendTextEntryPath(const TextCatalogInspection& inspection, usize source,
                                       usize entry, Span<const StringView> folders,
                                       Span<const bool> cultureFolders, const CultureTag& culture,
                                       StringBuilderBase& out) noexcept {
    if (entry != IndexNone) {
        out.Append(inspection.files[inspection.entries[entry].file].View());
        if (auto built = out.Status(); !built) {
            return Result<StringView>::Failure(built.Error());
        }

        return Result<StringView>::Success(StringView());
    }

    // `<Localization 폴더>/en/<domain>.json5`(메타데이터·에셋은 `<Localization 폴더>/en/
    // Meta|Assets/<이름>.json5`)에서 Localization 폴더를 찾는다.
    const TextSourceInspection& text = inspection.sources[source];
    const StringView subfolder = TextCatalogScopeFolder(text.scope);
    const StringView sourcePath = inspection.files[text.file].View();
    const StringView sourceFolder = subfolder.IsEmpty()
                                        ? TextPathFolder(sourcePath)
                                        : TextPathFolder(TextPathFolder(sourcePath));
    const StringView folder = TextPathFolder(sourceFolder);
    usize root = 0;
    while (root < folders.Size() && folders[root] != folder) {
        ++root;
    }

    if (root == folders.Size()) {
        platform::Fatal("A source language file is outside every Localization folder");
    }

    if (!cultureFolders[root]) {
        return Result<StringView>::Success(folders[root]);
    }

    out.Append(folder).Append(EntryPathSeparatorText).Append(culture.View());
    if (!subfolder.IsEmpty()) {
        out.Append(EntryPathSeparatorText).Append(subfolder);
    }

    out.Append(EntryPathSeparatorText)
        .Append(TextFileStem(sourcePath))
        .Append(TextCatalogFileExtension);
    if (auto built = out.Status(); !built) {
        return Result<StringView>::Failure(built.Error());
    }

    return Result<StringView>::Success(StringView());
}

bool IsInspectedTextFile(const TextCatalogInspection& inspection, StringView path) noexcept {
    for (const String& file : inspection.files) {
        if (file.View() == path) {
            return true;
        }
    }

    return false;
}

bool IsSameTextEntry(JsonValue texts, StringView key, const TextEntryInspection* entry) noexcept {
    const JsonValue value = texts.IsValid() ? texts.Find(key) : JsonValue();
    if (entry == nullptr) {
        return !value.IsValid();
    }

    if (!value.IsObject()) {
        return false;
    }

    const JsonValue text = value.Find(TextFileTextField);
    if (entry->hasText ? !text.IsString() || text.GetString() != entry->text : text.IsValid()) {
        return false;
    }

    const JsonValue from = value.Find(TextFileTranslatedFromField);
    const JsonValue state = value.Find(TextFileStateField);
    const StringView fromValue = from.IsString() ? from.GetString() : StringView();
    const StringView stateValue = state.IsString() ? state.GetString() : StringView();
    return (!entry->hasText ||
            (from.IsValid() == from.IsString() && fromValue == entry->translatedFrom)) &&
           state.IsValid() == state.IsString() && stateValue == entry->state;
}

Result<void> BuildTextEntryFile(StringView culture, StringView domain, JsonValue texts,
                                Span<const TextEntryWrite> writes, StringBuilderBase& out,
                                Allocator& allocator) noexcept {
    const usize count = writes.Size();
    Array<TextAcceptance> hashes(allocator);
    Array<TextFieldOverride> fields(allocator);
    Array<TextEntryEdit> edits(allocator);
    if (auto sized = hashes.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = fields.TryResize(count * EntryOverrideCount); !sized) {
        return sized;
    }

    if (auto sized = edits.TryResize(count); !sized) {
        return sized;
    }

    for (usize index = 0; index < count; ++index) {
        const TextEntryWrite& write = writes[index];
        TextFieldOverride* changed = &fields[index * EntryOverrideCount];
        if (write.clear) {
            changed[0] = {TextFileStateField, TextCatalogStateNew};
            edits[index] = {write.key,
                            Span<const TextFieldOverride>(changed, EntryClearOverrideCount),
                            Span<const StringView>(EntryClearedFields)};
            continue;
        }

        hashes[index] = TextAcceptanceHash(write.text);
        changed[0] = {TextFileTextField, write.text};
        changed[1] = {TextFileTranslatedFromField, write.source};
        changed[2] = {TextFileStateField, write.state};
        changed[3] = {TextFileAcceptedField, hashes[index].View()};
        edits[index] = {write.key, Span<const TextFieldOverride>(changed, EntryOverrideCount),
                        Span<const StringView>()};
    }

    return BuildTextFile(culture, domain, texts,
                         Span<const TextEntryEdit>(edits.Data(), edits.Size()), out, allocator);
}

platform::FileStatus PrepareTextFolder(platform::FileSystem& files, StringView path,
                                       TextCatalogScope scope) noexcept {
    const StringView folder = TextPathFolder(path);
    if (scope == TextCatalogScope::Code) {
        bool exists = false;
        const platform::FileStatus found =
            files.DirectoryExists(folder.Data(), folder.ByteCount(), exists);
        if (!found || exists) {
            return found;
        }

        return platform::FileStatus{platform::FileCode::NotFound};
    }

    const platform::FileStatus made = files.MakeDirectory(folder.Data(), folder.ByteCount());
    if (made.code == platform::FileCode::AlreadyExists) {
        return platform::FileStatus{};
    }

    return made;
}

} // namespace rocks
