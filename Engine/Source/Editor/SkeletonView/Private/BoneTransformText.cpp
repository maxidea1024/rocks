#include <SkeletonView/BoneTransformText.h>

#include <ToolElements/Inputs/TransformRowText.h>

namespace rocks::editor {

namespace bone_transform_text_file {

namespace {

// ui::TransformRow의 차례다.
constexpr StringView RowPrefixes[ui::TransformRowCount] = {"Location=", "Rotation=", "Scale="};

} // namespace

} // namespace bone_transform_text_file

using namespace bone_transform_text_file;

Result<void> FormatBoneTransformRow(ui::TransformRow row, const TransformRowNumbers& numbers,
                                    String& out) noexcept {
    Optional<double> values[ui::TransformComponentCount];
    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        values[index] = numbers.components[index];
    }

    return ui::FormatTransformRow(row, values, out);
}

Result<void> ParseBoneTransformRow(ui::TransformRow row, StringView text,
                                   TransformRowNumbers& numbers) noexcept {
    return ui::ParseTransformRow(row, text, numbers.components);
}

Result<void> FormatBoneTransform(const TransformRowNumbers (&rows)[ui::TransformRowCount],
                                 String& out) noexcept {
    Result<void> written = Result<void>::Success();
    for (uint32 index = 0; written && index < ui::TransformRowCount; ++index) {
        if (index > 0) {
            written = out.TryAppend("\n");
        }

        if (written) {
            written = out.TryAppend(RowPrefixes[index]);
        }

        if (written) {
            written =
                FormatBoneTransformRow(static_cast<ui::TransformRow>(index), rows[index], out);
        }
    }

    return written;
}

Result<void> ParseBoneTransform(StringView text,
                                TransformRowNumbers (&rows)[ui::TransformRowCount]) noexcept {
    TransformRowNumbers read[ui::TransformRowCount];
    bool found[ui::TransformRowCount] = {};
    while (!text.IsEmpty()) {
        StringView line = text;
        StringView rest;
        if (StringView left; text.Split("\n", left, rest)) {
            line = left;
        }

        text = rest;
        line = line.TrimAscii();
        for (uint32 index = 0; index < ui::TransformRowCount; ++index) {
            const StringView prefix = RowPrefixes[index];
            if (!line.StartsWith(prefix)) {
                continue;
            }

            const StringView value(line.Data() + prefix.ByteCount(),
                                   line.ByteCount() - prefix.ByteCount());
            if (auto parsed =
                    ParseBoneTransformRow(static_cast<ui::TransformRow>(index), value, read[index]);
                !parsed) {
                return parsed;
            }

            found[index] = true;
        }
    }

    for (const bool row : found) {
        if (!row) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (uint32 index = 0; index < ui::TransformRowCount; ++index) {
        rows[index] = read[index];
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
