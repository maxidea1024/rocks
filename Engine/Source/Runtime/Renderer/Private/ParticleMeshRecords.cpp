#include "ParticleMeshRecords.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/ParticleMeshLod.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderView.h>
#include <Shared/ParticleMeshRecordLayout.h>

namespace rocks::render::particle_records {

static_assert(RenderMeshParticleAttributeCount == ParticleMeshAttributeCount);
static_assert(static_cast<uint32>(RenderMeshParticleAttribute::SubImage) ==
              ParticleMeshAttributeSubImage);
static_assert(static_cast<uint32>(RenderMeshParticleAttribute::DynamicParameter0) ==
              ParticleMeshAttributeDynamicParameter);
static_assert(static_cast<uint32>(RenderMeshParticleAttribute::PreviousCameraOffset) ==
              ParticleMeshAttributePreviousCameraOffset);
static_assert(static_cast<uint32>(RenderMeshParticleFacing::CameraPlane) ==
              ParticleMeshFacingCameraPlane);

namespace {

// 이보다 짧은 회전·축은 방향이 없다.
constexpr float ParticleMeshMinimumLengthSquared = 1.0e-12f;

const char* MeshSettingsViolation(const RenderMeshParticleSettings& settings) noexcept {
    if (settings.facing > RenderMeshParticleFacing::CameraPlane ||
        settings.lockedAxisSpace > RenderMeshParticleAxisSpace::Local ||
        settings.meshOffsetSpace > RenderMeshParticleOffsetSpace::Local) {
        return "a mesh particle mode is unknown";
    }

    if (!settings.worldOrigin.IsFinite() || !settings.meshScale.IsFinite() ||
        !settings.meshRotation.IsFinite() || !settings.meshOffset.IsFinite() ||
        !settings.boundsScale.IsFinite() || !settings.lockedAxis.IsFinite()) {
        return "a mesh particle setting is not finite";
    }

    if (!(settings.subImageSize.x >= 1.0f) || !(settings.subImageSize.y >= 1.0f) ||
        !math::IsFinite(settings.subImageSize.x) || !math::IsFinite(settings.subImageSize.y)) {
        return "the sub image size is less than one";
    }

    if (settings.meshRotation.LengthSquared() < ParticleMeshMinimumLengthSquared) {
        return "the mesh rotation has no length";
    }

    return settings.lockAxis &&
                   settings.lockedAxis.LengthSquared() < ParticleMeshMinimumLengthSquared
               ? "the locked axis has no length"
               : nullptr;
}

const char* MeshSectionViolation(const RenderMeshParticleSection& section, const RenderMesh& mesh,
                                 const RenderMaterialTable& materials,
                                 usize materialOverrides) noexcept {
    if (section.section >= mesh.sections.Size()) {
        return "a mesh particle section is outside the mesh";
    }

    if (!section.material.IsNull() && !materials.Contains(section.material)) {
        return "the material id of a mesh particle section is not live";
    }

    return static_cast<uint64>(section.firstOverride) + section.overrideCount > materialOverrides
               ? "the material override range of a mesh particle section is outside the override "
                 "array"
               : nullptr;
}

} // namespace

const char* MeshViolation(const RenderParticleBatch& batch, const RenderMeshTable& meshes,
                          const RenderMaterialTable& materials, usize materialOverrides) noexcept {
    if (batch.mesh == nullptr) {
        return "the mesh particle data is missing";
    }

    // 머티리얼은 섹션마다 있다. 묶음에 넣은 값을 조용히 무시하지 않는다.
    if (!batch.material.IsNull() || batch.overrideCount != 0) {
        return "mesh particles take materials per section, not per batch";
    }

    if (batch.count > ~ParticleMeshNegativeBasisBit) {
        return "the mesh particle count is over the limit";
    }

    const RenderMeshParticleBatch& particles = *batch.mesh;
    if (const char* reason = MeshSettingsViolation(particles.settings); reason != nullptr) {
        return reason;
    }

    if (particles.lodMode > RenderMeshParticleLodMode::PerParticle) {
        return "the mesh particle LOD mode is unknown";
    }

    if (!math::IsFinite(particles.lodDistanceFactor) || !(particles.lodDistanceFactor > 0.0f)) {
        return "the mesh particle LOD distance factor is not a finite value above zero";
    }

    if (particles.lods.IsEmpty() || particles.lods.Size() > MaxRenderMeshParticleLods) {
        return "the mesh particle LOD count is out of range";
    }

    if (particles.lodMode == RenderMeshParticleLodMode::Fixed && particles.lods.Size() != 1) {
        return "fixed mesh particle LOD needs exactly one LOD";
    }

    for (usize index = 0; index < particles.lods.Size(); ++index) {
        const RenderMeshParticleLod& lod = particles.lods[index];
        const RenderMesh* const mesh = meshes.Find(lod.mesh);
        if (mesh == nullptr) {
            return "a mesh particle LOD uses a mesh that is not live";
        }

        if (mesh->boneCount != 0) {
            return "mesh particles only draw static meshes";
        }

        if (!math::IsFinite(lod.screenSize) || lod.screenSize < 0.0f ||
            (index != 0 && lod.screenSize > particles.lods[index - 1].screenSize)) {
            return "the mesh particle LOD screen sizes do not decrease";
        }

        for (const RenderMeshParticleSection& section : lod.sections) {
            if (const char* reason =
                    MeshSectionViolation(section, *mesh, materials, materialOverrides);
                reason != nullptr) {
                return reason;
            }
        }
    }

    return nullptr;
}

bool MeshAttributesFit(const RenderParticleBatch& batch, usize floatCount,
                       usize halfCount) noexcept {
    const RenderMeshParticleAttributes& attributes = batch.mesh->attributes;
    for (uint32 index = 0; index < RenderMeshParticleAttributeCount; ++index) {
        const uint32 components =
            RenderMeshParticleAttributeComponents(static_cast<RenderMeshParticleAttribute>(index));
        if (!AttributeFits(batch, attributes.offsets[index], components, floatCount, halfCount)) {
            return false;
        }
    }

    return AttributeFits(batch, batch.sort.customAttribute, 1, floatCount, halfCount);
}

void WriteMeshRecord(const RenderParticleBatch& batch, const ValueStarts& starts,
                     const Mat4d& localToWorld, uint32* record) noexcept {
    const RenderMeshParticleBatch& mesh = *batch.mesh;
    const RenderMeshParticleSettings& settings = mesh.settings;
    WriteValueRange(record + ParticleSpriteRecordValuesUint4 * WordsPerElement, batch, starts);

    const bool axisInWorld = settings.lockedAxisSpace == RenderMeshParticleAxisSpace::World ||
                             (settings.lockedAxisSpace == RenderMeshParticleAxisSpace::Simulation &&
                              !settings.localSpace);
    const bool offsetInWorld = settings.meshOffsetSpace != RenderMeshParticleOffsetSpace::Mesh;
    uint32* const header = record + ParticleSpriteRecordHeaderUint4 * WordsPerElement;
    header[0] = (settings.localSpace ? ParticleSpriteFlagLocalSpace : 0u) |
                (settings.accurateMotion ? ParticleSpriteFlagAccurateMotion : 0u) |
                (settings.subImageBlend ? ParticleSpriteFlagSubImageBlend : 0u) |
                (settings.lockAxis ? ParticleMeshFlagLockedAxis : 0u) |
                (axisInWorld ? ParticleMeshFlagLockedAxisInWorld : 0u) |
                (offsetInWorld ? ParticleMeshFlagOffsetInWorld : 0u) |
                (static_cast<uint32>(settings.facing) << ParticleMeshFacingShift);
    header[1] = settings.dynamicParameterMask;
    header[2] = 0;
    // GPU Scene 행은 ParticleDrawTable::SetGpuRows가 적는다.
    header[3] = 0;

    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(settings.worldOrigin, high, low);
    WriteFloat4(record, ParticleSpriteRecordOriginHighUint4, high.x, high.y, high.z,
                batch.deltaSeconds);
    WriteFloat4(record, ParticleSpriteRecordOriginLowUint4, low.x, low.y, low.z, 0.0f);
    WriteFloat4(record, ParticleMeshRecordSubImageUint4, settings.subImageSize.x,
                settings.subImageSize.y, 1.0f / settings.subImageSize.x,
                1.0f / settings.subImageSize.y);
    WriteFloat4(record, ParticleMeshRecordScaleUint4, settings.meshScale.x, settings.meshScale.y,
                settings.meshScale.z, 0.0f);

    const auto rotation = settings.meshRotation.TryNormalize();
    const Quat turned = rotation ? rotation.Value() : Quat::Identity();
    WriteFloat4(record, ParticleMeshRecordRotationUint4, turned.x, turned.y, turned.z, turned.w);
    const Vec3 offset =
        offsetInWorld ? Vec3(ParticleMeshWorldOffset(settings, localToWorld)) : settings.meshOffset;
    WriteFloat4(record, ParticleMeshRecordOffsetUint4, offset.x, offset.y, offset.z, 0.0f);
    const Vec3 axis = settings.lockedAxis.NormalizedOr(Vec3(0.0f, 0.0f, 1.0f));
    WriteFloat4(record, ParticleMeshRecordLockedAxisUint4, axis.x, axis.y, axis.z, 0.0f);

    uint32* const offsets = record + ParticleMeshRecordOffsetsUint4 * WordsPerElement;
    // 속성 수가 4의 배수가 아니므로 남는 칸을 비운다.
    for (uint32 index = ParticleMeshAttributeCount;
         index <
         (ParticleMeshRecordDefaultsUint4 - ParticleMeshRecordOffsetsUint4) * WordsPerElement;
         ++index) {
        offsets[index] = ParticleNoAttributeOffset;
    }

    for (uint32 index = 0; index < RenderMeshParticleAttributeCount; ++index) {
        offsets[index] = mesh.attributes.offsets[index];
        const Vec4& value = mesh.attributes.defaults[index];
        WriteFloat4(record, ParticleMeshRecordDefaultsUint4 + index, value.x, value.y, value.z,
                    value.w);
    }
}

} // namespace rocks::render::particle_records
