#include <Renderer/LayeredVisualizeLabels.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Renderer/PostCanvasText.h>
#include <Shared/LayeredSurfaceLayout.h>
#include <Shared/LayeredVisualizeLayout.h>

namespace rocks::render {

namespace layered_visualize_labels {

constexpr LinearColor TitleColor{1.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor TextColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr usize LineBytes = 96;
constexpr int32 StorageY = static_cast<int32>(LayeredVisualizeTitleY) + 14;
constexpr int32 TileInset = 6;

// 색 표본의 byte 수다(셰이더 LayeredVisualizeLegendColor와 같다).
constexpr uint32 LegendBytes[] = {16, 32, 64, 96, 128};

constexpr const char* KindNames[LayeredVisualizeKindCount] = {
    "Empty",   "Simple",         "Single slab",      "Complex",    "Water", "Hair",
    "Eye",     "Toon",           "Special complex",  "Clear coat", "Cloth", "Wrap",
    "Profile", "Two-sided wrap", "Rough refraction", "GBuffer"};

// 표의 줄 이름이다. 순서는 LayeredVisualizeRow*다.
constexpr const char* PixelRowNames[LayeredVisualizePixelRows] = {
    "Pixel",          "Storage",           "Closures",      "Bytes",
    "Shared normals", "Ambient occlusion", "Top roughness", "Top normal"};
// 구운 조명이 있는 view의 LayeredVisualizeRowOcclusion 줄이다.
constexpr const char* BakedOcclusionRowName = "Indirect irradiance";
constexpr const char* ClosureRowNames[LayeredVisualizeClosureRows] = {"Closure",
                                                                      "Weight",
                                                                      "Diffuse",
                                                                      "F0",
                                                                      "F90",
                                                                      "Normal",
                                                                      "Roughness",
                                                                      "Anisotropy",
                                                                      "Haze, roughness",
                                                                      "Transmittance above",
                                                                      "Coverage above",
                                                                      "Scattering",
                                                                      "Mean free path (cm)",
                                                                      "Profile, radius",
                                                                      "Phase anisotropy",
                                                                      "Thin surface",
                                                                      "Fuzz color",
                                                                      "Fuzz, roughness",
                                                                      "Glint density",
                                                                      "Specular profile",
                                                                      "Model values"};

const char* TitleOf(LayeredVisualization mode) noexcept {
    switch (mode) {
    case LayeredVisualization::None:
        return "";
    case LayeredVisualization::Properties:
        return "Layered Surface Properties";
    case LayeredVisualization::ClosureCount:
        return "Layered Surface Closure Count";
    case LayeredVisualization::ByteCount:
        return "Layered Surface Bytes per Pixel";
    case LayeredVisualization::StorageKind:
        return "Layered Surface Storage";
    case LayeredVisualization::Closures:
        return "Layered Surface Closures";
    }

    return "";
}

class LabelWriter {
public:
    explicit LabelWriter(PostCanvasText& canvas) noexcept : canvas_(canvas) {
    }

    void Add(int32 x, int32 y, StringView text, LinearColor color) noexcept {
        count_ += canvas_.AddShadowedString(x, y, text, color) ? 1u : 0u;
    }

    template <class... Arguments>
    void Format(int32 x, int32 y, StringView format, const Arguments&... arguments) noexcept {
        char storage[LineBytes];
        FixedStringBuilder line{Span<char>(storage)};
        if (line.TryAppendFormat(format, arguments...).IsOk()) {
            Add(x, y, line.View(), TextColor);
        }
    }

    uint32 Count() const noexcept {
        return count_;
    }

private:
    PostCanvasText& canvas_;
    uint32 count_ = 0;
};

int32 RowY(uint32 top, uint32 row) noexcept {
    return static_cast<int32>(top + row * LayeredVisualizeRowStep);
}

void AddTableNames(LabelWriter& writer, const LayeredVisualizeTable& table, bool baked) noexcept {
    constexpr int32 X = static_cast<int32>(LayeredVisualizeTextX);
    for (uint32 row = 0; row < LayeredVisualizePixelRows; ++row) {
        const char* const name = baked && row == LayeredVisualizeRowOcclusion
                                     ? BakedOcclusionRowName
                                     : PixelRowNames[row];
        writer.Add(X, RowY(LayeredVisualizeTableY, row), StringView(name), TextColor);
    }

    for (uint32 block = 0; block < table.blocks; ++block) {
        const uint32 top = LayeredVisualizeBlockY + block * LayeredVisualizeBlockHeight;
        for (uint32 row = 0; row < LayeredVisualizeClosureRows; ++row) {
            writer.Add(X, RowY(top, row), StringView(ClosureRowNames[row]), TextColor);
        }
    }
}

void AddLegendNames(LabelWriter& writer, LayeredVisualization mode,
                    const LayeredVisualizeLegend& legend) noexcept {
    constexpr int32 X = static_cast<int32>(LayeredVisualizeLegendNameX);
    for (uint32 index = 0; index < legend.count; ++index) {
        const int32 y = RowY(LayeredVisualizeTableY, index);
        if (mode == LayeredVisualization::StorageKind) {
            writer.Add(X, y, StringView(KindNames[legend.firstKind + index]), TextColor);
        } else if (mode == LayeredVisualization::ByteCount) {
            writer.Format(X, y, "{} bytes", LegendBytes[index]);
        } else {
            writer.Format(X, y, "{}", index + 1);
        }
    }
}

// 첫 칸은 원래 화면이고 이름 대신 위의 줄이 있다.
void AddTileNames(LabelWriter& writer, IntVec2 size) noexcept {
    constexpr int32 Columns = static_cast<int32>(LayeredVisualizeTileColumns);
    constexpr int32 Rows = static_cast<int32>(LayeredVisualizeTileRows);
    for (int32 tile = 1; tile < Columns * Rows; ++tile) {
        writer.Format(tile % Columns * size.x / Columns + TileInset,
                      tile / Columns * size.y / Rows + TileInset, "Closure {}", tile);
    }
}

} // namespace layered_visualize_labels

LayeredVisualizeTable MakeLayeredVisualizeTable(IntVec2 size, uint32 closures) noexcept {
    constexpr uint32 ColumnWidth = LayeredVisualizeColumnGlyphs * LayeredVisualizeGlyphSize;
    const uint32 width = static_cast<uint32>(math::Max(size.x, 0));
    const uint32 count = math::Clamp(closures, 1u, LayeredMaxClosures);
    const uint32 fit =
        width > LayeredVisualizeValueX ? (width - LayeredVisualizeValueX) / ColumnWidth : 0u;
    LayeredVisualizeTable table;
    table.columns = math::Clamp(fit, 1u, count);
    table.blocks =
        math::Min((count + table.columns - 1) / table.columns, LayeredVisualizeMaxBlocks);
    return table;
}

LayeredVisualizeLegend MakeLayeredVisualizeLegend(LayeredVisualization mode,
                                                  const LayeredVisualizeStorage& storage) noexcept {
    LayeredVisualizeLegend legend;
    switch (mode) {
    case LayeredVisualization::ClosureCount:
        legend.count = storage.layered ? LayeredMaxClosures : 1u;
        break;
    case LayeredVisualization::ByteCount:
        legend.count = static_cast<uint32>(sizeof(layered_visualize_labels::LegendBytes) /
                                           sizeof(layered_visualize_labels::LegendBytes[0]));
        break;
    case LayeredVisualization::StorageKind:
        legend.firstKind = storage.layered ? LayeredKindSimple : LayeredVisualizeKindGBuffer;
        legend.count = storage.layered ? LayeredVisualizeKindGBuffer - LayeredKindSimple : 1u;
        break;
    default:
        break;
    }

    return legend;
}

uint32 AddLayeredVisualizationLabels(PostCanvasText& canvas, LayeredVisualization mode,
                                     IntVec2 size,
                                     const LayeredVisualizeStorage& storage) noexcept {
    using namespace layered_visualize_labels;
    if (mode == LayeredVisualization::None) {
        return 0;
    }

    constexpr int32 X = static_cast<int32>(LayeredVisualizeTextX);
    LabelWriter writer(canvas);
    writer.Add(X, static_cast<int32>(LayeredVisualizeTitleY), StringView(TitleOf(mode)),
               TitleColor);
    if (storage.layered) {
        writer.Format(X, StorageY, "Layered storage: {} bytes per pixel, up to {} closures",
                      storage.bytesPerPixel, storage.closures);
    } else {
        writer.Format(X, StorageY, "GBuffer storage: {} bytes per pixel, one closure",
                      storage.bytesPerPixel);
    }

    if (mode == LayeredVisualization::Properties) {
        AddTableNames(writer, MakeLayeredVisualizeTable(size, storage.closures),
                      storage.irradianceExposure > 0.0f);
    } else if (mode == LayeredVisualization::Closures) {
        AddTileNames(writer, size);
    } else {
        AddLegendNames(writer, mode, MakeLayeredVisualizeLegend(mode, storage));
    }

    return writer.Count();
}

} // namespace rocks::render
