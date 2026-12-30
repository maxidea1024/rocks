#include "ParticleRibbonRecords.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/RenderView.h>
#include <Shared/ParticleRibbonRecordLayout.h>

namespace rocks::render::particle_records {

static_assert(RenderRibbonAttributeCount == ParticleRibbonAttributeCount);
static_assert(static_cast<uint32>(RenderRibbonAttribute::DynamicParameter0) ==
              ParticleRibbonAttributeDynamicParameter);
static_assert(static_cast<uint32>(RenderRibbonAttribute::U0Override) ==
              ParticleRibbonAttributeU0Override);
static_assert(static_cast<uint32>(RenderRibbonAttribute::PreviousFacing) ==
              ParticleRibbonAttributePreviousFacing);
static_assert(static_cast<uint32>(RenderRibbonFacing::CustomSideVector) ==
              ParticleRibbonFacingCustomSide);
static_assert(static_cast<uint32>(RenderRibbonUvDistribution::TiledFromStartOverRibbonLength) ==
              ParticleRibbonTiledFromStartDistribution);

namespace {

const char* RibbonSettingsViolation(const RenderRibbonBatch& ribbon) noexcept {
    const RenderRibbonSettings& settings = ribbon.settings;
    if (settings.facing > RenderRibbonFacing::CustomSideVector ||
        settings.drawDirection > RenderRibbonDrawDirection::BackToFront ||
        settings.uvs[0].distribution > RenderRibbonUvDistribution::TiledFromStartOverRibbonLength ||
        settings.uvs[1].distribution > RenderRibbonUvDistribution::TiledFromStartOverRibbonLength) {
        return "a ribbon mode is unknown";
    }

    if (!settings.worldOrigin.IsFinite() || !math::IsFinite(settings.uvs[0].vScale) ||
        !math::IsFinite(settings.uvs[0].vOffset) || !math::IsFinite(settings.uvs[1].vScale) ||
        !math::IsFinite(settings.uvs[1].vOffset)) {
        return "a ribbon setting is not finite";
    }

    const RenderRibbonTessellation& tessellation = ribbon.tessellation;
    if (tessellation.maxFactor == 0) {
        return "the ribbon tessellation limit is zero";
    }

    if (!math::IsFinite(tessellation.minAngle) || !math::IsFinite(tessellation.segmentAngle) ||
        !math::IsFinite(tessellation.segmentCurvature) ||
        !math::IsFinite(tessellation.twistAngle) || !math::IsFinite(tessellation.twistCurvature) ||
        !math::IsFinite(tessellation.distanceOverride)) {
        return "a ribbon tessellation value is not finite";
    }

    return nullptr;
}

const char* RibbonSliceViolation(const RenderRibbonBatch& ribbon) noexcept {
    // 사각형의 정점 번호가 16 bit이다.
    if (ribbon.sliceVertices.Size() < 2 || ribbon.sliceVertices.Size() > 0x1'0000u) {
        return "the ribbon cross section vertex count is out of range";
    }

    if (ribbon.slicePairs.IsEmpty() || ribbon.slicePairs.Size() > MaxRenderRibbonSlicePairs) {
        return "the ribbon cross section quad count is out of range";
    }

    for (const RenderRibbonSlicePair& pair : ribbon.slicePairs) {
        if (pair.first >= ribbon.sliceVertices.Size() ||
            pair.second >= ribbon.sliceVertices.Size()) {
            return "a ribbon cross section quad uses a missing vertex";
        }
    }

    return nullptr;
}

// 리본 하나의 범위와 구간이다. order는 순 번호의 수다.
bool RibbonInfoFits(const RenderRibbonInfo& info, Span<const uint32> segments,
                    usize order) noexcept {
    if (info.firstIndex > info.lastIndex || info.lastIndex >= order ||
        static_cast<uint64>(info.firstSegment) + info.segmentCount > segments.Size()) {
        return false;
    }

    for (const uint32 segment : segments.Slice(info.firstSegment, info.segmentCount)) {
        if (segment < info.firstIndex || segment >= info.lastIndex) {
            return false;
        }
    }

    return true;
}

} // namespace

const char* RibbonViolation(const RenderParticleBatch& batch) noexcept {
    if (batch.ribbon == nullptr) {
        return "the ribbon data is missing";
    }

    // UE ribbon에 없는 기능이다. 조용히 무시하지 않는다.
    if (batch.sort.mode != RenderParticleSortMode::None || batch.cull.distanceCulling ||
        batch.cull.visibilityTagAttribute != RenderParticleNoAttribute) {
        return "ribbons do not support particle sorting or culling";
    }

    const RenderRibbonBatch& ribbon = *batch.ribbon;
    if (const char* reason = RibbonSettingsViolation(ribbon); reason != nullptr) {
        return reason;
    }

    if (const char* reason = RibbonSliceViolation(ribbon); reason != nullptr) {
        return reason;
    }

    if (ribbon.sortedIndices.IsEmpty() ||
        ribbon.tangentsAndDistances.Size() != ribbon.sortedIndices.Size()) {
        return "the ribbon order and tangent arrays do not match";
    }

    for (const uint32 particle : ribbon.sortedIndices) {
        if (particle >= batch.count) {
            return "the ribbon order uses a missing particle";
        }
    }

    const usize ribbonIndices = ribbon.ribbonIndices.Size();
    if (ribbon.ribbons.IsEmpty() || (ribbonIndices != ribbon.sortedIndices.Size() &&
                                     (ribbonIndices != 0 || ribbon.ribbons.Size() != 1))) {
        return "the ribbon index array does not match the order";
    }

    for (const uint32 index : ribbon.ribbonIndices) {
        if (index >= ribbon.ribbons.Size()) {
            return "a ribbon index is out of range";
        }
    }

    uint64 segments = 0;
    for (const RenderRibbonInfo& info : ribbon.ribbons) {
        if (!RibbonInfoFits(info, ribbon.segments, ribbon.sortedIndices.Size())) {
            return "a ribbon segment is outside its ribbon";
        }

        if (!info.start.IsFinite() || !info.end.IsFinite()) {
            return "a ribbon end position is not finite";
        }

        segments += info.segmentCount;
    }

    return segments > ribbon.segments.Size() ? "ribbons share segments" : nullptr;
}

bool RibbonAttributesFit(const RenderParticleBatch& batch, usize floatCount,
                         usize halfCount) noexcept {
    const RenderRibbonAttributes& attributes = batch.ribbon->attributes;
    for (uint32 index = 0; index < RenderRibbonAttributeCount; ++index) {
        const uint32 components =
            RenderRibbonAttributeComponents(static_cast<RenderRibbonAttribute>(index));
        if (!AttributeFits(batch, attributes.offsets[index], components, floatCount, halfCount)) {
            return false;
        }
    }

    return true;
}

usize RibbonTableWords(const RenderRibbonBatch& ribbon) noexcept {
    return ribbon.sortedIndices.Size() * (1 + ParticleRibbonTangentWords) +
           ribbon.ribbonIndices.Size() + ribbon.ribbons.Size() * ParticleRibbonInfoWords +
           ribbon.sliceVertices.Size() * ParticleRibbonSliceVertexWords +
           ribbon.slicePairs.Size() * ParticleRibbonSlicePairWords;
}

uint32 RibbonSegmentCount(const RenderRibbonBatch& ribbon) noexcept {
    uint32 count = 0;
    for (const RenderRibbonInfo& info : ribbon.ribbons) {
        count += info.segmentCount;
    }

    return count;
}

void WriteRibbon(const RenderParticleBatch& batch, const ValueStarts& starts, uint32* words,
                 uint32 recordElement, uint32 tableStart) noexcept {
    const RenderRibbonBatch& ribbon = *batch.ribbon;
    const RenderRibbonSettings& settings = ribbon.settings;
    uint32* const record = words + static_cast<usize>(recordElement) * WordsPerElement;
    WriteValueRange(record + ParticleSpriteRecordValuesUint4 * WordsPerElement, batch, starts);

    uint32* const header = record + ParticleSpriteRecordHeaderUint4 * WordsPerElement;
    header[0] =
        (settings.localSpace ? ParticleSpriteFlagLocalSpace : 0u) |
        (settings.accurateMotion ? ParticleSpriteFlagAccurateMotion : 0u) |
        (settings.geometryNormals ? ParticleRibbonFlagGeometryNormals : 0u) |
        (settings.flipNormalToView ? ParticleRibbonFlagFlipNormalToView : 0u) |
        (static_cast<uint32>(settings.facing) << ParticleRibbonFacingShift) |
        (static_cast<uint32>(settings.uvs[0].distribution) << ParticleRibbonU0DistributionShift) |
        (static_cast<uint32>(settings.uvs[1].distribution) << ParticleRibbonU1DistributionShift);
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
    WriteFloat4(record, ParticleRibbonRecordVUint4, settings.uvs[0].vScale, settings.uvs[0].vOffset,
                settings.uvs[1].vScale, settings.uvs[1].vOffset);

    uint32* const offsets = record + ParticleRibbonRecordOffsetsUint4 * WordsPerElement;
    // 속성 수가 4의 배수가 아니므로 남는 칸을 비운다.
    for (uint32 index = ParticleRibbonAttributeCount;
         index <
         (ParticleRibbonRecordDefaultsUint4 - ParticleRibbonRecordOffsetsUint4) * WordsPerElement;
         ++index) {
        offsets[index] = ParticleNoAttributeOffset;
    }

    for (uint32 index = 0; index < RenderRibbonAttributeCount; ++index) {
        offsets[index] = ribbon.attributes.offsets[index];
        const Vec4& value = ribbon.attributes.defaults[index];
        WriteFloat4(record, ParticleRibbonRecordDefaultsUint4 + index, value.x, value.y, value.z,
                    value.w);
    }

    uint32 at = tableStart;
    uint32* const tables = record + ParticleRibbonRecordTablesUint4 * WordsPerElement;
    tables[0] = at;
    for (const uint32 particle : ribbon.sortedIndices) {
        words[at++] = particle;
    }

    tables[1] = at;
    for (const Vec4& tangent : ribbon.tangentsAndDistances) {
        words[at++] = FloatWord(tangent.x);
        words[at++] = FloatWord(tangent.y);
        words[at++] = FloatWord(tangent.z);
        words[at++] = FloatWord(tangent.w);
    }

    tables[2] = ribbon.ribbonIndices.IsEmpty() ? ParticleRibbonNoTable : at;
    for (const uint32 index : ribbon.ribbonIndices) {
        words[at++] = index;
    }

    tables[3] = at;
    for (const RenderRibbonInfo& info : ribbon.ribbons) {
        for (uint32 channel = 0; channel < 2; ++channel) {
            words[at++] = FloatWord(info.uScale[channel]);
            words[at++] = FloatWord(info.uOffset[channel]);
            words[at++] = FloatWord(info.uDistribution[channel]);
        }

        words[at++] = info.firstIndex;
        words[at++] = info.lastIndex;
    }

    uint32* const slice = record + ParticleRibbonRecordSliceUint4 * WordsPerElement;
    slice[0] = at;
    for (const RenderRibbonSliceVertex& vertex : ribbon.sliceVertices) {
        words[at++] = FloatWord(vertex.position.x);
        words[at++] = FloatWord(vertex.position.y);
        words[at++] = FloatWord(vertex.normal.x);
        words[at++] = FloatWord(vertex.normal.y);
        words[at++] = FloatWord(vertex.textureV);
    }

    const uint32 pairs = static_cast<uint32>(ribbon.slicePairs.Size());
    slice[1] = at;
    slice[2] = pairs;
    // 뒤 절반 사각형의 대각선을 바꾼다(UE FlipGeometryIndex — 적어도 하나는 바꾸지 않는다).
    slice[3] = (pairs + 1u) / 2u;
    for (const RenderRibbonSlicePair& pair : ribbon.slicePairs) {
        words[at++] = pair.first | (static_cast<uint32>(pair.second) << 16);
    }
}

bool RibbonInvertsOrder(const RenderRibbonInfo& info, RenderRibbonDrawDirection direction,
                        const Vec3d& viewOrigin) noexcept {
    const Vec3d toStart = info.start - viewOrigin;
    const Vec3d toEnd = info.end - viewOrigin;
    const bool startIsFar = Dot(toStart, toStart) >= Dot(toEnd, toEnd);
    return startIsFar == (direction == RenderRibbonDrawDirection::BackToFront);
}

void WriteRibbonSegments(const RenderRibbonBatch& ribbon, uint32 subSegments, bool invert,
                         const Vec3d& viewOrigin, uint32* out) noexcept {
    uint32 at = 0;
    out[at++] = subSegments;
    for (const RenderRibbonInfo& info : ribbon.ribbons) {
        const Span<const uint32> segments =
            ribbon.segments.Slice(info.firstSegment, info.segmentCount);
        const bool reversed =
            invert && RibbonInvertsOrder(info, ribbon.settings.drawDirection, viewOrigin);
        for (uint32 index = 0; index < info.segmentCount; ++index) {
            out[at++] = segments[reversed ? info.segmentCount - 1 - index : index];
        }
    }
}

} // namespace rocks::render::particle_records
