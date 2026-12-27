#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>

namespace rocks {

namespace {

constexpr uint8 FirstPrintableByte = 0x20;
constexpr uint8 DeleteByte = 0x7f;
constexpr uint8 LowNibbleMask = 0x0f;
constexpr uint32 NibbleBits = 4;
constexpr char CombinationHexDigits[] = "0123456789ABCDEF";

struct FoldedCombinationLayer {
    explicit FoldedCombinationLayer(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    uint32 weightmapIndex = 0;
};

void AppendCombinationName(StringBuilderBase& text, StringView name) noexcept {
    // UTF-8 글자를 byte로 자르지 않도록 그대로 두는 글자를 통째로 붙인다.
    usize kept = 0;
    for (usize at = 0; at < name.ByteCount(); ++at) {
        const char character = name.Data()[at];
        const auto byte = static_cast<uint8>(character);
        const bool escaped =
            character == '%' || character == ',' || byte < FirstPrintableByte || byte == DeleteByte;
        if (!escaped) {
            continue;
        }

        const char hex[] = {'%', CombinationHexDigits[byte >> NibbleBits],
                            CombinationHexDigits[byte & LowNibbleMask]};
        text << name.SliceBytes(kept, at - kept) << StringView(hex, sizeof(hex));
        kept = at + 1;
    }

    text << name.SliceBytes(kept, name.ByteCount() - kept);
}

} // namespace

Result<void> EncodeTerrainMaterialCombination(Allocator& allocator,
                                              Span<const TerrainCombinationLayer> layers,
                                              TerrainCombinationKind kind, String& out) noexcept {
    Array<FoldedCombinationLayer> folded(allocator);
    if (auto reserved = folded.TryReserve(layers.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainCombinationLayer& layer : layers) {
        if (layer.name.IsEmpty() || !layer.name.IsValidUtf8()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        FoldedCombinationLayer item(allocator);
        if (auto made = material::FoldLayerName(layer.name, item.name); !made) {
            return made;
        }

        item.weightmapIndex = layer.weightmapIndex;
        (void)folded.TryPushBack(Move(item));
    }

    algo::Sort(folded.View(), [](const FoldedCombinationLayer& left,
                                 const FoldedCombinationLayer& right) noexcept {
        const int32 order = StringView::CompareBytes(left.name.View(), right.name.View());
        return order != 0 ? order < 0 : left.weightmapIndex < right.weightmapIndex;
    });
    StringBuilder<> text(allocator);
    const StringView marker = TerrainCombinationMarker(kind);
    text << marker;

    for (usize index = 0; index < folded.Size(); ++index) {
        if (index > 0 && folded[index - 1].weightmapIndex == folded[index].weightmapIndex &&
            folded[index - 1].name.View() == folded[index].name.View()) {
            continue;
        }

        if (index > 0 || !marker.IsEmpty()) {
            text << StringView(",");
        }

        text << folded[index].weightmapIndex << StringView(":");
        AppendCombinationName(text, folded[index].name.View());
    }

    if (auto status = text.Status(); !status) {
        return status;
    }

    return out.TryAssign(text.View());
}

} // namespace rocks
