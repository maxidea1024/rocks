#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCloudPass.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 구름 공급 경우 표다(Docs/Design/Ignis 14.13.4·14.13.10절): 문맥 값마다 추적 셰이더와 같은 공급
// 정의로 그린 값과 구름 공급의 값을 견준다. 뺀 값은 셋이다: ReflectionCapturePass(런타임 pass는 늘
// 거짓이고 굽기는 참)와, 런타임이 UE와 달리 0을 주는 PerInstanceFadeAmount·DistanceCullFade(굽기는
// UE의 1).
namespace rocks::bake_material_warp {

namespace warp_cloud_cases_file {

using material::IrOp;

// 표본점의 범위다: 관측 위치에서 수 km, 고도 2–5 km다.
constexpr float PlaceStep = 1234.5f;
constexpr float LayerBottom = 200000.0f;
constexpr float LayerStep = 4096.0f;
constexpr float LayerHeight = 300000.0f;
constexpr float ShadowStep = 512.25f;
constexpr float SkippingStep = 33.5f;
// 함수형 값의 인자다(반복 원점의 주기 등).
constexpr float Argument[] = {512.0f, 1024.0f, 2048.0f};
constexpr float LoosePeriod[] = {700.0f, 1300.0f, 900.0f};
// 큰 좌표를 float로 바꾼 값의 오차(cm)다. world 위치는 상위·하위 합을 더한 뒤 반올림한다.
constexpr WarpTolerance WarpWorldCentimeters{4, 0.0f};
constexpr WarpTolerance WarpPeriod{0, 0.125f};
constexpr WarpTolerance WarpUnitVector{0, 1.0e-6f};

void FillPoints(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        float* values = inputs.pixels[pixel];
        const float step = static_cast<float>(pixel + 1);
        const float side = static_cast<float>(pixel % WarpSide) - 3.5f;
        values[WarpCloudPlaceFloat] = PlaceStep * step;
        values[WarpCloudPlaceFloat + 1] = PlaceStep * side;
        values[WarpCloudPlaceFloat + 2] = LayerBottom + LayerStep * step;
        values[WarpCloudShadowFloat] = ShadowStep * static_cast<float>(pixel);
        values[WarpCloudAltitudeFloat] = LayerBottom + LayerStep * step;
        values[WarpCloudAltitudeFloat + 1] = LayerStep * step;
        values[WarpCloudAltitudeFloat + 2] = LayerStep * step / LayerHeight;
        values[WarpCloudSkippingFloat] = SkippingStep * step;
        for (uint32 component = 0; component < WarpSlotFloats; ++component) {
            values[WarpCloudDensityFloat + component] =
                step * 0.25f + static_cast<float>(component);
        }
    }
}

// 경우 이름의 문맥 값(인자 없음)이다. 이름은 "Cloud." 뒤가 문맥 값 이름이다.
StringView ContextOf(const WarpCase& item) noexcept {
    constexpr usize PrefixBytes = sizeof("Cloud.") - 1;
    return StringView(item.name.Data() + PrefixBytes, item.name.ByteCount() - PrefixBytes);
}

// 성분 셋의 Double은 Float로 바꾸고, 그 밖은 그대로 담는다.
material::IrValueId PackContext(WarpCaseBuilder& b, material::IrValueId value) noexcept {
    const material::IrType type = b.TypeOf(value);
    return type.scalar == material::IrScalar::Double
               ? b.Pack(b.Take(b.Ir().Convert(value, material::IrScalar::Float)))
               : b.Pack(value);
}

material::IrValueId BuildContext(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    return PackContext(b, b.ContextValue(ContextOf(item), {}));
}

// 실행 때 정해지는 벡터 인자(보수 밀도 + 1)를 준다.
material::IrValueId BuildVectorFunction(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const uint8 xyz[] = {0, 1, 2};
    const material::IrValueId density =
        b.Take(b.Ir().Swizzle(b.ContextValue("VolumeSampleConservativeDensity", {}), xyz));
    const material::IrValueId arguments[] = {
        b.Take(b.Ir().Binary(IrOp::Add, density, b.FloatVector(Argument, 3)))};
    return PackContext(b, b.ContextValue(ContextOf(item), arguments));
}

material::IrValueId BuildPeriod(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId arguments[] = {b.FloatVector(Argument, 3)};
    return PackContext(b, b.ContextValue(ContextOf(item), arguments));
}

// 2의 거듭제곱이 아닌 주기다.
material::IrValueId BuildLoosePeriod(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    const material::IrValueId arguments[] = {b.FloatVector(LoosePeriod, 3)};
    return PackContext(b, b.ContextValue("PeriodicWorldOrigin", arguments));
}

material::IrValueId BuildTexCoord(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    (void)item;
    return b.Pack(b.TexCoord(1));
}

#define IGNIS_WARP_CLOUD(context, builder, allowed)                                                \
    {.name = "Cloud." context,                                                                     \
     .op = IrOp::Extern,                                                                           \
     .build = builder,                                                                             \
     .tolerance = allowed,                                                                         \
     .fill = FillPoints,                                                                           \
     .pass = &WarpCloudPass}

constexpr WarpCase CloudCases[] = {
    IGNIS_WARP_CLOUD("WorldPosition", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("WorldPositionNoShaderOffsets", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("LocalPosition", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("LocalPositionNoShaderOffsets", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("PrimitivePosition", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("PrimitivePositionNoShaderOffsets", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("TranslatedWorldPosition", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("TranslatedWorldPositionNoShaderOffsets", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("CameraVector", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("ReflectionVector", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("CloudSampleAltitude", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("CloudSampleAltitudeInLayer", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("CloudSampleNormAltitudeInLayer", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("CloudSampleShadowSampleDistance", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("VolumeSampleConservativeDensity", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("CloudEmptySpaceSkippingSphereCenterWorldPosition", BuildContext,
                     WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("CloudEmptySpaceSkippingSphereRadius", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("CameraPosition", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("WorldViewOrigin", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("PreViewTranslation", BuildContext, WarpWorldCentimeters),
    IGNIS_WARP_CLOUD("PeriodicWorldOrigin", BuildPeriod, WarpPeriod),
    IGNIS_WARP_CLOUD("PeriodicWorldOriginPow2", BuildPeriod, WarpPeriod),
    {.name = "Cloud.PeriodicWorldOrigin.loose",
     .op = IrOp::Extern,
     .build = BuildLoosePeriod,
     .tolerance = WarpPeriod,
     .fill = FillPoints,
     .pass = &WarpCloudPass},
    IGNIS_WARP_CLOUD("ViewFieldOfView", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("ViewTanHalfFieldOfView", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("ViewCotanHalfFieldOfView", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("FirstPersonFieldOfView", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("FirstPersonTanHalfFieldOfView", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("FirstPersonCotanHalfFieldOfView", BuildContext, WarpUnitVector),
    IGNIS_WARP_CLOUD("FirstPersonScale", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("PreExposure", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("OneOverPreExposure", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("IsOrthographic", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("Time", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("LightBakePass", BuildContext, WarpExact),
    {.name = "Cloud.TexCoord",
     .op = IrOp::Extern,
     .build = BuildTexCoord,
     .fill = FillPoints,
     .pass = &WarpCloudPass},
    IGNIS_WARP_CLOUD("VertexColor", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("VertexNormal", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("VertexTangent", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("PixelNormal", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("TwoSidedSign", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("UnMirrored", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("LightVector", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("ObjectRadius", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("ObjectBounds", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("PerInstanceRandom", BuildContext, WarpExact),
    IGNIS_WARP_CLOUD("TransformTangentVectorToWorld", BuildVectorFunction, WarpExact),
    IGNIS_WARP_CLOUD("TransformWorldVectorToTangent", BuildVectorFunction, WarpExact),
    IGNIS_WARP_CLOUD("TransformTangentNormalToWorld", BuildVectorFunction, WarpUnitVector),
};

#undef IGNIS_WARP_CLOUD

} // namespace warp_cloud_cases_file

Span<const WarpCase> WarpCloudCases() noexcept {
    return warp_cloud_cases_file::CloudCases;
}

} // namespace rocks::bake_material_warp
