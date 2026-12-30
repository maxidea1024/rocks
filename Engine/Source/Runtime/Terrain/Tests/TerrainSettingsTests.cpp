// 지형 설정 시험(Docs/Design/Terrain 12.1절 "에셋·설정", 7.5절 끝 TN2a 세부): 기본값과 편집 범위를
// UE ULandscapeSettings(L/Public/LandscapeSettings.h:97–167)와 대조하고, Validate 경계와 설정
// 문맥 등록(Engine branch·Terrain 섹션, 범위 밖 층 거부)을 본다.
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Meta/EditorMetadata.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_settings_tests_file {

namespace {

float SettingsNaN() noexcept {
    return platform::BitCast<float>(0x7fc00000u);
}

float SettingsInfinity() noexcept {
    return platform::BitCast<float>(0x7f800000u);
}

// 기본값에 change를 한 설정을 Validate가 InvalidArgument로 거부하는지다.
template <class Change>
bool SettingsRejected(Allocator& allocator, Change change) noexcept {
    TerrainSettings settings(allocator);
    change(settings);
    auto valid = TerrainSettings::Validate(settings);
    return !valid && valid.Error() == ErrorCode::InvalidArgument;
}

// 기본값에 change를 한 설정을 Validate가 받는지다.
template <class Change>
bool SettingsAccepted(Allocator& allocator, Change change) noexcept {
    TerrainSettings settings(allocator);
    change(settings);
    return TerrainSettings::Validate(settings).IsOk();
}

// 설정 문맥에 Engine branch 층으로 얹을 지형 설정이다(범위 안 값).
constexpr const char* TerrainLayerText = R"({
  "Terrain": { "maxNumberOfLayers": 12, "paintStrengthGamma": 3.5,
               "targetLayerDefaultBlendMethod": "PremultipliedAlphaBlending" }
})";

// 범위 밖 값의 층이다(Validate 훅이 얹을 때 거부한다).
constexpr const char* TerrainOutOfRangeLayerText = R"({ "Terrain": { "splineIconScale": 16 } })";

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

// Validate: 기본값은 받고, 칸마다 경계 안은 받고 경계 밖·NaN·무한은 거부한다(조용히 자르지 않는다).
TEST(Terrain_SettingsValidateBounds) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    const TerrainSettings defaults(allocator);
    CHECK(TerrainSettings::Validate(defaults));

    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.maxNumberOfLayers = 1; }));
    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.maxNumberOfLayers = 32; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.maxNumberOfLayers = 0; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.maxNumberOfLayers = 33; }));

    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.maxComponents = 1; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.maxComponents = 0; }));
    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.sideResolutionLimit = 1; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.sideResolutionLimit = -1; }));

    CHECK(SettingsAccepted(allocator,
                           [](TerrainSettings& s) { s.maxImageImportCacheSizeMegaBytes = 1; }));
    CHECK(SettingsAccepted(allocator,
                           [](TerrainSettings& s) { s.maxImageImportCacheSizeMegaBytes = 1024; }));
    CHECK(SettingsRejected(allocator,
                           [](TerrainSettings& s) { s.maxImageImportCacheSizeMegaBytes = 0; }));
    CHECK(SettingsRejected(allocator,
                           [](TerrainSettings& s) { s.maxImageImportCacheSizeMegaBytes = 1025; }));

    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.paintStrengthGamma = 0.0f; }));
    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.paintStrengthGamma = 10.0f; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.paintStrengthGamma = -0.01f; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.paintStrengthGamma = 10.01f; }));
    CHECK(SettingsRejected(allocator,
                           [](TerrainSettings& s) { s.paintStrengthGamma = SettingsNaN(); }));

    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.brushSizeUiMax = 0.0f; }));
    CHECK(SettingsRejected(allocator,
                           [](TerrainSettings& s) { s.brushSizeUiMax = SettingsInfinity(); }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.brushSizeClampMax = -1.0f; }));
    CHECK(SettingsRejected(allocator,
                           [](TerrainSettings& s) { s.brushSizeClampMax = SettingsNaN(); }));

    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.splineIconWorldZOffset = 0.0f; }));
    CHECK(
        SettingsRejected(allocator, [](TerrainSettings& s) { s.splineIconWorldZOffset = -0.01f; }));
    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) { s.splineIconScale = 32.0f; }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) { s.splineIconScale = 31.99f; }));
    CHECK(
        SettingsRejected(allocator, [](TerrainSettings& s) { s.splineIconScale = SettingsNaN(); }));

    CHECK(SettingsAccepted(allocator, [](TerrainSettings& s) {
        s.targetLayerDefaultBlendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    }));
    CHECK(SettingsRejected(allocator, [](TerrainSettings& s) {
        s.targetLayerDefaultBlendMethod = static_cast<TerrainLayerBlendMethod>(3);
    }));
}

// 설정 등록: Terrain 모듈 등록 함수와 같은 RegisterSettings<TerrainSettings>가 Engine branch의
// Terrain 섹션에 서고, 그 섹션의 층 값이 Sync 뒤 보이며, 범위 밖 층은 얹을 때 거부되고 문맥 값은
// 바뀌지 않는다.
TEST(Terrain_SettingsRegisterUnderEngineTerrainSection) {
    config::ConfigFixture fixture;
    REQUIRE(RegisterTerrainTypes(fixture.registration));
    config::ConfigContext& context = fixture.Context();
    REQUIRE(context.RegisterSettings<TerrainSettings>());
    CHECK(context.Get<TerrainSettings>().maxNumberOfLayers == 8);

    REQUIRE(context.AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                                 TerrainLayerText));
    REQUIRE(context.Sync());
    const TerrainSettings& layered = context.Get<TerrainSettings>();
    CHECK(layered.maxNumberOfLayers == 12);
    CHECK(layered.paintStrengthGamma == 3.5f);
    CHECK(layered.targetLayerDefaultBlendMethod ==
          TerrainLayerBlendMethod::PremultipliedAlphaBlending);

    CHECK(fixture.Rejects(config::ConfigLayer::Project, "Engine", TerrainOutOfRangeLayerText));
    REQUIRE(context.Sync());
    CHECK(context.Get<TerrainSettings>().splineIconScale == 125.0f);
}

} // namespace rocks::test::terrain_settings_tests_file
