#include <UnrealExchange/ExchangeSkeletalMeshLodSettings.h>

#include "ExchangeMeshSettingTables.h"

// 스킨 메시 LOD 설정 에셋의 설정 번역 표다(Docs/Design/UnrealExchange 27.2절 2번).

namespace rocks {

namespace exchange_skeletal_mesh_lod_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// 멤버 표가 있고 출력 키가 다른 행이다.
template <usize Count>
constexpr ExchangeSettingRow RenamedStruct(StringView key, Kind kind,
                                           const ExchangeSettingRow (&members)[Count],
                                           StringView rocksKey) noexcept {
    return ExchangeSettingRow{key, kind, 0, members, Count, StringView(), rocksKey};
}

// UE EBoneFilterActionOption → SkeletalMeshBoneFilter. 화면에 없는 값 Invalid는 거부한다.
constexpr ExchangeSettingRow BoneFilterValues[] = {
    EnumValue("Remove", "Remove"),
    EnumValue("Keep", "Keep"),
};

// UE FBoneFilter → SkeletalMeshBoneFilterEntry.
constexpr ExchangeSettingRow BoneMembers[] = {
    Row("bExcludeSelf"),
    Renamed("BoneName", "bone"),
};

// UE FSkeletalMeshLODGroupSettings → SkeletalMeshLodPreset.
constexpr ExchangeSettingRow LodMembers[] = {
    Row("ScreenSize", Kind::PerPlatformFloat),
    Row("LODHysteresis"),
    RenamedStruct("BoneFilterActionOption", Kind::EnumMap, BoneFilterValues, "boneFilter"),
    RenamedStruct("BoneList", Kind::StructArray, BoneMembers, "bones"),
    Row("BonesToPrioritize"),
    Row("SectionsToPrioritize"),
    Row("WeightOfPrioritization"),
    Row("BakePose", Kind::Reference),
    RenamedStruct("ReductionSettings", Kind::Struct, SkeletalReductionMembers, "reduction"),
    UnsupportedRow("bAllowMeshDeformer", "true"),
};

// 27.2절 2번 표 순서다.
constexpr ExchangeSettingRow LodSettingRows[] = {
    // 0–1: Rocks SkeletalMeshLodSettings 필드로 옮긴다.
    Row("MinLod", Kind::PerPlatformFloat),
    RenamedStruct("LODGroups", Kind::StructArray, LodMembers, "lods"),
    // 2–8: Rocks 필드가 없다(UE 기본값 — USkeletalMeshLODSettings 생성자).
    UnsupportedRow("MinQualityLevelLod", R"({"Default": 0, "PerQuality": []})"),
    UnsupportedRow("DisableBelowMinLodStripping", R"({"Default": false, "PerPlatform": []})"),
    UnsupportedRow("bOverrideLODStreamingSettings", "false"),
    UnsupportedRow("bSupportLODStreaming", R"({"Default": false, "PerPlatform": []})"),
    UnsupportedRow("MaxNumStreamedLODs", R"({"Default": 0, "PerPlatform": []})"),
    UnsupportedRow("MaxNumOptionalLODs", R"({"Default": 0, "PerPlatform": []})"),
    UnsupportedRow("NoRefStreamingLODBias", R"({"Default": -1, "PerQuality": []})"),
};

static_assert(sizeof(LodSettingRows) / sizeof(LodSettingRows[0]) ==
                  ExchangeSkeletalMeshLodSettingRowCount,
              "LOD setting rows must match ExchangeSkeletalMeshLodSettingRowCount");

} // namespace exchange_skeletal_mesh_lod_settings

Span<const ExchangeSettingRow> ExchangeSkeletalMeshLodSettingRows() noexcept {
    using namespace exchange_skeletal_mesh_lod_settings;
    return Span<const ExchangeSettingRow>(LodSettingRows);
}

} // namespace rocks
