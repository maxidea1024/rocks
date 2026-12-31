#include <UnrealExchange/ExchangeGrassTypeSettings.h>

#include "ExchangeMeshSettingTables.h"

// 지형 grass 종류 설정 번역 테이블이다(Docs/Design/UnrealExchange 24.2절 2번).

namespace rocks {

namespace exchange_grass_type_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// UE FFloatInterval → Interval<float>.
constexpr ExchangeSettingRow IntervalMembers[] = {
    Renamed("Min", "min"),
    Renamed("Max", "max"),
};

constexpr ExchangeSettingRow ChannelMembers[] = {
    Row("bChannel0"),
    Row("bChannel1"),
    Row("bChannel2"),
};

constexpr ExchangeSettingRow ValueRow(StringView key, Kind kind, StringView rocksKey) noexcept {
    ExchangeSettingRow row = Row(key, kind);
    row.rocksKey = rocksKey;
    return row;
}

// UE FGrassVariety다. 밀도와 두 거리의 여섯 행만 쓰는 쪽에 따라 다르다.
constexpr usize VarietyRowCount = 30;

struct VarietyTable {
    ExchangeSettingRow rows[VarietyRowCount];
};

constexpr VarietyTable MakeVarietyTable(bool usesQualityLevels) noexcept {
    const Kind platform = usesQualityLevels ? Kind::Ignore : Kind::PerPlatformFloat;
    const Kind quality = usesQualityLevels ? Kind::PerQualityFloat : Kind::Ignore;
    return VarietyTable{{
        Row("GrassMesh", Kind::Reference),
        Row("OverrideMaterials", Kind::ReferenceSlots),
        ValueRow("GrassDensity", platform, "grassDensity"),
        ValueRow("GrassDensityQuality", quality, "grassDensity"),
        ValueRow("StartCullDistance", platform, "startCullDistance"),
        ValueRow("StartCullDistanceQuality", quality, "startCullDistance"),
        ValueRow("EndCullDistance", platform, "endCullDistance"),
        ValueRow("EndCullDistanceQuality", quality, "endCullDistance"),
        Row("bUseGrid"),
        Row("PlacementJitter"),
        Row("MinLOD"),
        StructRow("AllowedDensityRange", Kind::Struct, IntervalMembers),
        Row("Scaling", Kind::Enum),
        StructRow("ScaleX", Kind::Struct, IntervalMembers),
        StructRow("ScaleY", Kind::Struct, IntervalMembers),
        StructRow("ScaleZ", Kind::Struct, IntervalMembers),
        Row("bWeightAttenuatesMaxScale"),
        Row("MaxScaleWeightAttenuation"),
        Row("RandomRotation"),
        Row("AlignToSurface"),
        Row("bAlignToTriangleNormals"),
        StructRow("LightingChannels", Kind::Struct, ChannelMembers),
        Row("bReceivesDecals"),
        Row("bAffectDistanceFieldLighting"),
        Row("bCastDynamicShadow"),
        Row("bCastContactShadow"),
        Renamed("InstanceWorldPositionOffsetDisableDistance", "worldPositionOffsetDisableDistance"),
        // Rocks 필드가 없다(UE 기본값 — FGrassVariety 생성자).
        UnsupportedRow("bUseLandscapeLightmap", "false"),
        UnsupportedRow("ShadowCacheInvalidationBehavior", R"("Auto")"),
        // Rocks 인스턴스는 늘 CPU에 있다.
        Row("bKeepInstanceBufferCPUCopy", Kind::Ignore),
    }};
}

constexpr VarietyTable PlatformVarieties = MakeVarietyTable(false);
constexpr VarietyTable QualityVarieties = MakeVarietyTable(true);

constexpr ExchangeSettingRow
VarietiesRow(const ExchangeSettingRow (&members)[VarietyRowCount]) noexcept {
    ExchangeSettingRow row = StructRow("GrassVarieties", Kind::StructArray, members);
    row.rocksKey = "varieties";
    return row;
}

// 최상위 행이다(ExchangeGrassTypeSettingRow 순서).
constexpr ExchangeSettingRow PlatformRows[] = {
    VarietiesRow(PlatformVarieties.rows),
    Renamed("bEnableDensityScaling", "enableDensityScaling"),
    // UE가 값에서 다시 계산하는 해시다.
    Row("StateHash", Kind::Ignore),
};
constexpr ExchangeSettingRow QualityRows[] = {
    VarietiesRow(QualityVarieties.rows),
    PlatformRows[1],
    PlatformRows[2],
};

static_assert(sizeof(PlatformRows) / sizeof(PlatformRows[0]) == ExchangeGrassTypeSettingRowCount,
              "grass type setting rows must match ExchangeGrassTypeSettingRow");

} // namespace exchange_grass_type_settings

Span<const ExchangeSettingRow> ExchangeGrassTypeSettingRows(bool usesQualityLevels) noexcept {
    using namespace exchange_grass_type_settings;
    return usesQualityLevels ? Span<const ExchangeSettingRow>(QualityRows)
                             : Span<const ExchangeSettingRow>(PlatformRows);
}

} // namespace rocks
