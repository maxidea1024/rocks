// 지형 설정 시험(Docs/Design/Terrain 12.1절 "에셋·설정", 7.5절 끝 TN2a 세부): 기본값과 편집 범위를
// UE ULandscapeSettings(L/Public/LandscapeSettings.h:97–167)와 대조한다.
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Meta/EditorMetadata.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_settings_tests_file {

namespace {

// 설정 스키마의 필드 하나다(없으면 null).
const FieldSchema* FindSettingsField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

// 필드의 편집 범위가 정수 [minimum, maximum]인지다(없는 끝은 None).
bool IntegerRange(const FieldSchema* field, EditNumber::Kind kind, int64 minimum,
                  int64 maximum) noexcept {
    if (field == nullptr || field->editor == nullptr) {
        return false;
    }

    const EditNumber& low = field->editor->min;
    const EditNumber& high = field->editor->max;
    const auto same = [&](const EditNumber& number, int64 value) noexcept {
        if (number.kind != kind) {
            return false;
        }

        return kind == EditNumber::Kind::Int ? number.integer == value
                                             : number.unsignedValue == static_cast<uint64>(value);
    };
    return same(low, minimum) && same(high, maximum);
}

// 필드의 편집 하한이 실수 minimum인지, 상한이 maximum인지(hasMaximum이 거짓이면 상한 없음)다.
bool RealRange(const FieldSchema* field, double minimum, bool hasMaximum, double maximum) noexcept {
    if (field == nullptr || field->editor == nullptr) {
        return false;
    }

    const EditNumber& low = field->editor->min;
    const EditNumber& high = field->editor->max;
    const bool lowSame = low.kind == EditNumber::Kind::Float &&
                         low.real == static_cast<double>(static_cast<float>(minimum));
    const bool highSame = hasMaximum
                              ? high.kind == EditNumber::Kind::Float &&
                                    high.real == static_cast<double>(static_cast<float>(maximum))
                              : high.kind == EditNumber::Kind::None;
    return lowSame && highSame;
}

} // namespace

// 기본값은 UE 생성자·선언 값과 같다(새로 더한 넷 — 가져오기 캐시·spline 아이콘 둘·TAA 포함).
TEST(Terrain_SettingsDefaultsMatchUe) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    const TerrainSettings settings(env.allocator);
    CHECK(settings.maxNumberOfLayers == 8);
    CHECK(settings.showDialogForAutomaticLayerCreation);
    CHECK(settings.maxComponents == 256);
    CHECK(settings.maxImageImportCacheSizeMegaBytes == 256u);
    CHECK(settings.paintStrengthGamma == 2.2f);
    CHECK(settings.disablePaintingStartupSlowdown);
    CHECK(settings.sideResolutionLimit == 2048);
    CHECK(settings.defaultTerrainMaterial.ByteCount() == 0);
    CHECK(settings.defaultLayerInfoObject.ByteCount() == 0);
    CHECK(settings.brushSizeUiMax == 8192.0f);
    CHECK(settings.brushSizeClampMax == 65536.0f);
    CHECK(!settings.updateEditLayersDuringInteractiveChanges);
    CHECK(settings.splineIconWorldZOffset == 100.0f);
    CHECK(settings.splineIconScale == 125.0f);
    CHECK(settings.displayTargetLayerThumbnails);
    CHECK(settings.disableTemporalAntiAliasingInTerrainMode);
    CHECK(settings.targetLayerDefaultBlendMethod == TerrainLayerBlendMethod::None);
}

// 편집 범위는 UE ClampMin·ClampMax와 같다(범위가 없는 UE 값은 범위 없음).
TEST(Terrain_SettingsRangesMatchUe) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterTerrainTypes(env.modules));
    auto lease = env.types.AcquireValueType(GeneratedType<TerrainSettings>::Id(), TypeKind::Struct);
    REQUIRE(lease);
    const TypeSchema& schema = lease.Value().Schema();
    CHECK(
        IntegerRange(FindSettingsField(schema, "maxNumberOfLayers"), EditNumber::Kind::Int, 1, 32));
    CHECK(IntegerRange(FindSettingsField(schema, "maxImageImportCacheSizeMegaBytes"),
                       EditNumber::Kind::UInt, 1, 1024));
    CHECK(RealRange(FindSettingsField(schema, "paintStrengthGamma"), 0.0, true, 10.0));
    CHECK(RealRange(FindSettingsField(schema, "splineIconWorldZOffset"), 0.0, false, 0.0));
    CHECK(RealRange(FindSettingsField(schema, "splineIconScale"), 32.0, false, 0.0));

    const FieldSchema* components = FindSettingsField(schema, "maxComponents");
    REQUIRE(components != nullptr && components->editor != nullptr);
    CHECK(components->editor->min.kind == EditNumber::Kind::None &&
          components->editor->max.kind == EditNumber::Kind::None);
}

} // namespace rocks::test::terrain_settings_tests_file
