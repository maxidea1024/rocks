#include "TextFileWriting.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

namespace {

constexpr char FileWritingPathSeparator = '/';

// 다시 읽은 언어 파일 머리의 최상위 필드 수다(format·culture·domain·texts).
constexpr usize FileWritingHeaderFields = 4;

bool FileWritingSkipped(Span<const StringView> skip, StringView field) noexcept {
    for (const StringView name : skip) {
        if (name == field) {
            return true;
        }
    }

    return false;
}

// 항목 하나(value — 없으면 새 항목)를 쓴다.
Result<void> FileWritingEntry(JsonWriter& writer, StringView key, JsonValue value,
                              const TextEntryEdit* edit, Allocator& allocator) noexcept {
    if (auto written = writer.Key(key); !written) {
        return written;
    }

    if (edit == nullptr && !value.IsObject()) {
        return writer.Value(value);
    }

    if (edit != nullptr && value.IsValid() && !value.IsObject()) {
        platform::Fatal("A translation file edit targets an entry that is not an object");
    }

    if (auto written = writer.BeginObject(); !written) {
        return written;
    }

    const Span<const StringView> order(TextLanguageFieldOrder);
    if (auto written = WriteTextEntryFields(
            writer, value, order,
            edit != nullptr ? edit->overrides : Span<const TextFieldOverride>(),
            edit != nullptr ? edit->skip : Span<const StringView>(), allocator);
        !written) {
        return written;
    }

    return writer.EndObject();
}

} // namespace

Result<void> BeginTextFile(JsonWriter& writer, StringView culture, StringView domain,
                           StringView use, StringView entriesField) noexcept {
    if (auto written = writer.BeginObject(); !written) {
        return written;
    }

    if (auto written = writer.Key(TextFileFormatField); !written) {
        return written;
    }

    if (auto written = writer.Int64(TextCatalogFileFormat); !written) {
        return written;
    }

    if (auto written = writer.Key(TextFileCultureField); !written) {
        return written;
    }

    if (auto written = writer.String(culture); !written) {
        return written;
    }

    if (!domain.IsEmpty()) {
        if (auto written = writer.Key(TextFileDomainField); !written) {
            return written;
        }

        if (auto written = writer.String(domain); !written) {
            return written;
        }
    }

    if (!use.IsEmpty()) {
        if (auto written = writer.Key(TextFileUseField); !written) {
            return written;
        }

        if (auto written = writer.String(use); !written) {
            return written;
        }
    }

    if (auto written = writer.Key(entriesField); !written) {
        return written;
    }

    return writer.BeginObject();
}

Result<void> EndTextFile(JsonWriter& writer) noexcept {
    if (auto written = writer.EndObject(); !written) {
        return written;
    }

    if (auto written = writer.EndObject(); !written) {
        return written;
    }

    return writer.Finish();
}

