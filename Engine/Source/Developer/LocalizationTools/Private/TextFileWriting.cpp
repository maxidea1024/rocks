#include "TextFileWriting.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

Result<void> BeginTextFile(JsonWriter& writer, StringView culture, StringView domain,
                           StringView entriesField) noexcept {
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
        if (member.IsValid()) {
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

        for (const StringView field : skip) {
            listed = listed || field == name;
        }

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

} // namespace rocks
