#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureBytesText.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral TextureKilobytesText = Loc("TextureEditor.Details.Kilobytes", "{Size} KB");
constexpr TextLiteral TextureMegabytesText =
    Loc("TextureEditor.Details.Megabytes", "{Whole}.{Tenth} MB");

constexpr uint64 BytesPerKilobyte = 1024;
constexpr uint64 BytesPerMegabyte = BytesPerKilobyte * 1024;
constexpr uint64 TenthsPerUnit = 10;

} // namespace

Text TextureBytesText(uint64 bytes) noexcept {
    if (bytes < BytesPerMegabyte) {
        const uint64 kilobytes = (bytes + BytesPerKilobyte - 1) / BytesPerKilobyte;
        return Text::Format(Text(TextureKilobytesText),
                            {{"Size", Text::Integer(static_cast<int64>(kilobytes))}});
    }

    const uint64 tenths = (bytes * TenthsPerUnit + BytesPerMegabyte / 2) / BytesPerMegabyte;
    return Text::Format(Text(TextureMegabytesText),
                        {{"Whole", Text::Integer(static_cast<int64>(tenths / TenthsPerUnit))},
                         {"Tenth", Text::Integer(static_cast<int64>(tenths % TenthsPerUnit))}});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
