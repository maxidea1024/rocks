#include <Renderer/ParticleDrawTable.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/ParticleSpriteRecordLayout.h>

namespace rocks::render {

namespace {

constexpr uint32 ParticleWordsPerElement = 4;
constexpr uint32 ParticleRecordWords = ParticleSpriteRecordUint4Count * ParticleWordsPerElement;
// cutout 정점 하나(실수 둘)의 dword 수다.
constexpr uint32 ParticleCutoutVertexWords = 2;
// 묶음 하나가 낼 수 있는 항목 수의 상한이다(불투명 여섯 + custom depth).
constexpr usize ParticleItemsPerBatch = 8;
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

uint32 FloatWord(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 레코드의 uint4 한 칸을 쓴다.
void WriteFloat4(uint32* record, uint32 slot, float x, float y, float z, float w) noexcept {
    uint32* const out = record + slot * ParticleWordsPerElement;
    out[0] = FloatWord(x);
    out[1] = FloatWord(y);
    out[2] = FloatWord(z);
    out[3] = FloatWord(w);
}

// first부터 stride 간격 성분 components개를 count개 입자가 읽을 때 size 안에 있는가다.
bool ParticleRangeFits(uint32 first, uint32 stride, uint32 offset, uint32 components, uint32 count,
                       usize size) noexcept {
    const uint64 last = static_cast<uint64>(first) +
                        (static_cast<uint64>(offset) + components - 1u) * stride + count - 1u;
    return last < size;
}

// 속성 하나가 값 배열 안에 있는가다(없으면 참).
bool AttributeFits(const RenderParticleBatch& batch, uint32 offset, uint32 components,
                   usize floatCount, usize halfCount) noexcept {
    if (offset == RenderParticleNoAttribute) {
        return true;
    }

    const bool half = (offset & RenderParticleHalfAttribute) != 0;
    const uint32 element = offset & ~RenderParticleHalfAttribute;
    return half ? ParticleRangeFits(batch.firstHalf, batch.halfStride, element, components,
                                    batch.count, halfCount)
                : ParticleRangeFits(batch.firstValue, batch.floatStride, element, components,
                                    batch.count, floatCount);
}

// 묶음의 모든 속성이 값 배열 안에 있는가다.
bool AttributesFit(const RenderParticleBatch& batch, usize floatCount, usize halfCount) noexcept {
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

} // namespace

ParticleDrawTable::ParticleDrawTable(Allocator& allocator) noexcept
    : draws_(allocator), words_(allocator), viewIndices_(allocator), entries_(allocator),
      scratch_(allocator), materialOverrides_(allocator), substitutedReported_(allocator) {
}

void ParticleDrawTable::Clear() noexcept {
    particles_ = RenderParticleFrame{};
    draws_.Clear();
    words_.Clear();
    viewIndices_.Clear();
    materialOverrides_.Clear();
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

    if (batch.shape != RenderParticleShape::Sprite) {
        return "the particle shape is unknown";
    }

    if (!math::IsFinite(batch.deltaSeconds) || batch.deltaSeconds < 0.0f) {
        return "the simulation delta time is not a finite value of zero or more";
    }

    if (!AttributesFit(batch, particles_.values.Size(), particles_.halfValues.Size())) {
        return "an attribute is outside the particle value arrays";
    }

    if (batch.cull.visibilityTagAttribute != RenderParticleNoAttribute &&
        !ParticleRangeFits(batch.firstInt, batch.intStride, batch.cull.visibilityTagAttribute, 1,
                           batch.count, particles_.intValues.Size())) {
        return "the visibility tag is outside the particle integer values";
    }

    if (static_cast<uint64>(batch.firstOverride) + batch.overrideCount >
        particles_.materialOverrides.Size()) {
        return "the material override range is outside the override array";
    }

    return SpriteSettingsViolation(batch.sprite);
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
    // 표면이 아닌 머티리얼은 입자가 그릴 수 없다(메시 section과 같은 규칙 — 30.5절).
    const bool surface = material == nullptr || material->traits.domain == MaterialDomain::Surface;
    if (!surface) {
        ReportViolation(batch, "the material is not in the surface domain");
        return {};
    }

    const SectionMaterialChoice choice =
        ChooseSectionMaterial(material, materials.FindEngineDefault(), materials.HasContext());
    if (choice == SectionMaterialChoice::Own) {
        return own;
    }

    if (choice != SectionMaterialChoice::EngineDefault) {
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

// 묶음의 pass 항목이다(5.1절). sprite 정점은 카메라를 보고 돌아 위치 전용 셰이더로 그릴 수 없으므로
// 늘 머티리얼 pass다. items는 묶음마다 ParticleItemsPerBatch칸이 확보되어 있다.
void ParticleDrawTable::AppendItems(uint32 draw, const RenderMaterialTable& materials,
                                    const RenderScene& scene, Array<DrawItemKey>& items) noexcept {
    ParticleDraw& particle = draws_[draw];
    const RenderMaterial& material = *materials.Find(particle.material);
    const material::MaterialShaderTraitsFixed& traits = material.traits;
    const graphics::CullMode cull = material.state.twoSided ? graphics::CullMode::None
                                    : scene.NegativeDeterminant(particle.sceneRow)
                                        ? graphics::CullMode::Front
                                        : graphics::CullMode::Back;
    const auto add = [&](MeshPass pass) noexcept {
        (void)items.TryPushBack(DrawItemKey{pass, {}, cull, particle.material, draw});
    };
    const bool hitProxy = particle.batch->hitProxy;
    if (scene.CustomDepth(particle.sceneRow).enabled && CustomDepthPassNeeded(traits)) {
        add(MeshPass::CustomDepth);
    }

    add(MeshPass::Wireframe);
    if (TranslucentPassNeeded(traits)) {
        particle.translucent = true;
        add(MeshPass::Translucent);
        if (DistortionPassNeeded(traits)) {
            add(MeshPass::Distortion);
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
        add(MeshPass::MaterialVelocity);
    }
}

void ParticleDrawTable::WriteRecord(const RenderParticleBatch& batch, uint32 recordElement,
                                    uint32 cutoutStart) noexcept {
    uint32* const record =
        words_.Data() + static_cast<usize>(recordElement) * ParticleWordsPerElement;
    const RenderSpriteSettings& sprite = batch.sprite;
    uint32* const values = record + ParticleSpriteRecordValuesUint4 * ParticleWordsPerElement;
    values[0] = floatStart_ + batch.firstValue;
    values[1] = batch.floatStride;
    values[2] = halfStart_ * 2u + batch.firstHalf;
    values[3] = batch.halfStride;

    const uint32 flags = (sprite.localSpace ? ParticleSpriteFlagLocalSpace : 0u) |
                         (sprite.accurateMotion ? ParticleSpriteFlagAccurateMotion : 0u) |
                         (sprite.subImageBlend ? ParticleSpriteFlagSubImageBlend : 0u) |
                         (sprite.pixelCoverage ? ParticleSpriteFlagPixelCoverage : 0u) |
                         (sprite.removeHmdRoll ? ParticleSpriteFlagRemoveHmdRoll : 0u) |
                         (static_cast<uint32>(sprite.alignment) << ParticleSpriteAlignmentShift) |
                         (static_cast<uint32>(sprite.facing) << ParticleSpriteFacingShift) |
                         (static_cast<uint32>(sprite.normals) << ParticleSpriteNormalsShift) |
                         (sprite.cutoutVertexCount << ParticleSpriteCutoutShift);
    uint32* const header = record + ParticleSpriteRecordHeaderUint4 * ParticleWordsPerElement;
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

    uint32* const offsets = record + ParticleSpriteRecordOffsetsUint4 * ParticleWordsPerElement;
    for (uint32 index = 0; index < RenderSpriteAttributeCount; ++index) {
        offsets[index] = batch.attributes.offsets[index];
        const Vec4& value = batch.attributes.defaults[index];
        WriteFloat4(record, ParticleSpriteRecordDefaultsUint4 + index, value.x, value.y, value.z,
                    value.w);
    }
}

Result<void> ParticleDrawTable::Build(const RenderParticleFrame& particles,
                                      const ParticleDrawSettings& settings, uint32 maxElements,
                                      RenderMaterialTable& materials, RenderScene& scene,
                                      uint64 frame) noexcept {
    Clear();
    if (particles.batches.IsEmpty()) {
        return scene.SetParticleDraws({}, frame);
    }

    particles_ = particles;
    radixSortThreshold_ = settings.radixSortThreshold;
    maxWords_ = static_cast<uint64>(maxElements) * ParticleWordsPerElement;

    // 검사를 통과한 묶음의 레코드와 cutout 정점 크기를 먼저 정한다.
    Array<uint32> accepted(words_.GetAllocator());
    usize cutoutWords = 0;
    for (usize index = 0; index < particles.batches.Size(); ++index) {
        const RenderParticleBatch& batch = particles.batches[index];
        if (batch.count == 0) {
            continue;
        }

        if (const char* reason = BatchViolation(batch, scene, materials); reason != nullptr) {
            ReportViolation(index, reason);
            continue;
        }

        if (auto pushed = accepted.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }

        cutoutWords += batch.sprite.cutoutVertexCount != 0
                           ? batch.sprite.cutoutVertices.Size() * ParticleCutoutVertexWords
                           : 0;
    }

    const usize recordWords = accepted.Size() * ParticleRecordWords;
    const uint64 fixedWords = recordWords + cutoutWords;
    // 값은 CVar 상한과 장치 상한 안에서 앞부분만 올린다. 그 밖을 읽는 묶음은 버린다.
    const uint64 room = maxWords_ > fixedWords ? maxWords_ - fixedWords : 0;
    const uint64 valueRoom = math::Min(room, static_cast<uint64>(settings.maxValues));
    floatCount_ =
        static_cast<uint32>(math::Min(valueRoom, static_cast<uint64>(particles.values.Size())));
    halfCount_ = static_cast<uint32>(math::Min((valueRoom - floatCount_) * 2u,
                                               static_cast<uint64>(particles.halfValues.Size())));
    floatStart_ = static_cast<uint32>(recordWords);
    halfStart_ = floatStart_ + floatCount_;
    const uint32 cutoutStart = halfStart_ + (halfCount_ + 1u) / 2u;
    if (fixedWords > maxWords_) {
        droppedBatches_ += accepted.Size();
        accepted.Clear();
    }

    if (auto resized = words_.TryResize(static_cast<usize>(cutoutStart) + cutoutWords); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < floatCount_; ++index) {
        words_[floatStart_ + index] = FloatWord(particles.values[index]);
    }

    for (uint32 index = 0; index < halfCount_; index += 2) {
        const uint32 second = index + 1 < halfCount_ ? particles.halfValues[index + 1] : 0u;
        words_[halfStart_ + index / 2] = particles.halfValues[index] | (second << 16);
    }

    uint32 cutoutAt = cutoutStart;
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

        const RenderMaterialId material = ChooseMaterial(index, batch.material, materials);
        if (material.IsNull()) {
            continue;
        }

        ParticleDraw draw;
        draw.sceneRow = batch.object.slot.index;
        draw.material = material;
        draw.recordElement = static_cast<uint32>(draws_.Size()) * ParticleSpriteRecordUint4Count;
        draw.count = batch.count;
        draw.vertexCount = batch.sprite.cutoutVertexCount == 8 ? 8u : 4u;
        draw.castShadow = batch.castShadow;
        draw.batch = &batch;
        if (material == batch.material) {
            auto set = materialOverrides_.Add(
                material,
                particles.materialOverrides.Slice(batch.firstOverride, batch.overrideCount),
                materials);
            if (!set) {
                return Result<void>::Failure(set.Error());
            }

            draw.materialSet = set.Value();
        }

        if (auto pushed = draws_.TryPushBack(draw); !pushed) {
            return pushed;
        }

        WriteRecord(batch, draw.recordElement, cutoutAt);
        if (batch.sprite.cutoutVertexCount != 0) {
            for (const Vec2& vertex : batch.sprite.cutoutVertices) {
                words_[cutoutAt++] = FloatWord(vertex.x);
                words_[cutoutAt++] = FloatWord(vertex.y);
            }
        }
    }

    // 물체마다 묶음을 (순서 힌트, 묶음 번호) 순으로 모아 장면 행에 싣는다.
    Array<uint32> order(words_.GetAllocator());
    Array<DrawItemKey> items(words_.GetAllocator());
    Array<RenderScene::ParticleRowDraws> rows(words_.GetAllocator());
    if (auto reserved = order.TryReserve(draws_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = items.TryReserve(draws_.Size() * ParticleItemsPerBatch); !reserved) {
        return reserved;
    }

    if (auto reserved = rows.TryReserve(draws_.Size()); !reserved) {
        return reserved;
    }

    if (auto resized = viewIndices_.TryResize(draws_.Size()); !resized) {
        return resized;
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
            ParticleWordsPerElement;
        const uint32 gpuRow = gpuScene.GpuRowOf(draw.sceneRow);
        // 대기 중인 행은 묶음 함수가 그리지 않는다.
        words_[header + 3] = gpuRow == NoGpuSceneRow ? 0u : gpuRow;
    }
}

void ParticleDrawTable::BeginView(const ParticleSortView& view) noexcept {
    // 같은 view면 만든 색인을 다시 쓴다(그림자 view 여럿이 한 카메라로 거리를 잰다).
    if (viewSerial_ != 0 && view_.sort == view.sort && view_.origin == view.origin &&
        view_.forward == view.forward) {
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

bool ParticleDrawTable::IsVisible(const RenderParticleBatch& batch, uint32 particle,
                                  const Vec3d& toParticle) const noexcept {
    const RenderParticleCull& cull = batch.cull;
    if (cull.visibilityTagAttribute != RenderParticleNoAttribute) {
        const int32 tag =
            particles_.intValues[static_cast<usize>(batch.firstInt) +
                                 static_cast<usize>(cull.visibilityTagAttribute) * batch.intStride +
                                 particle];
        if (tag != cull.visibilityTag) {
            return false;
        }
    }

    if (!cull.distanceCulling) {
        return true;
    }

    const double distanceSquared = Dot(toParticle, toParticle);
    return distanceSquared >= math::Square(static_cast<double>(cull.minDistance)) &&
           distanceSquared <= math::Square(static_cast<double>(cull.maxDistance));
}

Result<ParticleIndexRange> ParticleDrawTable::Indices(uint32 draw,
                                                      const RenderScene& scene) noexcept {
    ViewIndices& cached = viewIndices_[draw];
    if (cached.view == viewSerial_ && viewSerial_ != 0) {
        return Result<ParticleIndexRange>::Success(cached.range);
    }

    const ParticleDraw& particle = draws_[draw];
    const RenderParticleBatch& batch = *particle.batch;
    const uint32 position =
        batch.attributes.offsets[static_cast<uint32>(RenderSpriteAttribute::Position)];
    const RenderParticleSortMode mode = batch.sort.mode;
    const bool customSort = mode == RenderParticleSortMode::CustomAscending ||
                            mode == RenderParticleSortMode::CustomDescending;
    // 읽을 속성이 없으면 정렬하지 않는다(UE — SortAttributeOffset이 INDEX_NONE).
    const bool sorted =
        view_.sort && mode != RenderParticleSortMode::None &&
        (particle.translucent || !batch.sort.onlyWhenTranslucent) &&
        (customSort ? batch.sort.customAttribute : position) != RenderParticleNoAttribute;
    const bool culled = batch.cull.visibilityTagAttribute != RenderParticleNoAttribute ||
                        batch.cull.distanceCulling;
    cached.view = viewSerial_;
    cached.range = ParticleIndexRange{ParticleIdentityIndices, particle.count};
    if (!sorted && !culled) {
        return Result<ParticleIndexRange>::Success(cached.range);
    }

    if (auto resized = entries_.TryResize(particle.count); !resized) {
        return Result<ParticleIndexRange>::Failure(resized.Error());
    }

    // 입자 위치를 카메라 기준 world 벡터로 바꿔 잰다(UE는 view를 local 공간으로 옮긴다 — 균일
    // scale에서 순서가 같다).
    const Mat4d& localToWorld = scene.LocalToWorld(particle.sceneRow);
    const Vec4& fallback =
        batch.attributes.defaults[static_cast<uint32>(RenderSpriteAttribute::Position)];
    uint32 kept = 0;
    for (uint32 index = 0; index < particle.count; ++index) {
        const Vec3d local(
            static_cast<double>(ReadComponent(batch, position, 0, index, fallback.x)),
            static_cast<double>(ReadComponent(batch, position, 1, index, fallback.y)),
            static_cast<double>(ReadComponent(batch, position, 2, index, fallback.z)));
        const Vec3d world = batch.sprite.localSpace ? localToWorld.TransformPoint(local)
                                                    : batch.sprite.worldOrigin + local;
        const Vec3d toParticle = world - view_.origin;
        if (culled && !IsVisible(batch, index, toParticle)) {
            continue;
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

    cached.range.count = kept;
    if (kept == 0) {
        return Result<ParticleIndexRange>::Success(cached.range);
    }

    if (words_.Size() + kept > maxWords_) {
        ++droppedBatches_;
        cached.range.count = 0;
        if (!capReported_) {
            capReported_ = true;
            Log::Warning(LogRenderer,
                         "Render particle index lists do not fit in the device buffer; the batches "
                         "are not drawn (reported once)");
        }

        return Result<ParticleIndexRange>::Success(cached.range);
    }

    if (sorted) {
        const bool radix =
            radixSortThreshold_ >= 0 && kept > static_cast<uint32>(radixSortThreshold_);
        if (radix) {
            if (auto resized = scratch_.TryResize(kept); !resized) {
                return Result<ParticleIndexRange>::Failure(resized.Error());
            }
        }

        SortParticles(Span<ParticleSortEntry>(entries_.Data(), kept),
                      Span<ParticleSortEntry>(scratch_.Data(), radix ? kept : 0), radix);
    }

    cached.range.start = static_cast<uint32>(words_.Size());
    if (auto resized = words_.TryResize(words_.Size() + kept); !resized) {
        return Result<ParticleIndexRange>::Failure(resized.Error());
    }

    for (uint32 index = 0; index < kept; ++index) {
        words_[cached.range.start + index] = entries_[index].index;
    }

    return Result<ParticleIndexRange>::Success(cached.range);
}

Result<void> ParticleDrawTable::EndFrame() noexcept {
    particles_ = RenderParticleFrame{};
    materialOverrides_.ReleaseEntries();
    for (ParticleDraw& draw : draws_) {
        draw.batch = nullptr;
    }

    const usize padded = (words_.Size() + ParticleWordsPerElement - 1) / ParticleWordsPerElement *
                         ParticleWordsPerElement;
    return words_.TryResize(padded);
}

} // namespace rocks::render
