#include "BakeFingerprints.h"

#include "../Extract/LightValues.h"

#include <AssetNugget/NuggetKey.h>
#include <Base/Endian.h>

// 항목 지문(Docs/Design/Ignis 14.9.10절 "값").
namespace rocks::bake_extract {

void WriteFingerprintHead(NuggetKeyWriter& writer, FingerprintKind kind) noexcept {
    writer.WriteString("Rocks.IgnisFingerprint");
    writer.WriteU32(static_cast<uint32>(kind));
}

Result<uint64> FinishFingerprint(NuggetKeyWriter& writer) noexcept {
    auto digest = writer.Finish();
    if (!digest) {
        return Result<uint64>::Failure(digest.Error());
    }

    const uint64 value = LoadLittleEndian<uint64>(digest.Value().bytes);
    return Result<uint64>::Success(value == 0 ? 1 : value);
}

void WriteReal(NuggetKeyWriter& writer, float value) noexcept {
    writer.WriteF32(value == 0.0f ? 0.0f : value);
}

void WriteReal(NuggetKeyWriter& writer, double value) noexcept {
    writer.WriteF64(value == 0.0 ? 0.0 : value);
}

void WriteReals(NuggetKeyWriter& writer, const Vec3& value) noexcept {
    WriteReal(writer, value.x);
    WriteReal(writer, value.y);
    WriteReal(writer, value.z);
}

void WriteReals(NuggetKeyWriter& writer, const Vec3d& value) noexcept {
    WriteReal(writer, value.x);
    WriteReal(writer, value.y);
    WriteReal(writer, value.z);
}

void WriteReals(NuggetKeyWriter& writer, const Mat4d& value) noexcept {
    for (int row = 0; row < 4; ++row) {
        const Vec4d values = value.Row(row);
        WriteReal(writer, values.x);
        WriteReal(writer, values.y);
        WriteReal(writer, values.z);
        WriteReal(writer, values.w);
    }
}

Result<uint64> InstanceFingerprint(const InstanceFingerprintInput& input) noexcept {
    NuggetKeyWriter writer;
    WriteFingerprintHead(writer, FingerprintKind::Instance);
    writer.WriteU32(input.lod);
    WriteReals(writer, input.world);
    writer.WriteBool(input.overridesResolution);
    writer.WriteI64(input.overridesResolution ? input.overriddenResolution : 0);
    writer.WriteDigest(input.shapeKey);
    return FinishFingerprint(writer);
}

Result<uint64> InstancesFingerprint(const InstancesFingerprintInput& input) noexcept {
    NuggetKeyWriter writer;
    WriteFingerprintHead(writer, FingerprintKind::Instances);
    WriteReals(writer, input.world);
    writer.WriteDigest(input.shapeKey);
    writer.WriteDigest(input.placedHash);
    return FinishFingerprint(writer);
}

Result<ContentHash> BentMeshShapeKey(const ContentHash& shapeKey,
                                     const ContentHash& bend) noexcept {
    if (bend == ContentHash{}) {
        return Result<ContentHash>::Success(shapeKey);
    }

    NuggetKeyWriter writer;
    writer.WriteString("Rocks.IgnisBentMesh");
    writer.WriteDigest(shapeKey);
    writer.WriteDigest(bend);
    return writer.Finish();
}

Result<uint64> LightFingerprint(const LightValues& values) noexcept {
    const BakeLight& light = values.light;
    const bool isStatic = light.mobility == BakeLightMobility::Static;
    if (!values.bakeable || (isStatic && !values.hasIntensity)) {
        return Result<uint64>::Success(0);
    }

    NuggetKeyWriter writer;
    WriteFingerprintHead(writer, FingerprintKind::Light);
    writer.WriteU32(static_cast<uint32>(light.type));
    writer.WriteU32(static_cast<uint32>(light.mobility));
    if (light.type != BakeLightType::Directional) {
        WriteReals(writer, values.worldPosition);
    }

    WriteReals(writer, light.direction);
    WriteReals(writer, light.tangent);
    // Stationary의 직접광은 동적이라 세기·색을 바꿔도 구운 결과를 쓴다(UE LightComponent.cpp).
    if (isStatic) {
        WriteReal(writer, values.intensity);
        WriteReal(writer, light.color.r);
        WriteReal(writer, light.color.g);
        WriteReal(writer, light.color.b);
    }

    writer.WriteU32(static_cast<uint32>(values.intensityUnits));
    WriteReal(writer, light.attenuationRadius);
    writer.WriteBool(light.useInverseSquaredFalloff);
    WriteReal(writer, light.lightFalloffExponent);
    WriteReal(writer, light.innerConeAngle);
    WriteReal(writer, light.outerConeAngle);
    WriteReal(writer, light.sourceWidth);
    WriteReal(writer, light.sourceHeight);
    WriteReal(writer, light.barnDoorAngle);
    WriteReal(writer, light.barnDoorLength);
    WriteReal(writer, light.lightSourceSoftAngle);
    WriteReal(writer, light.indirectLightingIntensity);
    WriteReal(writer, light.indirectLightingSaturation);
    writer.WriteBool(light.castShadow);
    writer.WriteBool(light.useAreaShadowsForStationaryLight);
    writer.WriteGuid(values.ies.value);
    writer.WriteBool(values.useIesBrightness);
    WriteReal(writer, values.iesBrightnessScale);
    writer.WriteGuid(values.sourceTexture.value);
    WriteReal(writer, values.sourceTextureScale.x);
    WriteReal(writer, values.sourceTextureScale.y);
    WriteReal(writer, values.sourceTextureOffset.x);
    WriteReal(writer, values.sourceTextureOffset.y);
    return FinishFingerprint(writer);
}

} // namespace rocks::bake_extract
