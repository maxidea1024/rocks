#include "BakeHlodSurfaceReader.h"

#include "BakeHlodProgram.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvaluator.h"

#include <RenderData/MaterialEnums.h>

namespace rocks::bake_hlod_surface_reader {

namespace {

using bake_material::BakeMaterialSlot;

// [0, 1]로 자른다. NaN은 0이고, 결과가 없으면 fallback이다.
float Saturated(const BakeMaterialSlot& slot, uint32 lane, float fallback) noexcept {
    return slot.words == nullptr
               ? fallback
               : bake_material::EvalSaturate(bake_material::EvalFloat(slot.Lane(lane)[0]));
}

Vec3 Vector(const BakeMaterialSlot& slot, uint32 lane, const Vec3& fallback) noexcept {
    if (slot.words == nullptr) {
        return fallback;
    }

    const uint32* words = slot.Lane(lane);
    return Vec3(bake_material::EvalFloat(words[0]), bake_material::EvalFloat(words[1]),
                bake_material::EvalFloat(words[2]));
}

} // namespace

} // namespace rocks::bake_hlod_surface_reader

namespace rocks::bake_material {

BakeHlodSurfaceReader::BakeHlodSurfaceReader(const BakeHlodProgram& program,
                                             const BakeMaterialEvaluator& evaluator) noexcept
    : program_(program), baseColor_(evaluator.Slot(program.roots.baseColor)),
      emissive_(evaluator.Slot(program.roots.emissive)),
      metallic_(evaluator.Slot(program.roots.metallic)),
      specular_(evaluator.Slot(program.roots.specular)),
      roughness_(evaluator.Slot(program.roots.roughness)),
      ambientOcclusion_(evaluator.Slot(program.roots.ambientOcclusion)),
      opacityMask_(evaluator.Slot(program.roots.opacityMask)),
      shadingModel_(evaluator.Slot(program.roots.shadingModel)),
      normal_(evaluator.Slot(program.roots.normal)) {
}

bool BakeHlodSurfaceReader::IsUnlit(uint32 lane) const noexcept {
    return shadingModel_.words == nullptr
               ? program_.isUnlit
               : shadingModel_.Lane(lane)[0] == static_cast<uint32>(ShadingModel::Unlit);
}

void BakeHlodSurfaceReader::ReadNormal(uint32 lane, bool isFront,
                                       BakeHlodSurface& out) const noexcept {
    const Vec3 flat(0.0f, 0.0f, 1.0f);
    // 뒤집는지는 공간이 아니라 머티리얼의 tangentSpaceNormal이 정한다(생성 원문
    // EvaluateMaterialNormal).
    const bool isFlipped = program_.options.signedNormal && program_.isTwoSided && !isFront;
    const Vec3d value(bake_hlod_surface_reader::Vector(normal_, lane, flat));
    const Vec3d unit = value.NormalizedOr(Vec3d::Zero());
    const double length = Dot(unit, unit);
    out.normal = flat;
    out.normalSpace = BakeHlodNormalSpace::Tangent;
    // NaN이나 길이 0은 접선 공간 (0, 0, 1)이다.
    if (length > 0.0) {
        out.normal = Vec3(isFlipped ? -unit : unit);
        out.normalSpace = program_.roots.normalSpace;
    }
}

BakeHlodSurface BakeHlodSurfaceReader::Read(uint32 lane, bool isFront) const noexcept {
    namespace reader = bake_hlod_surface_reader;
    BakeHlodSurface out;
    out.isUnlit = IsUnlit(lane);
    if (out.isUnlit) {
        out.specular = 0.0f;
    } else {
        const Vec3 color = reader::Vector(baseColor_, lane, out.baseColor);
        out.baseColor = Vec3(EvalSaturate(color.x), EvalSaturate(color.y), EvalSaturate(color.z));
        out.specular = reader::Saturated(specular_, lane, out.specular);
    }

    out.metallic = reader::Saturated(metallic_, lane, out.metallic);
    out.roughness = reader::Saturated(roughness_, lane, out.roughness);
    out.ambientOcclusion = reader::Saturated(ambientOcclusion_, lane, out.ambientOcclusion);
    const Vec3 emissive = reader::Vector(emissive_, lane, out.emissive);
    out.emissive =
        Vec3(EvalMax(emissive.x, 0.0f), EvalMax(emissive.y, 0.0f), EvalMax(emissive.z, 0.0f));
    if (opacityMask_.words != nullptr &&
        EvalFloat(opacityMask_.Lane(lane)[0]) < program_.opacityClip) {
        out.opacityMask = 0.0f;
    }

    ReadNormal(lane, isFront, out);
    return out;
}

} // namespace rocks::bake_material
