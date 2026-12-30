#include "TerrainBodyMaterialBytes.h"

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>

namespace rocks::terrain {

namespace {

constexpr uint8 BodyMaterialMaxCombineMode = static_cast<uint8>(CombineMode::Max);

} // namespace

void WriteBodyMaterial(ByteWriter& writer, const BodyMaterial& material) noexcept {
    writer.WriteF64LE(material.friction);
    writer.WriteF64LE(material.staticFriction);
    writer.WriteF64LE(material.restitution);
    writer.WriteF64LE(material.density);
    writer.WriteF64LE(material.raiseMassToPower);
    writer.WriteU8(static_cast<uint8>(material.frictionCombineMode));
    writer.WriteU8(static_cast<uint8>(material.restitutionCombineMode));
    writer.WriteU8(material.surfaceType);
    writer.WriteU64LE(material.source.value.high);
    writer.WriteU64LE(material.source.value.low);
}

Result<BodyMaterial> ReadBodyMaterial(ByteReader& reader) noexcept {
    BodyMaterial material;
    material.friction = reader.ReadF64LE();
    material.staticFriction = reader.ReadF64LE();
    material.restitution = reader.ReadF64LE();
    material.density = reader.ReadF64LE();
    material.raiseMassToPower = reader.ReadF64LE();
    const uint8 frictionCombine = reader.ReadU8();
    const uint8 restitutionCombine = reader.ReadU8();
    material.surfaceType = reader.ReadU8();
    material.source.value.high = reader.ReadU64LE();
    material.source.value.low = reader.ReadU64LE();
    if (reader.Failed() || frictionCombine > BodyMaterialMaxCombineMode ||
        restitutionCombine > BodyMaterialMaxCombineMode) {
        return Result<BodyMaterial>::Failure(ErrorCode::CorruptData);
    }

    material.frictionCombineMode = static_cast<CombineMode>(frictionCombine);
    material.restitutionCombineMode = static_cast<CombineMode>(restitutionCombine);
    return Result<BodyMaterial>::Success(material);
}

} // namespace rocks::terrain
