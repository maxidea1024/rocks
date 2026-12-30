#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureInfo.h"

#include "VirtualTextureEditorAllocator.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <RenderData/VirtualTextureEnums.generated.h>
#include <Renderer/RuntimeVirtualTextureLayout.h>
#include <Renderer/VirtualTextureCells.h>

namespace rocks::editor {

namespace {

constexpr uint64 UnitStep = 1024;
constexpr uint64 TenthsPerUnit = 10;
// 크기를 세는 볼륨의 한 변(cm)이다. 정사각형이면 얼마든 결과가 같다.
constexpr double SquareVolumeSide = 1.0;

constexpr TextLiteral TexelUnits[] = {
    Loc("VirtualTextureEditor.Info.Texels", "{Count} Texels"),
    Loc("VirtualTextureEditor.Info.KiTexels", "{Count} KiTexels"),
    Loc("VirtualTextureEditor.Info.MiTexels", "{Count} MiTexels"),
    Loc("VirtualTextureEditor.Info.GiTexels", "{Count} GiTexels"),
};
constexpr TextLiteral ByteUnits[] = {
    Loc("VirtualTextureEditor.Info.Kilobytes", "{Whole}.{Tenth} KB"),
    Loc("VirtualTextureEditor.Info.Megabytes", "{Whole}.{Tenth} MB"),
    Loc("VirtualTextureEditor.Info.Gigabytes", "{Whole}.{Tenth} GB"),
    Loc("VirtualTextureEditor.Info.Terabytes", "{Whole}.{Tenth} TB"),
};
constexpr TextLiteral PageTableSize =
    Loc("VirtualTextureEditor.Info.PageTableEntries", "{Side} ({Memory})");
constexpr usize TexelUnitCount = sizeof(TexelUnits) / sizeof(TexelUnits[0]);
constexpr usize ByteUnitCount = sizeof(ByteUnits) / sizeof(ByteUnits[0]);

IntVec2 SquareTiles(const RuntimeVirtualTextureValues& values) noexcept {
    return RuntimeVirtualTextureTiles(values, SquareVolumeSide, SquareVolumeSide);
}

} // namespace

Text VirtualTextureSizeText(const RuntimeVirtualTextureValues& values) noexcept {
    // 칸 수와 칸의 크기가 모두 2의 제곱이라 단위로 나누어떨어진다.
    uint64 texels =
        static_cast<uint64>(SquareTiles(values).x) * static_cast<uint64>(values.tileSize);
    usize unit = 0;
    while (texels >= UnitStep && unit + 1 < TexelUnitCount) {
        texels /= UnitStep;
        ++unit;
    }

    return Text::Format(Text(TexelUnits[unit]),
                        {{"Count", Text::Integer(static_cast<int64>(texels))}});
}

Text VirtualTexturePageTableText(const RuntimeVirtualTextureValues& values) noexcept {
    const IntVec2 tiles = SquareTiles(values);
    const render::VirtualTextureTableExtent extent = render::MakeVirtualTextureTableExtent(
        static_cast<uint32>(tiles.x), static_cast<uint32>(tiles.y),
        RuntimeVirtualTextureMaxLevel(values, tiles), values.isAdaptive);
    return Text::Format(Text(PageTableSize),
                        {{"Side", Text::Integer(static_cast<int64>(extent.width))},
                         {"Memory", VirtualTextureByteText(extent.ByteCount())}});
}

Result<Text> VirtualTexturePriorityText(const RuntimeVirtualTextureValues& values) noexcept {
    const EnumSchema& schema = GeneratedType<VirtualTexturePriority>::Schema();
    const auto priority = static_cast<int64>(RuntimeVirtualTexturePriority(values));
    for (usize index = 0; index < schema.values.Size(); ++index) {
        if (static_cast<int64>(schema.values[index].value) == priority) {
            return EnumeratorDisplayName(schema, index);
        }
    }

    return Result<Text>::Failure(ErrorCode::NotFound);
}

Result<Text> VirtualTextureLayersText(const render::RuntimeVirtualTextureLayout& layout) noexcept {
    String names(VirtualTextureEditorAllocator());
    for (uint32 layer = 0; layer < layout.pool.layerCount; ++layer) {
        auto added = layer == 0 ? Result<void>::Success() : names.TryAppend(", ");
        if (added) {
            added = names.TryAppend(graphics::PixelFormatName(layout.pool.layers[layer]));
        }

        if (!added) {
            return Result<Text>::Failure(added.Error());
        }
    }

    return Result<Text>::Success(Text::FromValue(names.View()));
}

Text VirtualTextureMemoryText(const RuntimeVirtualTextureValues& values,
                              const render::RuntimeVirtualTextureLayout& layout) noexcept {
    const IntVec2 tiles = SquareTiles(values);
    return VirtualTextureByteText(render::RuntimeVirtualTextureByteCount(
        layout.pool, tiles, RuntimeVirtualTextureMaxLevel(values, tiles)));
}

Text VirtualTextureByteText(uint64 bytes) noexcept {
    // 단위를 올린 뒤의 반올림으로 "1024.0 KB"가 나오지 않게, 십분의 일로 센 값에서 단위를 정한다.
    uint64 divisor = UnitStep;
    usize unit = 0;
    uint64 tenths =
        bytes / divisor * TenthsPerUnit + (bytes % divisor * TenthsPerUnit + divisor - 1) / divisor;
    while (tenths >= UnitStep * TenthsPerUnit && unit + 1 < ByteUnitCount) {
        divisor *= UnitStep;
        ++unit;
        tenths = bytes / divisor * TenthsPerUnit +
                 (bytes % divisor * TenthsPerUnit + divisor / 2) / divisor;
    }

    return Text::Format(Text(ByteUnits[unit]),
                        {{"Whole", Text::Integer(static_cast<int64>(tenths / TenthsPerUnit))},
                         {"Tenth", Text::Integer(static_cast<int64>(tenths % TenthsPerUnit))}});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
