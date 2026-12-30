// Target Layers의 줄이 보이는 글과 색(Docs/Design/Terrain 8.10.5절).
#include "TerrainLayerText.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

constexpr TextLiteral LayerBlendNone = Loc("TerrainEditor.Layers.Blend.None", "None");
constexpr TextLiteral LayerBlendFinal =
    Loc("TerrainEditor.Layers.Blend.FinalWeight", "Final Weight Blending");
constexpr TextLiteral LayerBlendPremultiplied =
    Loc("TerrainEditor.Layers.Blend.PremultipliedAlpha", "Premultiplied Alpha Blending");
constexpr TextLiteral LayerBlendGrouped =
    Loc("TerrainEditor.Layers.Blend.Grouped", "{Method} ({Group})");
constexpr TextLiteral LayerGroupUnnamed =
    Loc("TerrainEditor.Layers.Blend.UnnamedGroup", "(unnamed)");
constexpr TextLiteral LayerTipText =
    Loc("TerrainEditor.Layers.Thumbnail.ToolTip", "{Name}\nBlend Method: {Method}");
constexpr TextLiteral LayerTipGroupText =
    Loc("TerrainEditor.Layers.Thumbnail.GroupToolTip",
        "{Name}\nBlend Method: {Method}\nBlend Group: {Group}");

// 섞기 묶음의 키를 짓는 자리다.
constexpr usize LayerGroupKeyCapacity = 128;

constexpr TextLiteral LayerVisibilityText = Loc("TerrainEditor.Layers.Visibility", "Visibility");

} // namespace

Text TerrainVisibilityLayerText() noexcept {
    return Text(LayerVisibilityText);
}

Text TerrainBlendMethodText(TerrainLayerBlendMethod method) noexcept {
    switch (method) {
    case TerrainLayerBlendMethod::FinalWeightBlending:
        return Text(LayerBlendFinal);
    case TerrainLayerBlendMethod::PremultipliedAlphaBlending:
        return Text(LayerBlendPremultiplied);
    case TerrainLayerBlendMethod::None:
        break;
    }

    return Text(LayerBlendNone);
}

Text TerrainLayerBlendText(const TerrainLayerEntry& entry) noexcept {
    if (!entry.hasLayerInfo) {
        return {};
    }

    Text method = TerrainBlendMethodText(entry.blendMethod);
    return entry.blendGroup.IsEmpty()
               ? Move(method)
               : LayerBlendGrouped.Format(
                     {{"Method", method}, {"Group", Text::FromValue(entry.blendGroup.View())}});
}

Text TerrainLayerToolTip(const TerrainLayerEntry& entry) noexcept {
    if (!entry.hasLayerInfo) {
        return {};
    }

    const Text name = Text::FromValue(entry.name.View());
    const Text method = TerrainBlendMethodText(entry.blendMethod);
    if (entry.blendMethod == TerrainLayerBlendMethod::None) {
        return LayerTipText.Format({{"Name", name}, {"Method", method}});
    }

    const Text group = entry.blendGroup.IsEmpty() ? Text(LayerGroupUnnamed)
                                                  : Text::FromValue(entry.blendGroup.View());
    return LayerTipGroupText.Format({{"Name", name}, {"Method", method}, {"Group", group}});
}

Optional<LinearColor> TerrainLayerGroupColor(const TerrainLayerEntry& entry) noexcept {
    if (!entry.hasLayerInfo || entry.blendMethod == TerrainLayerBlendMethod::None) {
        return {};
    }

    // 묶음 이름은 대소문자를 가리지 않는다. 같은 묶음이면 같은 색이어야 한다.
    // ASCII 대문자만 하나씩 바꾸고 나머지 구간은 통째로 붙인다(byte 하나씩 붙이면 여러 byte 글자가
    // 잘못된 UTF-8로 빠져, 이름이 다른 묶음의 색이 같아진다).
    StringBuilder<LayerGroupKeyCapacity> key(TerrainAllocator());
    (void)key.TryAppendFormat("{}:", static_cast<uint32>(entry.blendMethod));
    const StringView group = entry.blendGroup.View();
    usize start = 0;
    for (usize index = 0; index < group.ByteCount(); ++index) {
        const char letter = group.Data()[index];
        if (letter < 'A' || letter > 'Z') {
            continue;
        }

        const char lower = static_cast<char>(letter - 'A' + 'a');
        (void)key.TryAppend(group.SliceBytes(start, index - start));
        (void)key.TryAppend(StringView(&lower, 1));
        start = index + 1;
    }

    (void)key.TryAppend(group.SliceBytes(start, group.ByteCount() - start));

    return TerrainLayerInfo::MakeUsageDebugColor(key.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
