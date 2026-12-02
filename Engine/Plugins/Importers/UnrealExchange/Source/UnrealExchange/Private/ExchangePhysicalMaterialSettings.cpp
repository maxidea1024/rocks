#include <UnrealExchange/ExchangePhysicalMaterialSettings.h>

#include "ExchangeMeshSettingTables.h"

// 물리 재질 설정 번역 표다(Docs/Design/UnrealExchange 19.2절 2번).

namespace rocks {

namespace exchange_physical_material_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// 19.2절 2번 표 순서다(행 번호 = 배열 번호 — ExchangePhysicalMaterialSettingRow).
constexpr ExchangeSettingRow PhysicalMaterialRows[] = {
    // 0–9: Rocks PhysicalMaterial 필드로 옮긴다(이름은 대소문자만 다르다).
    Row("Friction"),
    Row("StaticFriction"),
    Row("FrictionCombineMode", Kind::Enum),
    Row("Restitution"),
    Row("RestitutionCombineMode", Kind::Enum),
    Row("Density"),
    Row("SleepLinearVelocityThreshold"),
    Row("SleepAngularVelocityThreshold"),
    Row("SleepCounterThreshold"),
    Row("RaiseMassToPower"),
    // 10: 코드가 본다(UE EPhysicalSurface 이름 → 번호, 19.2절 3번).
    Row("SurfaceType", Kind::Ignore),
    // 11–17: Rocks 필드가 없다(UE 기본값 — UPhysicalMaterial 생성자·FPhysicalMaterialStrength).
    UnsupportedRow("bOverrideFrictionCombineMode", "false"),
    UnsupportedRow("bOverrideRestitutionCombineMode", "false"),
    UnsupportedRow("Strength",
                   R"({"TensileStrength": 2, "CompressionStrength": 20, "ShearStrength": 6})"),
    UnsupportedRow("DamageModifier", R"({"DamageThresholdMultiplier": 1})"),
    UnsupportedRow("SoftCollisionMode", R"("None")"),
    UnsupportedRow("SoftCollisionThickness", "0"),
    UnsupportedRow("BaseFrictionImpulse", "0"),
    // 18–19: 편집기 값이다.
    Row("DebugColor", Kind::Ignore),
    Row("bShowExperimentalProperties", Kind::Ignore),
};

static_assert(sizeof(PhysicalMaterialRows) / sizeof(PhysicalMaterialRows[0]) ==
                  ExchangePhysicalMaterialSettingRowCount,
              "physical material setting rows must match ExchangePhysicalMaterialSettingRowCount");

} // namespace exchange_physical_material_settings

Span<const ExchangeSettingRow> ExchangePhysicalMaterialSettingRows() noexcept {
    using namespace exchange_physical_material_settings;
    return Span<const ExchangeSettingRow>(PhysicalMaterialRows);
}

} // namespace rocks