Result<void> WriteTextEntryFields(JsonWriter& writer, JsonValue value, Span<const StringView> order,
                                  Span<const TextFieldOverride> overrides,
                                  Span<const StringView> skip, Allocator& allocator) noexcept {
    for (const TextFieldOverride& candidate : overrides) {
        bool ordered = false;
        for (const StringView field : order) {
            ordered = ordered || field == candidate.field;
        }

        if (!ordered) {
            platform::Fatal("A translation file field override is not in the field order");
        }
    }

    for (const StringView field : order) {
        const TextFieldOverride* replaced = nullptr;
        for (const TextFieldOverride& candidate : overrides) {
            replaced = candidate.field == field ? &candidate : replaced;
        }

        if (replaced != nullptr) {
            if (auto written = writer.Key(field); !written) {
                return written;
            }

            if (auto written = writer.String(replaced->value); !written) {
                return written;
            }

            continue;
        }

        const JsonValue member = value.IsValid() ? value.Find(field) : JsonValue();
        if (member.IsValid() && !FileWritingSkipped(skip, field)) {
            if (auto written = writer.Key(field); !written) {
                return written;
            }

            if (auto written = writer.Value(member); !written) {
                return written;
            }
        }
    }

    if (!value.IsValid()) {
        return Result<void>::Success();
    }

    Array<usize> rest(allocator);
    for (usize index = 0; index < value.Size(); ++index) {
        const StringView name = value.KeyAt(index);
        bool listed = false;
        for (const StringView field : order) {
            listed = listed || field == name;
        }

        listed = listed || FileWritingSkipped(skip, name);

        if (!listed) {
            if (auto pushed = rest.TryPushBack(index); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(rest.View(), [&value](usize left, usize right) noexcept {
        return StringView::CompareBytes(value.KeyAt(left), value.KeyAt(right)) < 0;
    });
    for (const usize index : rest) {
        if (auto written = writer.Key(value.KeyAt(index)); !written) {
            return written;
        }

        if (auto written = writer.Value(value.ValueAt(index)); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

StringView TextFileStem(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != FileWritingPathSeparator) {
        --start;
    }

    StringView name = path.SliceBytes(start, path.ByteCount() - start);
    if (name.EndsWith(TextCatalogFileExtension, StringComparison::CaseSensitive)) {
        name = name.SliceBytes(0, name.ByteCount() - TextCatalogFileExtension.ByteCount());
    }

    return name;
}

Result<TextFileReadBack> ReadBackTextFile(platform::FileSystem& files, StringView path,
                                          const CultureTag& culture, Array<uint8>& bytes,
                                          JsonDocument& document, JsonValue& domain,
                                          JsonValue& texts) noexcept {
    bool existed = false;
    if (auto loaded = ReadWholeFile(files, path, MaxTextCatalogFileBytes, bytes, existed);
        !loaded) {
        if (loaded.Error() == ErrorCode::CapacityExceeded) {
            return Result<TextFileReadBack>::Success(TextFileReadBack::Changed);
        }

        return Result<TextFileReadBack>::Failure(loaded.Error());
    }

    if (!existed) {
        return Result<TextFileReadBack>::Success(TextFileReadBack::Missing);
    }

    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    options.maxInputBytes = MaxTextCatalogFileBytes;
    const JsonError parsed = document.Parse(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), options);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<TextFileReadBack>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<TextFileReadBack>::Success(TextFileReadBack::Changed);
    }

    const JsonValue root = document.Root();
    if (!root.IsObject()) {
        return Result<TextFileReadBack>::Success(TextFileReadBack::Changed);
    }

    const JsonValue format = root.Find(TextFileFormatField);
    const JsonValue cultureValue = root.Find(TextFileCultureField);
    const JsonValue domainValue = root.Find(TextFileDomainField);
    const JsonValue textsValue = root.Find(TextFileTextsField);
    if (root.Size() != FileWritingHeaderFields || format.Type() != JsonType::Integer ||
        !cultureValue.IsString() || !domainValue.IsString() || !textsValue.IsObject()) {
        return Result<TextFileReadBack>::Success(TextFileReadBack::Changed);
    }

    auto number = format.TryGetInt64();
    auto tag = CultureTag::Parse(cultureValue.GetString());
    const bool usable = number && number.Value() == TextCatalogFileFormat && tag &&
                        tag.Value().View() == culture.View() &&
                        domainValue.GetString() == TextFileStem(path);
    if (!usable) {
        return Result<TextFileReadBack>::Success(TextFileReadBack::Changed);
    }

    domain = domainValue;
    texts = textsValue;
    return Result<TextFileReadBack>::Success(TextFileReadBack::Usable);
}

Result<void> BuildTextFile(StringView culture, StringView domain, JsonValue texts,
                           Span<const TextEntryEdit> edits, StringBuilderBase& out,
                           Allocator& allocator) noexcept {
    for (usize index = 1; index < edits.Size(); ++index) {
        if (StringView::CompareBytes(edits[index - 1].key, edits[index].key) >= 0) {
            platform::Fatal("Translation file edits are not in strictly increasing key order");
        }
    }

    Array<usize> order(allocator);
    const usize count = texts.IsValid() ? texts.Size() : 0;
    if (auto sized = order.TryResize(count); !sized) {
        return sized;
    }

    for (usize index = 0; index < count; ++index) {
        order[index] = index;
    }

    algo::Sort(order.View(), [&texts](usize left, usize right) noexcept {
        return StringView::CompareBytes(texts.KeyAt(left), texts.KeyAt(right)) < 0;
    });

    JsonWriterOptions options;
    options.mode = JsonNumberMode::Preserve;
    JsonWriter writer(out, options);
    if (auto begun = BeginTextFile(writer, culture, domain, StringView(), TextFileTextsField);
        !begun) {
        return begun;
    }

    // 두 정렬 목록(파일 항목, 바꿈)을 키 byte 순으로 합친다.
    usize entry = 0;
    usize edit = 0;
    while (entry < count || edit < edits.Size()) {
        const int compared =
            entry == count ? 1
            : edit == edits.Size()
                ? -1
                : StringView::CompareBytes(texts.KeyAt(order[entry]), edits[edit].key);
        if (compared < 0) {
            const usize at = order[entry];
            if (auto written = FileWritingEntry(writer, texts.KeyAt(at), texts.ValueAt(at), nullptr,
                                                allocator);
                !written) {
                return written;
            }

            ++entry;
            continue;
        }

        const JsonValue value = compared == 0 ? texts.ValueAt(order[entry]) : JsonValue();
        if (auto written =
                FileWritingEntry(writer, edits[edit].key, value, &edits[edit], allocator);
            !written) {
            return written;
        }

        entry = compared == 0 ? entry + 1 : entry;
        ++edit;
    }

    return EndTextFile(writer);
}

} // namespace rocks
