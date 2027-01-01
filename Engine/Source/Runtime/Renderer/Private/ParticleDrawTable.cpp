#include <Renderer/ParticleDrawTable.h>

#include "ParticleMeshRecords.h"
#include "ParticleRecordWriter.h"
#include "ParticleRibbonRecords.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/GpuScene.h>
#include <Renderer/ParticleRibbonTessellation.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainLod.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/ParticleMeshRecordLayout.h>
#include <Shared/ParticleRibbonRecordLayout.h>
#include <Shared/ParticleSpriteRecordLayout.h>

namespace rocks::render {

using namespace particle_records;

namespace {

// cutout 정점 하나(실수 둘)의 dword 수다.
constexpr uint32 ParticleCutoutVertexWords = 2;
// 그리기 하나가 낼 수 있는 항목 수의 상한이다(불투명 여섯 + custom depth).
constexpr usize ParticleItemsPerDraw = 8;
// 레코드의 머티리얼 기본값 표 번호와 셰이더 표가 같아야 한다.
static_assert(RenderSpriteAttributeCount == ParticleSpriteAttributeCount);
static_assert(static_cast<uint32>(RenderSpriteAttribute::PreviousPivot) ==
              ParticleSpriteAttributePreviousPivot);
static_assert(static_cast<uint32>(RenderSpriteAttribute::DynamicParameter0) ==
              ParticleSpriteAttributeDynamicParameter);
static_assert(MeshDrawFlagParticleIdentity == MESH_DRAW_FLAG_PARTICLE_IDENTITY);
static_assert(RenderParticleNoAttribute == ParticleNoAttributeOffset);
static_assert(RenderParticleHalfAttribute == ParticleHalfAttributeBit);
static_assert(static_cast<uint32>(RenderSpriteFacing::FaceCameraDistanceBlend) ==
              ParticleSpriteFacingCameraDistanceBlend);
static_assert(static_cast<uint32>(RenderSpriteAlignment::CustomAlignment) ==
              ParticleSpriteAlignmentCustom);
static_assert(static_cast<uint32>(RenderSpriteNormals::Cylindrical) ==
              ParticleSpriteNormalsCylindrical);

// 묶음 하나의 레코드 크기(uint4 수)와 표 크기(dword 수)다.
uint32 RecordElements(const RenderParticleBatch& batch) noexcept {
    switch (batch.shape) {
    case RenderParticleShape::Sprite:
        return ParticleSpriteRecordUint4Count;
    case RenderParticleShape::Ribbon:
        return ParticleRibbonRecordUint4Count;
    case RenderParticleShape::Mesh:
        return ParticleMeshRecordUint4Count;
    }

    return 0;
}

usize TableWords(const RenderParticleBatch& batch) noexcept {
    if (batch.shape == RenderParticleShape::Ribbon) {
        return RibbonTableWords(*batch.ribbon);
    }

    return batch.shape == RenderParticleShape::Sprite && batch.sprite.cutoutVertexCount != 0
               ? batch.sprite.cutoutVertices.Size() * ParticleCutoutVertexWords
               : 0;
}

const char* SpriteSettingsViolation(const RenderSpriteSettings& sprite) noexcept {
    if (sprite.alignment > RenderSpriteAlignment::CustomAlignment ||
        sprite.facing > RenderSpriteFacing::FaceCameraDistanceBlend ||
        sprite.normals > RenderSpriteNormals::Cylindrical) {
        return "a sprite mode is unknown";
    }

    if (!sprite.worldOrigin.IsFinite() || !sprite.normalsCenter.IsFinite() ||
        !sprite.normalsAxis.IsFinite() || !math::IsFinite(sprite.minFacingBlendDistance) ||
        !math::IsFinite(sprite.maxFacingBlendDistance) || !math::IsFinite(sprite.macroUvRadius)) {
        return "a sprite setting is not finite";
    }

    if (!(sprite.subImageSize.x >= 1.0f) || !(sprite.subImageSize.y >= 1.0f) ||
        !math::IsFinite(sprite.subImageSize.x) || !math::IsFinite(sprite.subImageSize.y)) {
        return "the sub image size is less than one";
    }

    if (sprite.cutoutVertexCount == 0) {
        return nullptr;
    }

    const usize frames =
        static_cast<usize>(sprite.subImageSize.x) * static_cast<usize>(sprite.subImageSize.y);
    if ((sprite.cutoutVertexCount != 4 && sprite.cutoutVertexCount != 8) ||
        sprite.cutoutVertices.Size() != sprite.cutoutVertexCount * frames) {
        return "the cutout vertex count is not 4 or 8 for every sub image";
    }

    return nullptr;
}

// 입자 순서를 따지는 투명인가다(53.13절 5.3). Additive와 Modulate sprite는 순서가 색을 바꾸지 않아
// 정렬하지 않는다. 다른 모양은 투명이면 모두 정렬한다(UE와 같다).
bool SortsTranslucent(RenderParticleShape shape,
                      const material::MaterialShaderTraitsFixed& traits) noexcept {
    return shape != RenderParticleShape::Sprite ||
           (traits.blendMode != BlendMode::Additive && traits.blendMode != BlendMode::Modulate);
}

} // namespace

ParticleSortView ShadowParticleSortView(const RenderView& view) noexcept {
    return ParticleSortView{view.cameraLocation, ViewForwardOf(view), false, view.lodDistanceFactor,
                            view.viewToClip};
}

ParticleDrawTable::ParticleDrawTable(Allocator& allocator) noexcept
    : draws_(allocator), words_(allocator), lists_(allocator), entries_(allocator),
      scratch_(allocator), materialOverrides_(allocator), substitutedReported_(allocator),
      orders_(allocator) {
}

void ParticleDrawTable::Clear() noexcept {
    particles_ = RenderParticleFrame{};
    draws_.Clear();
    words_.Clear();
    lists_.Clear();
    orders_.Clear();
    recordsOrders_ = wantsOrders_;
    materialOverrides_.Clear();
    meshes_ = nullptr;
    viewSerial_ = 0;
    floatStart_ = 0;
    floatCount_ = 0;
    halfStart_ = 0;
    halfCount_ = 0;
}

const char* ParticleDrawTable::BatchViolation(const RenderParticleBatch& batch,
                                              const RenderScene& scene,
                                              const RenderMaterialTable& materials) const noexcept {
    if (!scene.IsAlive(batch.object) ||
        scene.Kind(batch.object.slot.index) != RenderInstanceKind::Particles) {
        return "the object is not a live particle instance";
    }

    if (!batch.material.IsNull() && !materials.Contains(batch.material)) {
        return "the material id is not live";
    }

    if (static_cast<uint32>(batch.shape) >= ParticleShapeCount) {
        return "the particle shape is unknown";
    }

    if (!math::IsFinite(batch.deltaSeconds) || batch.deltaSeconds < 0.0f) {
        return "the simulation delta time is not a finite value of zero or more";
    }

    const char* const reason =
        batch.shape == RenderParticleShape::Ribbon ? RibbonViolation(batch)
        : batch.shape == RenderParticleShape::Mesh
            ? MeshViolation(batch, *meshes_, materials, particles_.materialOverrides.Size())
            : SpriteSettingsViolation(batch.sprite);
    if (reason != nullptr) {
        return reason;
    }

    if (!AttributesFit(batch, particles_.values.Size(), particles_.halfValues.Size())) {
        return "an attribute is outside the particle value arrays";
    }

    if (batch.cull.visibilityTagAttribute != RenderParticleNoAttribute &&
        !RangeFits(batch.firstInt, batch.intStride, batch.cull.visibilityTagAttribute, 1,
                   batch.count, particles_.intValues.Size())) {
        return "the visibility tag is outside the particle integer values";
    }

    if (batch.shape == RenderParticleShape::Mesh &&
        batch.mesh->meshIndexAttribute != RenderParticleNoAttribute &&
        !RangeFits(batch.firstInt, batch.intStride, batch.mesh->meshIndexAttribute, 1, batch.count,
                   particles_.intValues.Size())) {
        return "the mesh index is outside the particle integer values";
    }

    if (static_cast<uint64>(batch.firstOverride) + batch.overrideCount >
        particles_.materialOverrides.Size()) {
        return "the material override range is outside the override array";
    }

    return nullptr;
}

bool ParticleDrawTable::AttributesFit(const RenderParticleBatch& batch, usize floatCount,
                                      usize halfCount) noexcept {
    if (batch.shape == RenderParticleShape::Ribbon) {
        return RibbonAttributesFit(batch, floatCount, halfCount);
    }

    if (batch.shape == RenderParticleShape::Mesh) {
        return MeshAttributesFit(batch, floatCount, halfCount);
    }

    for (uint32 index = 0; index < RenderSpriteAttributeCount; ++index) {
        const uint32 components =
            RenderSpriteAttributeComponents(static_cast<RenderSpriteAttribute>(index));
        if (!AttributeFits(batch, batch.attributes.offsets[index], components, floatCount,
                           halfCount)) {
            return false;
        }
    }

    return AttributeFits(batch, batch.sort.customAttribute, 1, floatCount, halfCount);
}

void ParticleDrawTable::ReportViolation(usize batch, const char* reason) noexcept {
    ++contractViolations_;
    // 효과가 매 프레임 같은 묶음을 보내므로 첫 위반만 알린다.
    if (contractViolations_ == 1) {
        Log::Error(LogRenderer,
                   "Render particle batch {Batch} is not drawn: {Reason} (reported once)",
                   static_cast<uint64>(batch), reason);
    }
}

bool ParticleDrawTable::ValuesUploaded(const RenderParticleBatch& batch) const noexcept {
    return AttributesFit(batch, floatCount_, halfCount_);
}

RenderMaterialId ParticleDrawTable::ChooseMaterial(usize batch, RenderMaterialId own,
                                                   const RenderMaterialTable& materials) noexcept {
    const RenderMaterial* material = own.IsNull() ? nullptr : materials.Find(own);
    // 표면도 볼륨도 아닌 머티리얼은 입자가 그릴 수 없다(메시 section과 같은 규칙 — 30.5절).
    const bool volume = material != nullptr && material->traits.domain == MaterialDomain::Volume;
    if (material != nullptr && !volume && material->traits.domain != MaterialDomain::Surface) {
        ReportViolation(batch, "the material is not in the surface or volume domain");
        return {};
    }

    const SectionMaterialChoice choice =
        ChooseSectionMaterial(material, materials.FindEngineDefault(), materials.HasContext());
    if (choice == SectionMaterialChoice::Own) {
        return own;
    }

    // 볼륨 머티리얼은 엔진 기본 머티리얼(표면)로 바꾸지 않는다(53.13d절).
    if (choice != SectionMaterialChoice::EngineDefault || volume) {
        return {};
    }

    const RenderMaterialReason reason =
        material != nullptr ? material->reason : RenderMaterialReason::NoMaterial;
    bool reported =
        reason == RenderMaterialReason::Compiling || reason == RenderMaterialReason::CompileFailed;
    for (const RenderMaterialId entry : substitutedReported_) {
        reported = reported || entry == own;
    }

    if (!reported && substitutedReported_.TryPushBack(own)) {
        Log::Warning(LogRenderer,
                     "Render particle batch {Batch} is drawn with the engine default material: "
                     "{Reason} (material {Material}:{MaterialGeneration}, reported once)",
                     static_cast<uint64>(batch), RenderMaterialReasonName(reason), own.slot.index,
                     own.slot.generation);
    }

    return materials.EngineDefault();
}

// 묶음의 pass 항목이다(5.1절). 입자 정점은 카메라를 보고 돌아 위치 전용 셰이더로 그릴 수 없으므로
// 늘 머티리얼 pass다. items는 그리기마다 ParticleItemsPerDraw칸이 확보되어 있다.
void ParticleDrawTable::AppendItems(uint32 draw, const RenderMaterialTable& materials,
                                    const RenderScene& scene, Array<DrawItemKey>& items) noexcept {
    const ParticleDraw& particle = draws_[draw];
    const RenderMaterial& material = *materials.Find(particle.material);
    const material::MaterialShaderTraitsFixed& traits = material.traits;
    const bool drawBackFaces =
        material.state.twoSided || (particle.shape == RenderParticleShape::Ribbon &&
                                    particle.batch->ribbon->settings.drawBackFaces);
    const graphics::CullMode cull = drawBackFaces ? graphics::CullMode::None
                                    : scene.NegativeDeterminant(particle.sceneRow)
                                        ? graphics::CullMode::Front
                                        : graphics::CullMode::Back;
    const auto add = [&](MeshPass pass) noexcept {
        (void)items.TryPushBack(DrawItemKey{pass, {}, cull, particle.material, draw});
    };
    // 볼륨 머티리얼은 볼륨 안개에만 더한다(53.13d절 FU13d).
    if (VolumetricFogVoxelizePassNeeded(traits)) {
        (void)items.TryPushBack(DrawItemKey{MeshPass::VolumetricFogVoxelize,
                                            {},
                                            graphics::CullMode::None,
                                            particle.material,
                                            draw});
        return;
    }

    const bool hitProxy = particle.batch->hitProxy;
    if (scene.CustomDepth(particle.sceneRow).enabled && CustomDepthPassNeeded(traits)) {
        add(MeshPass::CustomDepth);
    }

    add(MeshPass::Wireframe);
    if (TranslucentPassNeeded(traits)) {
        IndexList& list = lists_[particle.list];
        list.sortsTranslucent = list.sortsTranslucent || SortsTranslucent(particle.shape, traits);
        add(MeshPass::Translucent);
        if (DistortionPassNeeded(traits)) {
            add(MeshPass::Distortion);
        }

        if (TranslucentVelocityPassNeeded(traits)) {
            add(MeshPass::TranslucentVelocity);
        }

        if (RadiaFrontLayerPassNeeded(traits)) {
            add(MeshPass::RadiaFrontLayer);
        }

        if (hitProxy) {
            add(MeshPass::HitProxyTranslucent);
        }

        return;
    }

    if (hitProxy) {
        add(MeshPass::HitProxy);
    }

    if (SkyPassNeeded(traits)) {
        add(MeshPass::Sky);
        return;
    }

    if (particle.castShadow) {
        add(MeshPass::ShadowMaterial);
    }

    if (SingleLayerWaterPassNeeded(traits)) {
        add(MeshPass::SingleLayerWater);
        return;
    }

    add(MeshPass::MaterialDepth);
    add(MeshPass::BasePass);
    if (particle.batch->velocity) {
        add(MotionVectorOffsetPassNeeded(traits) ? MeshPass::MotionVectorOffset
                                                 : MeshPass::MaterialVelocity);
    }
}

void ParticleDrawTable::WriteRecord(const RenderParticleBatch& batch, const RenderScene& scene,
                                    uint32 recordElement, uint32 tableStart) noexcept {
    if (batch.shape == RenderParticleShape::Mesh) {
        WriteMeshRecord(batch, ValueStarts{floatStart_, halfStart_},
                        scene.LocalToWorld(batch.object.slot.index),
                        words_.Data() + static_cast<usize>(recordElement) * WordsPerElement);
        return;
    }

    if (batch.shape == RenderParticleShape::Ribbon) {
        WriteRibbon(batch, ValueStarts{floatStart_, halfStart_}, words_.Data(), recordElement,
                    tableStart);
        return;
    }

    WriteSpriteRecord(batch, recordElement, tableStart);
    if (batch.sprite.cutoutVertexCount == 0) {
        return;
    }

    uint32 at = tableStart;
    for (const Vec2& vertex : batch.sprite.cutoutVertices) {
        words_[at++] = FloatWord(vertex.x);
        words_[at++] = FloatWord(vertex.y);
    }
}

void ParticleDrawTable::WriteSpriteRecord(const RenderParticleBatch& batch, uint32 recordElement,
                                          uint32 cutoutStart) noexcept {
    uint32* const record = words_.Data() + static_cast<usize>(recordElement) * WordsPerElement;
    const RenderSpriteSettings& sprite = batch.sprite;
    WriteValueRange(record + ParticleSpriteRecordValuesUint4 * WordsPerElement, batch,
                    ValueStarts{floatStart_, halfStart_});

    const uint32 flags = (sprite.localSpace ? ParticleSpriteFlagLocalSpace : 0u) |
                         (sprite.accurateMotion ? ParticleSpriteFlagAccurateMotion : 0u) |
                         (sprite.subImageBlend ? ParticleSpriteFlagSubImageBlend : 0u) |
                         (sprite.pixelCoverage ? ParticleSpriteFlagPixelCoverage : 0u) |
                         (sprite.removeHmdRoll ? ParticleSpriteFlagRemoveHmdRoll : 0u) |
                         (static_cast<uint32>(sprite.alignment) << ParticleSpriteAlignmentShift) |
                         (static_cast<uint32>(sprite.facing) << ParticleSpriteFacingShift) |
                         (static_cast<uint32>(sprite.normals) << ParticleSpriteNormalsShift) |
                         (sprite.cutoutVertexCount << ParticleSpriteCutoutShift);
    uint32* const header = record + ParticleSpriteRecordHeaderUint4 * WordsPerElement;
    header[0] = flags;
    header[1] = sprite.dynamicParameterMask;
    header[2] = cutoutStart;
    // GPU Scene 행은 SetGpuRows가 적는다.
    header[3] = 0;

    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(sprite.worldOrigin, high, low);
    WriteFloat4(record, ParticleSpriteRecordOriginHighUint4, high.x, high.y, high.z,
                batch.deltaSeconds);
    WriteFloat4(record, ParticleSpriteRecordOriginLowUint4, low.x, low.y, low.z,
                sprite.macroUvRadius);
    WriteFloat4(record, ParticleSpriteRecordSubImageUint4, sprite.subImageSize.x,
                sprite.subImageSize.y, 1.0f / sprite.subImageSize.x, 1.0f / sprite.subImageSize.y);

    // 거리 혼합 계수와 회전 배율이다(UE NiagaraRendererSprites.cpp:831–848).
    const float minimumSquared = math::Square(sprite.minFacingBlendDistance);
    const float inverseRange =
        1.0f / math::Max(math::Square(sprite.maxFacingBlendDistance) - minimumSquared, 1.0f);
    const float rotationScale =
        sprite.alignment == RenderSpriteAlignment::VelocityAligned ? 0.0f : 1.0f;
    WriteFloat4(record, ParticleSpriteRecordFacingUint4, inverseRange,
                minimumSquared * inverseRange, rotationScale, 0.0f);
    const Vec4& blend = sprite.pixelCoverageColorBlend;
    WriteFloat4(record, ParticleSpriteRecordCoverageUint4, blend.x, blend.y, blend.z, blend.w);

    SplitDoubleFloat(sprite.normalsCenter, high, low);
    WriteFloat4(record, ParticleSpriteRecordNormalCenterHighUint4, high.x, high.y, high.z, 0.0f);
    WriteFloat4(record, ParticleSpriteRecordNormalCenterLowUint4, low.x, low.y, low.z, 0.0f);
    const Vec3& axis = sprite.normalsAxis;
    WriteFloat4(record, ParticleSpriteRecordNormalAxisUint4, axis.x, axis.y, axis.z, 0.0f);

    uint32* const offsets = record + ParticleSpriteRecordOffsetsUint4 * WordsPerElement;
    for (uint32 index = 0; index < RenderSpriteAttributeCount; ++index) {
        offsets[index] = batch.attributes.offsets[index];
        const Vec4& value = batch.attributes.defaults[index];
        WriteFloat4(record, ParticleSpriteRecordDefaultsUint4 + index, value.x, value.y, value.z,
                    value.w);
    }
}

Result<void> ParticleDrawTable::AddList(uint32 batch, uint32 meshLod) noexcept {
    IndexList list;
    list.batch = &particles_.batches[batch];
    list.sceneRow = list.batch->object.slot.index;
    list.meshLod = meshLod;
    return lists_.TryPushBack(list);
}

Result<void> ParticleDrawTable::AddDraw(uint32 batch, ParticleDraw draw, RenderMaterialId own,
                                        uint32 firstOverride, uint32 overrideCount,
                                        RenderMaterialTable& materials) noexcept {
    draw.material = ChooseMaterial(batch, own, materials);
    if (draw.material.IsNull()) {
        return Result<void>::Success();
    }

    if (draw.material == own) {
        auto set = materialOverrides_.Add(
            own, particles_.materialOverrides.Slice(firstOverride, overrideCount), materials);
        if (!set) {
            return Result<void>::Failure(set.Error());
        }

        draw.materialSet = set.Value();
    }

    draw.batch = &particles_.batches[batch];
    draw.sceneRow = draw.batch->object.slot.index;
    draw.count = draw.batch->count;
    draw.shape = draw.batch->shape;
    draw.list = static_cast<uint32>(lists_.Size() - 1);
    return draws_.TryPushBack(draw);
}

Result<void> ParticleDrawTable::AddMeshDraws(uint32 batch, uint32 recordElement,
                                             RenderMaterialTable& materials) noexcept {
    const RenderParticleBatch& source = particles_.batches[batch];
    const RenderMeshParticleBatch& mesh = *source.mesh;
    const bool perParticle = mesh.lodMode == RenderMeshParticleLodMode::PerParticle;
    for (uint32 index = 0; index < mesh.lods.Size(); ++index) {
        if (perParticle || index == 0) {
            if (auto added = AddList(batch, perParticle ? index : ParticleAnyMeshLod); !added) {
                return added;
            }
        }

        for (const RenderMeshParticleSection& section : mesh.lods[index].sections) {
            ParticleDraw draw;
            draw.recordElement = recordElement;
            draw.mesh = mesh.lods[index].mesh;
            draw.meshSection = section.section;
            draw.meshLod = index;
            draw.castShadow = source.castShadow && section.castShadow;
            if (auto added = AddDraw(batch, draw, section.material, section.firstOverride,
                                     section.overrideCount, materials);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ParticleDrawTable::AddDraws(uint32 batch, uint32 recordElement,
                                         RenderMaterialTable& materials) noexcept {
    const RenderParticleBatch& source = particles_.batches[batch];
    if (source.shape == RenderParticleShape::Mesh) {
        return AddMeshDraws(batch, recordElement, materials);
    }

    if (auto added = AddList(batch, ParticleAnyMeshLod); !added) {
        return added;
    }

    ParticleDraw draw;
    draw.recordElement = recordElement;
    draw.slicePairs = source.shape == RenderParticleShape::Ribbon
                          ? static_cast<uint32>(source.ribbon->slicePairs.Size())
                          : 0;
    draw.vertexCount = source.sprite.cutoutVertexCount == 8 ? 8u : 4u;
    draw.castShadow = source.castShadow;
    return AddDraw(batch, draw, source.material, source.firstOverride, source.overrideCount,
                   materials);
}

Result<void> ParticleDrawTable::Build(const RenderParticleFrame& particles,
                                      const ParticleDrawSettings& settings, uint32 maxElements,
                                      const RenderMeshTable& meshes, RenderMaterialTable& materials,
                                      RenderScene& scene, uint64 frame) noexcept {
    Clear();
    if (particles.batches.IsEmpty()) {
        return scene.SetParticleDraws({}, frame);
    }

    particles_ = particles;
    settings_ = settings;
    meshes_ = &meshes;
    frame_ = frame;
    maxWords_ = static_cast<uint64>(maxElements) * WordsPerElement;

    // 검사를 통과한 묶음의 레코드와 표(cutout 정점·ribbon 표) 크기를 먼저 정한다.
    Array<uint32> accepted(words_.GetAllocator());
    usize recordWords = 0;
    usize tableWords = 0;
    for (usize index = 0; index < particles.batches.Size(); ++index) {
        const RenderParticleBatch& batch = particles.batches[index];
        if (batch.count == 0) {
            continue;
        }

        if (const char* reason = BatchViolation(batch, scene, materials); reason != nullptr) {
            ReportViolation(index, reason);
            continue;
        }

        // 레코드와 표가 장치 상한에 들어가지 않는 묶음만 버린다. 큰 ribbon 하나가 다른 묶음을
        // 지우지 않는다.
        const usize batchRecord = static_cast<usize>(RecordElements(batch)) * WordsPerElement;
        const usize batchTable = TableWords(batch);
        if (recordWords + tableWords + batchRecord + batchTable > maxWords_) {
            ++droppedBatches_;
            if (!capReported_) {
                capReported_ = true;
                Log::Warning(LogRenderer,
                             "Render particle batch records and tables are over the device buffer "
                             "limit of {Limit} dwords; the batches that do not fit are not drawn "
                             "(reported once)",
                             maxWords_);
            }

            continue;
        }

        if (auto pushed = accepted.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }

        recordWords += batchRecord;
        tableWords += batchTable;
    }

    const uint64 fixedWords = recordWords + tableWords;
    // 값은 CVar 상한과 장치 상한 안에서 앞부분만 올린다. 그 밖을 읽는 묶음은 버린다.
    const uint64 room = maxWords_ - fixedWords;
    const uint64 valueRoom = math::Min(room, static_cast<uint64>(settings.maxValues));
    floatCount_ =
        static_cast<uint32>(math::Min(valueRoom, static_cast<uint64>(particles.values.Size())));
    halfCount_ = static_cast<uint32>(math::Min((valueRoom - floatCount_) * 2u,
                                               static_cast<uint64>(particles.halfValues.Size())));
    floatStart_ = static_cast<uint32>(recordWords);
    halfStart_ = floatStart_ + floatCount_;
    const uint32 tableStart = halfStart_ + (halfCount_ + 1u) / 2u;
    if (auto resized = words_.TryResize(static_cast<usize>(tableStart) + tableWords); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < floatCount_; ++index) {
        words_[floatStart_ + index] = FloatWord(particles.values[index]);
    }

    for (uint32 index = 0; index < halfCount_; index += 2) {
        const uint32 second = index + 1 < halfCount_ ? particles.halfValues[index + 1] : 0u;
        words_[halfStart_ + index / 2] = particles.halfValues[index] | (second << 16);
    }

    uint32 recordAt = 0;
    uint32 tableAt = tableStart;
    for (const uint32 index : accepted) {
        const RenderParticleBatch& batch = particles.batches[index];
        if (!ValuesUploaded(batch)) {
            ++droppedBatches_;
            if (!capReported_) {
                capReported_ = true;
                Log::Warning(LogRenderer,
                             "Render particle values are over the limit of {Limit} "
                             "(render.particles.max_values or the device buffer size); batches "
                             "above it are not drawn (reported once)",
                             valueRoom);
            }

            continue;
        }

        const usize firstDraw = draws_.Size();
        if (auto added = AddDraws(index, recordAt, materials); !added) {
            return added;
        }

        if (draws_.Size() == firstDraw) {
            continue;
        }

        WriteRecord(batch, scene, recordAt, tableAt);
        recordAt += RecordElements(batch);
        tableAt += static_cast<uint32>(TableWords(batch));
    }

    // 물체마다 묶음을 (순서 힌트, 묶음 번호) 순으로 모아 장면 행에 싣는다.
    Array<uint32> order(words_.GetAllocator());
    Array<DrawItemKey> items(words_.GetAllocator());
    Array<RenderScene::ParticleRowDraws> rows(words_.GetAllocator());
    if (auto reserved = order.TryReserve(draws_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = items.TryReserve(draws_.Size() * ParticleItemsPerDraw); !reserved) {
        return reserved;
    }

    if (auto reserved = rows.TryReserve(draws_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 draw = 0; draw < draws_.Size(); ++draw) {
        (void)order.TryPushBack(draw);
    }

    order.Sort([this](uint32 left, uint32 right) noexcept {
        const ParticleDraw& a = draws_[left];
        const ParticleDraw& b = draws_[right];
        if (a.sceneRow != b.sceneRow) {
            return a.sceneRow < b.sceneRow;
        }

        return a.batch->sortOrderHint != b.batch->sortOrderHint
                   ? a.batch->sortOrderHint < b.batch->sortOrderHint
                   : left < right;
    });

    usize firstItem = 0;
    for (usize at = 0; at < order.Size(); ++at) {
        const ParticleDraw& draw = draws_[order[at]];
        if (rows.IsEmpty() || rows.Last().row != draw.sceneRow) {
            firstItem = items.Size();
            RenderScene::ParticleRowDraws row;
            row.row = draw.sceneRow;
            (void)rows.TryPushBack(row);
        }

        AppendItems(order[at], materials, scene, items);
        RenderScene::ParticleRowDraws& row = rows.Last();
        row.items = items.View().Slice(firstItem, items.Size() - firstItem);
        const RenderMaterial& material = *materials.Find(draw.material);
        row.worldOffsetActive =
            row.worldOffsetActive ||
            (material.traits.usesWpo &&
             (scene.EvaluatesWorldOffset(draw.sceneRow) || material.traits.alwaysEvaluatesWpo));
        row.worldOffsetExtent = math::Max(row.worldOffsetExtent, material.maxWorldPositionOffset);
    }

    return scene.SetParticleDraws(rows.View(), frame);
}

void ParticleDrawTable::SetGpuRows(const GpuScene& gpuScene) noexcept {
    for (const ParticleDraw& draw : draws_) {
        const usize header =
            (static_cast<usize>(draw.recordElement) + ParticleSpriteRecordHeaderUint4) *
            WordsPerElement;
        const uint32 gpuRow = gpuScene.GpuRowOf(draw.sceneRow);
        // 대기 중인 행은 묶음 함수가 그리지 않는다.
        words_[header + 3] = gpuRow == NoGpuSceneRow ? 0u : gpuRow;
    }
}

void ParticleDrawTable::BeginView(const ParticleSortView& view) noexcept {
    // 같은 view면 만든 색인을 다시 쓴다(그림자 view 여럿이 한 카메라로 거리를 잰다). 차례를
    // 기록할 때는 카메라가 같아도 화면마다 새로 만들어 적는다.
    const bool sameScreen = !recordsOrders_ || view_.view == view.view;
    if (viewSerial_ != 0 && sameScreen && view_.sort == view.sort && view_.origin == view.origin &&
        view_.forward == view.forward && view_.lodDistanceFactor == view.lodDistanceFactor &&
        view_.viewToClip == view.viewToClip) {
        return;
    }

    view_ = view;
    ++viewSerial_;
}

float ParticleDrawTable::ReadComponent(const RenderParticleBatch& batch, uint32 offset,
                                       uint32 component, uint32 particle,
                                       float fallback) const noexcept {
    if (offset == RenderParticleNoAttribute) {
        return fallback;
    }

    const uint32 element = (offset & ~RenderParticleHalfAttribute) + component;
    if ((offset & RenderParticleHalfAttribute) != 0) {
        const usize at = static_cast<usize>(batch.firstHalf) +
                         static_cast<usize>(element) * batch.halfStride + particle;
        return platform::PlatformMath::HalfToFloat(particles_.halfValues[at]);
    }

    return particles_.values[static_cast<usize>(batch.firstValue) +
                             static_cast<usize>(element) * batch.floatStride + particle];
}

Vec4 ParticleDrawTable::ReadValue(const RenderParticleBatch& batch, uint32 offset,
                                  uint32 components, uint32 particle,
                                  const Vec4& fallback) const noexcept {
    Vec4 value = fallback;
    float* const fields[] = {&value.x, &value.y, &value.z, &value.w};
    for (uint32 component = 0; component < components; ++component) {
        *fields[component] = ReadComponent(batch, offset, component, particle, *fields[component]);
    }

    return value;
}

bool ParticleDrawTable::HasTag(const RenderParticleBatch& batch, uint32 offset, int32 value,
                               uint32 particle) const noexcept {
    return offset == RenderParticleNoAttribute ||
           particles_.intValues[static_cast<usize>(batch.firstInt) +
                                static_cast<usize>(offset) * batch.intStride + particle] == value;
}

uint32 ParticleDrawTable::ObjectMeshLod(const RenderMeshParticleBatch& mesh, uint32 sceneRow,
                                        const RenderScene& scene) const noexcept {
    if (mesh.lodMode == RenderMeshParticleLodMode::Fixed) {
        return 0;
    }

    ParticleMeshSphere sphere;
    if (mesh.lodMode == RenderMeshParticleLodMode::ObjectBounds) {
        const BoxSphereBounds<double>& bounds = scene.WorldBounds(sceneRow);
        sphere = ParticleMeshSphere{bounds.origin, bounds.sphereRadius};
    } else {
        sphere = ParticleMeshObjectSphere(mesh.settings, meshes_->Find(mesh.lods[0].mesh)->bounds,
                                          scene.LocalToWorld(sceneRow));
    }

    return SelectParticleMeshLod(
        mesh.lods, view_.lodDistanceFactor * static_cast<double>(mesh.lodDistanceFactor),
        ComputeBoundsScreenRadiusSquared(sphere.center, sphere.radius, view_.origin,
                                         view_.viewToClip));
}

ParticleMeshSphere ParticleDrawTable::MeshSphere(const RenderParticleBatch& batch, uint32 particle,
                                                 const Mat4d& localToWorld, const Vec3d& position,
                                                 const Vec3d& worldOffset) const noexcept {
    const RenderMeshParticleBatch& mesh = *batch.mesh;
    const auto read = [&](RenderMeshParticleAttribute attribute, uint32 components) noexcept {
        const uint32 index = static_cast<uint32>(attribute);
        return ReadValue(batch, mesh.attributes.offsets[index], components, particle,
                         mesh.attributes.defaults[index]);
    };
    const Vec4 rotation = read(RenderMeshParticleAttribute::Rotation, 4);
    const Vec4 scale = read(RenderMeshParticleAttribute::Scale, 3);
    return ParticleMeshParticleSphere(mesh.settings, meshes_->Find(mesh.lods[0].mesh)->bounds,
                                      localToWorld, position,
                                      Quat(rotation.x, rotation.y, rotation.z, rotation.w),
                                      Vec3(scale.x, scale.y, scale.z), worldOffset);
}

Result<ParticleIndexRange> ParticleDrawTable::Indices(uint32 draw,
                                                      const RenderScene& scene) noexcept {
    const ParticleDraw& particle = draws_[draw];
    IndexList& list = lists_[particle.list];
    // 묶음이 LOD 하나를 쓰면 고르지 않은 LOD는 그리지 않는다.
    if (particle.shape == RenderParticleShape::Mesh && list.meshLod == ParticleAnyMeshLod &&
        ObjectMeshLod(*list.batch->mesh, list.sceneRow, scene) != particle.meshLod) {
        return Result<ParticleIndexRange>::Success(ParticleIndexRange{});
    }

    if (list.view == viewSerial_ && viewSerial_ != 0) {
        return Result<ParticleIndexRange>::Success(list.range);
    }

    Result<ParticleIndexRange> range = particle.shape == RenderParticleShape::Ribbon
                                           ? RibbonSegments(list, scene)
                                           : ParticleIndices(list, scene);
    if (range) {
        list.view = viewSerial_;
        list.range = range.Value();
        if (recordsOrders_ && !view_.view.IsNull() &&
            particle.shape != RenderParticleShape::Ribbon) {
            RecordOrder(list);
        }
    }

    return range;
}

void ParticleDrawTable::RecordOrder(const IndexList& list) noexcept {
    ParticleOrder order;
    order.frame = frame_;
    order.view = view_.view;
    order.object = list.batch->object;
    order.meshLod = list.meshLod;
    order.sorted = list.sorted;
    order.range = list.range;
    for (const RenderParticleBatch& batch : particles_.batches) {
        if (&batch == list.batch) {
            break;
        }

        order.batch += batch.object == order.object ? 1u : 0u;
    }

    if (!orders_.TryPushBack(order)) {
        // 일부만 남기면 빠진 묶음을 그리지 않은 것으로 읽는다.
        orders_.Clear();
        recordsOrders_ = false;
        if (!orderFailureReported_) {
            orderFailureReported_ = true;
            Log::Error(LogRenderer, "The particle order of a frame could not be recorded because "
                                    "memory ran out (reported once)");
        }
    }
}

Span<const uint32> ParticleDrawTable::OrderIndices(const ParticleOrder& order) const noexcept {
    return order.IsIdentity() ? Span<const uint32>()
                              : words_.View().Slice(order.range.start, order.range.count);
}

bool ParticleDrawTable::HasListRoom(uint64 count) noexcept {
    if (words_.Size() + count <= maxWords_) {
        return true;
    }

    ++droppedBatches_;
    if (!capReported_) {
        capReported_ = true;
        Log::Warning(LogRenderer,
                     "Render particle index lists do not fit in the device buffer; the batches "
                     "are not drawn (reported once)");
    }

    return false;
}

Result<ParticleIndexRange> ParticleDrawTable::RibbonSegments(const IndexList& list,
                                                             const RenderScene& scene) noexcept {
    const RenderRibbonBatch& ribbon = *list.batch->ribbon;
    const uint32 segments = RibbonSegmentCount(ribbon);
    ParticleIndexRange range;
    if (segments == 0) {
        return Result<ParticleIndexRange>::Success(range);
    }

    const BoxSphereBounds<double>& bounds = scene.WorldBounds(list.sceneRow);
    const uint32 subSegments = RibbonTessellationFactor(
        ribbon.tessellation, settings_,
        DistanceToBounds(bounds.origin, bounds.boxExtent, view_.origin), view_.lodDistanceFactor);
    const uint64 instances = static_cast<uint64>(segments) * subSegments;
    if (instances >= ParticleIdentityIndices || !HasListRoom(static_cast<uint64>(segments) + 1u)) {
        return Result<ParticleIndexRange>::Success(range);
    }

    range.start = static_cast<uint32>(words_.Size());
    if (auto resized = words_.TryResize(words_.Size() + segments + 1u); !resized) {
        return Result<ParticleIndexRange>::Failure(resized.Error());
    }

    range.count = static_cast<uint32>(instances);
    // 리본마다의 순서는 투명일 때만 본다(UE와 같다).
    WriteRibbonSegments(ribbon, subSegments, view_.sort && list.sortsTranslucent, view_.origin,
                        words_.Data() + range.start);
    return Result<ParticleIndexRange>::Success(range);
}

Result<ParticleIndexRange> ParticleDrawTable::ParticleIndices(IndexList& list,
                                                              const RenderScene& scene) noexcept {
    const RenderParticleBatch& batch = *list.batch;
    const RenderMeshParticleBatch* const mesh =
        batch.shape == RenderParticleShape::Mesh ? batch.mesh : nullptr;
    ParticlePositions positions;
    if (mesh != nullptr) {
        const uint32 position = static_cast<uint32>(RenderMeshParticleAttribute::Position);
        positions = ParticlePositions{mesh->attributes.offsets[position],
                                      mesh->attributes.defaults[position],
                                      mesh->settings.localSpace, mesh->settings.worldOrigin};
    } else {
        const uint32 position = static_cast<uint32>(RenderSpriteAttribute::Position);
        positions = ParticlePositions{batch.attributes.offsets[position],
                                      batch.attributes.defaults[position], batch.sprite.localSpace,
                                      batch.sprite.worldOrigin};
    }

    const RenderParticleSortMode mode = batch.sort.mode;
    const bool customSort = mode == RenderParticleSortMode::CustomAscending ||
                            mode == RenderParticleSortMode::CustomDescending;
    // 읽을 속성이 없으면 정렬하지 않는다(UE — SortAttributeOffset이 INDEX_NONE).
    const bool sorted =
        view_.sort && mode != RenderParticleSortMode::None &&
        (list.sortsTranslucent || !batch.sort.onlyWhenTranslucent) &&
        (customSort ? batch.sort.customAttribute : positions.offset) != RenderParticleNoAttribute;
    list.sorted = sorted;
    const RenderParticleCull& cull = batch.cull;
    // 입자마다 고른 LOD가 이 목록의 LOD인 입자만 넣는다.
    const bool perParticleLod = mesh != nullptr && list.meshLod != ParticleAnyMeshLod;
    const uint32 meshIndexAttribute =
        mesh != nullptr ? mesh->meshIndexAttribute : RenderParticleNoAttribute;
    const bool culled = cull.visibilityTagAttribute != RenderParticleNoAttribute ||
                        cull.distanceCulling || perParticleLod ||
                        meshIndexAttribute != RenderParticleNoAttribute;
    ParticleIndexRange range{ParticleIdentityIndices, batch.count};
    if (!sorted && !culled) {
        return Result<ParticleIndexRange>::Success(range);
    }

    if (auto resized = entries_.TryResize(batch.count); !resized) {
        return Result<ParticleIndexRange>::Failure(resized.Error());
    }

    // 입자 위치를 카메라 기준 world 벡터로 바꿔 잰다(UE는 view를 local 공간으로 옮긴다 — 균일
    // scale에서 순서가 같다).
    const Mat4d& localToWorld = scene.LocalToWorld(list.sceneRow);
    const Vec3d meshOffset =
        mesh != nullptr ? ParticleMeshWorldOffset(mesh->settings, localToWorld) : Vec3d();
    const double minDistanceSquared = math::Square(static_cast<double>(cull.minDistance));
    const double maxDistanceSquared = math::Square(static_cast<double>(cull.maxDistance));
    uint32 kept = 0;
    for (uint32 index = 0; index < batch.count; ++index) {
        if (!HasTag(batch, cull.visibilityTagAttribute, cull.visibilityTag, index) ||
            (mesh != nullptr && !HasTag(batch, meshIndexAttribute, mesh->meshIndex, index))) {
            continue;
        }

        const Vec4 read = ReadValue(batch, positions.offset, 3, index, positions.fallback);
        const Vec3d local(static_cast<double>(read.x), static_cast<double>(read.y),
                          static_cast<double>(read.z));
        const Vec3d world = positions.localSpace ? localToWorld.TransformPoint(local)
                                                 : positions.worldOrigin + local;
        const Vec3d toParticle = world - view_.origin;
        // mesh는 입자 위치가 아니라 메시 구의 중심에서 잰다(UE CullParticle).
        Vec3d toCenter = toParticle;
        if (mesh != nullptr && (cull.distanceCulling || perParticleLod)) {
            const ParticleMeshSphere sphere =
                MeshSphere(batch, index, localToWorld, local, meshOffset);
            toCenter = sphere.center - view_.origin;
            if (perParticleLod &&
                SelectParticleMeshLod(
                    mesh->lods,
                    view_.lodDistanceFactor * static_cast<double>(mesh->lodDistanceFactor),
                    ComputeBoundsScreenRadiusSquared(sphere.center, sphere.radius, view_.origin,
                                                     view_.viewToClip)) != list.meshLod) {
                continue;
            }
        }

        if (cull.distanceCulling) {
            const double distanceSquared = Dot(toCenter, toCenter);
            if (!(distanceSquared >= minDistanceSquared && distanceSquared <= maxDistanceSquared)) {
                continue;
            }
        }

        uint32 key = 0;
        if (sorted && customSort) {
            key = MakeParticleSortKey(
                ReadComponent(batch, batch.sort.customAttribute, 0, index, 0.0f),
                mode == RenderParticleSortMode::CustomAscending);
        } else if (sorted) {
            const double order = mode == RenderParticleSortMode::ViewDepth
                                     ? Dot(toParticle, view_.forward)
                                     : Dot(toParticle, toParticle);
            key = MakeParticleSortKey(static_cast<float>(order), false);
        }

        entries_[kept++] = ParticleSortEntry{key, index};
    }

    range.count = kept;
    if (kept == 0) {
        return Result<ParticleIndexRange>::Success(range);
    }

    if (!HasListRoom(kept)) {
        range.count = 0;
        return Result<ParticleIndexRange>::Success(range);
    }

    if (sorted) {
        const int32 threshold = settings_.radixSortThreshold;
        const bool radix = threshold >= 0 && kept > static_cast<uint32>(threshold);
        if (radix) {
            if (auto resized = scratch_.TryResize(kept); !resized) {
                return Result<ParticleIndexRange>::Failure(resized.Error());
            }
        }

        SortParticles(Span<ParticleSortEntry>(entries_.Data(), kept),
                      Span<ParticleSortEntry>(scratch_.Data(), radix ? kept : 0), radix);
    }

    range.start = static_cast<uint32>(words_.Size());
    if (auto resized = words_.TryResize(words_.Size() + kept); !resized) {
        return Result<ParticleIndexRange>::Failure(resized.Error());
    }

    for (uint32 index = 0; index < kept; ++index) {
        words_[range.start + index] = entries_[index].index;
    }

    return Result<ParticleIndexRange>::Success(range);
}

Result<void> ParticleDrawTable::EndFrame() noexcept {
    particles_ = RenderParticleFrame{};
    materialOverrides_.ReleaseEntries();
    for (ParticleDraw& draw : draws_) {
        draw.batch = nullptr;
    }

    for (IndexList& list : lists_) {
        list.batch = nullptr;
    }

    meshes_ = nullptr;
    const usize padded = (words_.Size() + WordsPerElement - 1) / WordsPerElement * WordsPerElement;
    return words_.TryResize(padded);
}

} // namespace rocks::render
