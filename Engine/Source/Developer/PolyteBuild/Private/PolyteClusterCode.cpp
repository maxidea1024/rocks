#include "PolyteClusterCode.h"

#include <Platform/Memory.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteDag.h>
#include <Shared/PolyteLayout.h>

#include "PolyteBitWriter.h"
#include "PolyteInfluenceCode.h"
#include "PolyteTriangleBatches.h"
#include "PolyteVoxelCode.h"

namespace rocks::polyte_build {

using namespace polyte_layout;

namespace {

namespace polyte_cluster_code {

constexpr uint32 LargestHalf = 0x7bff;
constexpr double FullTurn = 6.283185307179586476925286766559;

using platform::PlatformMath;

// 0–1 색을 0–255로 바꾼다.
uint32 ColorByte(float value) noexcept {
    const float clamped = value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
    return static_cast<uint32>(clamped * 255.0f + 0.5f);
}

uint32 TangentAngle(const Vec3& tangent, const PolyteTangentFrame& frame, uint32 bits) noexcept {
    const double x = Dot(tangent, frame.x);
    const double y = Dot(tangent, frame.y);
    if (!(x * x + y * y > 0.0)) {
        return 0;
    }

    const double turns = deterministic::Atan2(y, x) / FullTurn;
    const double steps = deterministic::Floor(turns * static_cast<double>(1u << bits) + 0.5);
    return static_cast<uint32>(static_cast<int32>(steps)) & ((1u << bits) - 1u);
}

uint32 HeaderBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 섹션을 세는 단위(삼각형, voxel cluster는 brick)의 수다.
uint32 ItemCount(const PolyteCluster& cluster, const ClusterPiece& piece) noexcept {
    return piece.voxels ? cluster.brickCount : piece.triangleCount;
}

// 섹션이 같은 구간마다 body(구간 번호, 섹션, 첫 번호, 수)를 부르고 구간 수를 돌려준다.
template <class Body>
uint32 ForSectionRanges(const PolyteClusterSet& set, const PolyteCluster& cluster,
                        const ClusterPiece& piece, const Body& body) noexcept {
    const Span<const uint16> sections = set.TriangleSections(cluster);
    const Span<const PolyteBrick> bricks = set.Bricks(cluster);
    const auto sectionOf = [&](uint32 item) noexcept -> uint32 {
        return piece.voxels ? bricks[item].section : sections[piece.sources[item]];
    };
    const uint32 count = ItemCount(cluster, piece);
    uint32 ranges = 0;
    for (uint32 begin = 0; begin < count;) {
        const uint32 section = sectionOf(begin);
        uint32 end = begin + 1;
        while (end < count && sectionOf(end) == section) {
            ++end;
        }

        body(ranges++, section, begin, end - begin);
        begin = end;
    }

    return ranges;
}

// 섹션 구간마다의 묶음 수와 묶음마다의 삼각형 수를 words에 적는다.
void WriteBatches(const PolyteClusterSet& set, const PolyteCluster& cluster,
                  const ClusterPiece& piece, uint32 countBits, Span<uint32> words) noexcept {
    BitWriter counts(words);
    BitWriter triangles(words, countBits);
    (void)ForSectionRanges(
        set, cluster, piece, [&](uint32, uint32, uint32 first, uint32 count) noexcept {
            uint32 batches = 0;
            ForTriangleBatches(piece.corners, first, count, [&](uint32 size) noexcept {
                triangles.Put(size - 1, PolyteBatchTriangleBits);
                ++batches;
            });
            counts.Put(batches, PolyteBatchCountBits);
        });
}

// 조각의 정점이 쓰는 본과 영향의 모양을 잰다.
void MeasureSkin(const PolyteClusterSet& set, const ClusterPiece& piece, uint32 weightBits,
                 ClusterCode& out) noexcept {
    const Span<const float> attributes = set.Attributes(set.clusters[piece.source]);
    uint32 lastBone = 0;
    for (uint32 index = 0; index < piece.vertexCount; ++index) {
        const VertexInfluences influences = QuantizeInfluences(
            attributes.Data() + static_cast<usize>(piece.vertices[index]) * set.format.Stride(),
            set.format, weightBits);
        out.influences = math::Max(out.influences, influences.count);
        for (uint32 influence = 0; influence < influences.count; ++influence) {
            const uint16 bone = influences.items[influence].bone;
            lastBone = math::Max(lastBone, uint32{bone});
            out.bones.Add(bone);
        }
    }

    out.boneIndexBits = BitsForRange(lastBone);
    out.boneWeightBits = out.influences > 1 ? weightBits : 0;
    const uint32 vertexBits = out.influences * (out.boneIndexBits + out.boneWeightBits);
    out.skinWords = BoneWords(out.bones) + WordsForBits(uint64{piece.vertexCount} * vertexBits);
}

void WriteSkin(const PolyteClusterSet& set, const ClusterPiece& piece, uint32 weightBits,
               const ClusterCode& code, Span<uint32> words) noexcept {
    WriteBones(code.bones, words);
    const uint32 bones = BoneWords(code.bones);
    if (piece.voxels) {
        WriteBrickBones(set, set.clusters[piece.source], code,
                        words.Slice(bones, words.Size() - bones));
        return;
    }

    const Span<const float> attributes = set.Attributes(set.clusters[piece.source]);
    BitWriter bits(words.Slice(bones, words.Size() - bones));
    for (uint32 index = 0; index < piece.vertexCount; ++index) {
        const VertexInfluences influences = QuantizeInfluences(
            attributes.Data() + static_cast<usize>(piece.vertices[index]) * set.format.Stride(),
            set.format, weightBits);
        for (uint32 influence = 0; influence < code.influences; ++influence) {
            const InfluenceCode& item = influences.items[influence];
            bits.Put(item.bone, code.boneIndexBits);
            bits.Put(code.boneWeightBits != 0 ? item.weight : 0u, code.boneWeightBits);
        }
    }
}

// 격자에 놓은 위치의 범위와 상자를 잰다.
void MeasurePositions(const PolyteClusterSet& set, const ClusterPiece& piece,
                      const PositionGrid& grid, ClusterCode& out) noexcept {
    const Span<const Vec3> positions = set.Positions(set.clusters[piece.source]);
    GridCell last = grid.CellOf(positions[piece.vertices[0]]);
    out.positionMin = last;
    for (uint32 index = 0; index < piece.vertexCount; ++index) {
        const GridCell cell = grid.CellOf(positions[piece.vertices[index]]);
        for (uint32 axis = 0; axis < 3; ++axis) {
            out.positionMin.axis[axis] = math::Min(out.positionMin.axis[axis], cell.axis[axis]);
            last.axis[axis] = math::Max(last.axis[axis], cell.axis[axis]);
        }
    }

    uint32 stride = 0;
    float lows[3] = {};
    float highs[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const uint32 range =
            static_cast<uint32>(last.axis[axis]) - static_cast<uint32>(out.positionMin.axis[axis]);
        out.positionBits[axis] = BitsForRange(range);
        stride += out.positionBits[axis];
        lows[axis] = grid.Coordinate(out.positionMin.axis[axis]);
        highs[axis] = grid.Coordinate(last.axis[axis]);
    }

    out.boxMin = Vec3(lows[0], lows[1], lows[2]);
    out.boxMax = Vec3(highs[0], highs[1], highs[2]);
    out.positionWords = WordsForBits(uint64{piece.vertexCount} * stride);
}

float ExtentTo(double distance) noexcept {
    float extent = static_cast<float>(distance);
    if (static_cast<double>(extent) < distance) {
        extent = platform::BitCast<float>(platform::BitCast<uint32>(extent) + 1u);
    }

    return extent;
}

} // namespace polyte_cluster_code

} // namespace

uint32 ClusterCode::Words() const noexcept {
    return PolyteClusterWords + infoWords + triangleWords + positionWords + attributeWords +
           skinWords;
}

uint32 BoneWords(const BoneSet& bones) noexcept {
    return (bones.Count() + PolyteBonesPerWord - 1) / PolyteBonesPerWord;
}

void WriteBones(const BoneSet& bones, Span<uint32> words) noexcept {
    for (uint32 index = 0; index < bones.Count(); ++index) {
        words[index / PolyteBonesPerWord] |= uint32{bones[index]}
                                             << (index % PolyteBonesPerWord * PolyteBoneListShift);
    }
}

void MeasureCluster(const PolyteClusterSet& set, const ClusterPiece& piece,
                    const CodeFormat& format, ClusterCode& out) noexcept {
    using namespace polyte_cluster_code;

    out = ClusterCode{};
    out.source = piece.source;
    const PolyteCluster& cluster = set.clusters[piece.source];
    const Span<const float> attributes = set.Attributes(cluster);
    const uint32 stride = set.format.Stride();
    if (piece.voxels) {
        MeasureBricks(set, cluster, format.boneWeightBits != 0, out);
    } else {
        MeasurePositions(set, piece, format.grid, out);
    }

    uint32 colorMax[4] = {};
    uint32 uvMax[PolyteMaxTexCoords][2] = {};
    for (uint32 channel = 0; channel < 4; ++channel) {
        out.colorMin[channel] = 255;
        colorMax[channel] = set.format.colors ? 0 : 255;
    }

    for (uint32 channel = 0; channel < set.format.texCoordChannels; ++channel) {
        out.uvMin[channel][0] = PolyteUvValueMask;
        out.uvMin[channel][1] = PolyteUvValueMask;
    }

    for (uint32 index = 0; index < piece.vertexCount; ++index) {
        const uint32 vertex = piece.VertexAt(index);
        const float* values = attributes.Data() + static_cast<usize>(vertex) * stride;
        for (uint32 channel = 0; set.format.colors && channel < 4; ++channel) {
            const uint32 value = ColorByte(values[set.format.ColorAt() + channel]);
            out.colorMin[channel] = math::Min(out.colorMin[channel], value);
            colorMax[channel] = math::Max(colorMax[channel], value);
        }

        for (uint32 channel = 0; channel < set.format.texCoordChannels; ++channel) {
            for (uint32 part = 0; part < 2; ++part) {
                const uint32 value = EncodePolyteUv(values[set.format.UvAt(channel) + part]);
                out.uvMin[channel][part] = math::Min(out.uvMin[channel][part], value);
                uvMax[channel][part] = math::Max(uvMax[channel][part], value);
            }
        }
    }

    // voxel의 법선은 표면의 것이 아니라 흩어진 법선의 축이라 tangent가 없다.
    out.attributeBits = format.normalBits * 2;
    out.attributeBits += set.format.tangents && !piece.voxels ? format.tangentBits + 1 : 0;
    out.attributeBits += piece.voxels && set.voxelRoughness ? PolyteVoxelShapeBits : 0;
    out.attributeBits += piece.voxels && set.voxelCoverage ? PolyteVoxelShapeBits : 0;
    for (uint32 channel = 0; channel < 4; ++channel) {
        out.colorBits[channel] = BitsForRange(colorMax[channel] - out.colorMin[channel]);
        out.attributeBits += out.colorBits[channel];
    }

    for (uint32 channel = 0; channel < set.format.texCoordChannels; ++channel) {
        for (uint32 part = 0; part < 2; ++part) {
            out.uvBits[channel][part] =
                BitsForRange(uvMax[channel][part] - out.uvMin[channel][part]);
            out.attributeBits += out.uvBits[channel][part];
        }
    }

    bool wide = false;
    uint32 batches = 0;
    out.sectionRanges = ForSectionRanges(
        set, cluster, piece, [&](uint32, uint32 section, uint32 first, uint32 count) noexcept {
            wide = wide || section > PolyteInlineSectionMask;
            if (!piece.voxels) {
                ForTriangleBatches(piece.corners, first, count,
                                   [&](uint32) noexcept { ++batches; });
            }
        });
    if (!piece.voxels && out.sectionRanges > PolyteInlineSections) {
        out.batchWords = WordsForBits(uint64{out.sectionRanges} * PolyteBatchCountBits +
                                      uint64{batches} * PolyteBatchTriangleBits);
    }

    out.sectionTable = wide || out.sectionRanges > PolyteInlineSections;
    out.infoWords = set.format.texCoordChannels * PolyteUvInfoWords +
                    (out.sectionTable ? out.sectionRanges : 0) + out.batchWords;
    out.triangleWords = WordsForBits(uint64{piece.triangleCount} * PolyteTriangleBits);
    out.attributeWords = WordsForBits(uint64{piece.vertexCount} * out.attributeBits);
    if (format.boneWeightBits != 0 && !piece.voxels) {
        MeasureSkin(set, piece, format.boneWeightBits, out);
    }
}

void WriteCluster(const PolyteClusterSet& set, const ClusterPiece& piece, const CodeFormat& format,
                  const ClusterCode& code, const ClusterPlaces& places, uint32 index,
                  Span<uint32> page) noexcept {
    using namespace polyte_cluster_code;

    const PolyteCluster& cluster = set.clusters[piece.source];
    const uint32 channels = set.format.texCoordChannels;
    const bool tangents = set.format.tangents && !piece.voxels;
    const uint32 shapeFlags = PolyteVoxels | (set.voxelRoughness ? PolyteVoxelRoughness : 0u) |
                              (set.voxelCoverage ? PolyteVoxelCoverage : 0u);
    const Span<uint32> header = page.Slice(
        PolytePageHeaderWords + static_cast<usize>(index) * PolyteClusterWords, PolyteClusterWords);
    header[PolyteClusterVertexWord] =
        places.positions | (channels << PolyteUvChannelsShift) |
        (tangents ? PolyteHasTangents : 0u) |
        (piece.voxels ? shapeFlags : (piece.vertexCount - 1) << PolyteVertexCountShift);
    header[PolyteClusterTriangleWord] =
        (piece.voxels ? piece.vertexCount : places.triangles) |
        ((ItemCount(cluster, piece) - 1) << PolyteTriangleCountShift) |
        (math::Min(cluster.level, PolyteLevelMask) << PolyteLevelShift) |
        (code.bones.Count() << PolyteBoneCountShift);
    header[PolyteClusterAttributeWord] =
        places.attributes | (code.attributeBits << PolyteAttributeBitsShift);
    header[PolyteClusterFlagsWord] =
        PolyteClusterStreamedLeaf |
        (cluster.generatingGroup == PolyteNoGroup ? PolyteClusterFinest : 0u);
    if (code.influences != 0) {
        header[PolyteClusterFlagsWord] |= places.skin << PolyteSkinPlaceShift |
                                          code.influences << PolyteInfluenceCountShift |
                                          code.boneIndexBits << PolyteBoneIndexBitsShift |
                                          code.boneWeightBits << PolyteBoneWeightBitsShift;
        WriteSkin(set, piece, format.boneWeightBits, code, page.Slice(places.skin, code.skinWords));
    }

    const auto gridPrecision =
        static_cast<uint32>(format.grid.Precision() + static_cast<int32>(PolytePrecisionBias));
    uint32 precision = (piece.voxels ? 0u : gridPrecision << PolytePrecisionShift) |
                       format.normalBits << PolyteNormalBitsShift |
                       (tangents ? format.tangentBits << PolyteTangentBitsShift : 0u);
    for (uint32 axis = 0; axis < 3; ++axis) {
        header[PolyteClusterPositionMin + axis] = static_cast<uint32>(code.positionMin.axis[axis]);
        precision |= code.positionBits[axis] << (axis * PolytePositionBitsShift);
    }

    header[PolyteClusterPrecisionWord] = precision;
    header[PolyteClusterColorUvWord] = places.info << PolyteUvInfoShift;
    for (uint32 channel = 0; channel < 4; ++channel) {
        header[PolyteClusterColorMin] |= code.colorMin[channel] << (channel * 8);
        header[PolyteClusterColorUvWord] |= code.colorBits[channel]
                                            << (channel * PolyteColorBitsShift);
    }

    const uint32 table = places.info + channels * PolyteUvInfoWords;
    if (code.sectionTable) {
        header[PolyteClusterSectionWord] =
            PolyteSectionTable | (code.sectionRanges << PolyteSectionCountShift) | table;
    }

    (void)ForSectionRanges(
        set, cluster, piece,
        [&](uint32 range, uint32 section, uint32 first, uint32 count) noexcept {
            if (code.sectionTable) {
                page[table + range] = section | (first << PolyteSectionFirstShift) |
                                      (count << PolyteSectionLengthShift);
                return;
            }

            header[PolyteClusterSectionWord] |= section << (range * PolyteInlineSectionShift);
            header[PolyteClusterSectionLengthWord] |=
                range + 1 < PolyteInlineSections ? count << (range * PolyteInlineLengthShift) : 0u;
        });

    if (code.batchWords != 0) {
        const uint32 batchTable = table + (code.sectionTable ? code.sectionRanges : 0);
        header[PolyteClusterBatchWord] = batchTable;
        WriteBatches(set, cluster, piece, code.sectionRanges * PolyteBatchCountBits,
                     page.Slice(batchTable, code.batchWords));
    } else if (!piece.voxels) {
        WriteBatches(set, cluster, piece, PolyteInlineSections * PolyteBatchCountBits,
                     header.Slice(PolyteClusterBatchWord, PolyteClusterBatchWords));
    }

    Vec3 center;
    Vec3 extent;
    BoxToCenter(code.boxMin, code.boxMax, center, extent);
    const float spheres[] = {cluster.lodSphere.center.x, cluster.lodSphere.center.y,
                             cluster.lodSphere.center.z, cluster.lodSphere.radius};
    const float centers[] = {center.x, center.y, center.z};
    const float extents[] = {extent.x, extent.y, extent.z};
    for (uint32 part = 0; part < 4; ++part) {
        header[PolyteClusterLodSphere + part] = HeaderBits(spheres[part]);
    }

    for (uint32 axis = 0; axis < 3; ++axis) {
        header[PolyteClusterBoxCenter + axis] = HeaderBits(centers[axis]);
        header[PolyteClusterBoxExtent + axis] = HeaderBits(extents[axis]);
    }

    const uint32 edge = PlatformMath::FloatToHalf(cluster.edgeLength);
    header[PolyteClusterErrorWord] =
        RoundedError(cluster.lodError) | (math::Min(edge, LargestHalf) << 16);
    header[PolyteClusterGroupWord] = cluster.group;

    uint32 place = format.normalBits * 2 + (tangents ? format.tangentBits + 1 : 0) +
                   code.colorBits[0] + code.colorBits[1] + code.colorBits[2] + code.colorBits[3];
    for (uint32 channel = 0; channel < channels; ++channel) {
        const uint32 word = places.info + channel * PolyteUvInfoWords;
        page[word] = code.uvMin[channel][0] | (code.uvBits[channel][0] << PolyteUvBitsShift) |
                     (place << PolyteUvPlaceShift);
        page[word + 1] = code.uvMin[channel][1] | (code.uvBits[channel][1] << PolyteUvBitsShift) |
                         ((place >> PolyteUvPlaceLowBits) << PolyteUvPlaceShift);
        place += code.uvBits[channel][0] + code.uvBits[channel][1];
    }

    BitWriter triangles(page.Slice(places.triangles, code.triangleWords));
    for (uint32 triangle = 0; triangle < piece.triangleCount; ++triangle) {
        const uint8* corners = piece.corners[triangle];
        uint32 first = corners[1] < corners[0] ? 1 : 0;
        first = corners[2] < corners[first] ? 2 : first;
        const uint32 base = corners[first];
        triangles.Put(base, PolyteTriangleBaseBits);
        triangles.Put(corners[(first + 1) % 3] - base, PolyteTriangleDeltaBits);
        triangles.Put(corners[(first + 2) % 3] - base, PolyteTriangleDeltaBits);
    }

    const Span<const Vec3> positions = set.Positions(cluster);
    const Span<const float> attributes = set.Attributes(cluster);
    const Span<const PolyteVoxelShape> shapes = set.VoxelShapes(cluster);
    const Span<uint32> positionWords = page.Slice(places.positions, code.positionWords);
    if (piece.voxels) {
        WriteBricks(set, cluster, code, positionWords);
    }

    BitWriter positionBits(positionWords);
    BitWriter attributeBits(page.Slice(places.attributes, code.attributeWords));
    for (uint32 number = 0; number < piece.vertexCount; ++number) {
        const uint32 vertex = piece.VertexAt(number);
        const GridCell cell = piece.voxels ? GridCell{} : format.grid.CellOf(positions[vertex]);
        for (uint32 axis = 0; axis < 3 && !piece.voxels; ++axis) {
            positionBits.Put(static_cast<uint32>(cell.axis[axis]) -
                                 static_cast<uint32>(code.positionMin.axis[axis]),
                             code.positionBits[axis]);
        }

        const float* values = attributes.Data() + static_cast<usize>(vertex) * set.format.Stride();
        const Vec3 normal(values[PolyteVertexFormat::NormalAt],
                          values[PolyteVertexFormat::NormalAt + 1],
                          values[PolyteVertexFormat::NormalAt + 2]);
        const uint32 normalCode = EncodePolyteNormal(normal, format.normalBits);
        attributeBits.Put(normalCode, format.normalBits * 2);
        if (tangents) {
            const float* tangent = values + PolyteVertexFormat::TangentAt;
            attributeBits.Put(TangentAngle(Vec3(tangent[0], tangent[1], tangent[2]),
                                           PolyteTangentFrameOf(normalCode, format.normalBits),
                                           format.tangentBits),
                              format.tangentBits);
            attributeBits.Put(tangent[3] < 0.0f ? 1u : 0u, 1);
        }

        for (uint32 channel = 0; set.format.colors && channel < 4; ++channel) {
            attributeBits.Put(ColorByte(values[set.format.ColorAt() + channel]) -
                                  code.colorMin[channel],
                              code.colorBits[channel]);
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 part = 0; part < 2; ++part) {
                attributeBits.Put(EncodePolyteUv(values[set.format.UvAt(channel) + part]) -
                                      code.uvMin[channel][part],
                                  code.uvBits[channel][part]);
            }
        }

        if (piece.voxels && set.voxelRoughness) {
            attributeBits.Put(shapes[vertex].roughness, PolyteVoxelShapeBits);
        }

        if (piece.voxels && set.voxelCoverage) {
            attributeBits.Put(shapes[vertex].coverage, PolyteVoxelShapeBits);
        }
    }
}

uint32 RoundedError(float error) noexcept {
    using namespace polyte_cluster_code;

    if (error >= PolyteRootError) {
        return PolyteInfiniteError;
    }

    uint32 half = PlatformMath::FloatToHalf(error);
    if (half < LargestHalf && PlatformMath::HalfToFloat(static_cast<uint16>(half)) < error) {
        ++half;
    }

    return math::Min(half, LargestHalf);
}

void BoxToCenter(const Vec3& boxMin, const Vec3& boxMax, Vec3& center, Vec3& extent) noexcept {
    using namespace polyte_cluster_code;

    const float lows[] = {boxMin.x, boxMin.y, boxMin.z};
    const float highs[] = {boxMax.x, boxMax.y, boxMax.z};
    float centers[3] = {};
    float extents[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double low = lows[axis];
        const double high = highs[axis];
        centers[axis] = static_cast<float>((low + high) * 0.5);
        extents[axis] = ExtentTo(math::Max(high - centers[axis], centers[axis] - low));
    }

    center = Vec3(centers[0], centers[1], centers[2]);
    extent = Vec3(extents[0], extents[1], extents[2]);
}

} // namespace rocks::polyte_build
