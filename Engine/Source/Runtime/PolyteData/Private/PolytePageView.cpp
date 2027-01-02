#include <PolyteData/PolytePageView.h>

#include <Platform/Memory.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <Platform/PlatformMath.h>
#include <Shared/PolyteLayout.h>

namespace rocks {

using namespace polyte_layout;

namespace {

namespace polyte_page_view {

constexpr float ColorScale = 1.0f / 255.0f;
constexpr uint32 MaxColorBits = 8;

bool IsFinite(const Vec3& value) noexcept {
    const float sum = value.x + value.y + value.z;
    return sum - sum == 0.0f;
}

bool IsFinite(float value) noexcept {
    return value - value == 0.0f;
}

// 2^-precision이다. 머리에 드는 정밀도(−20–43)에서 늘 정규 실수다.
float GridSpacing(int32 precision) noexcept {
    return platform::BitCast<float>(static_cast<uint32>(127 - precision) << 23);
}

} // namespace polyte_page_view

} // namespace

static_assert(PolytePageMaxUvChannels == PolyteLayoutMaxUvChannels);
static_assert(PolytePageMaxInfluences == PolyteLayoutMaxInfluences);
static_assert(PolyteMaxNormalBits == PolyteLayoutMaxNormalBits);
static_assert(PolyteMaxTangentBits == PolyteLayoutMaxTangentBits);

uint32 PolytePageView::Header(uint32 cluster, uint32 word) const noexcept {
    return words_[PolytePageHeaderWords + static_cast<usize>(cluster) * PolyteClusterWords + word];
}

float PolytePageView::HeaderFloat(uint32 cluster, uint32 word) const noexcept {
    return platform::BitCast<float>(Header(cluster, word));
}

uint32 PolytePageView::Bits(uint32 place, uint64 bit, uint32 count) const noexcept {
    if (count == 0) {
        return 0;
    }

    const usize word = place + static_cast<usize>(bit / 32);
    const uint32 shift = static_cast<uint32>(bit % 32);
    uint64 value = words_[word];
    if (shift + count > 32) {
        value |= static_cast<uint64>(words_[word + 1]) << 32;
    }

    return static_cast<uint32>((value >> shift) & ((uint64{1} << count) - 1));
}

bool PolytePageView::Holds(uint32 place, uint64 bits) const noexcept {
    return place + (bits + 31) / 32 <= words_.Size();
}

Result<PolytePageView> PolytePageView::Open(Span<const uint32> words, uint32 sectionCount,
                                            uint32 boneCount, bool assembly) noexcept {
    const PolytePageView view(words);
    if (words.Size() < PolytePageHeaderWords || words.Size() > PolyteStreamingPageWords ||
        words[PolytePageVersion] != PolyteLayoutVersion) {
        return Result<PolytePageView>::Failure(ErrorCode::CorruptData);
    }

    const uint64 clusters = words[PolytePageClusterCount];
    if (clusters == 0 ||
        PolytePageHeaderWords + clusters * PolyteClusterWords > static_cast<uint64>(words.Size())) {
        return Result<PolytePageView>::Failure(ErrorCode::CorruptData);
    }

    for (uint32 index = 0; index < clusters; ++index) {
        if (!view.CheckCluster(index, sectionCount) ||
            !view.CheckSkin(index, boneCount, assembly)) {
            return Result<PolytePageView>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<PolytePageView>::Success(view);
}

uint32 PolytePageView::ClusterCount() const noexcept {
    return words_[PolytePageClusterCount];
}

PolytePageCluster PolytePageView::Cluster(uint32 index) const noexcept {
    PolytePageCluster cluster;
    const uint32 vertices = Header(index, PolyteClusterVertexWord);
    cluster.positionPlace = vertices & PolyteOffsetMask;
    cluster.uvChannels = (vertices >> PolyteUvChannelsShift) & PolyteUvChannelsMask;
    cluster.tangents = (vertices & PolyteHasTangents) != 0;

    const uint32 triangles = Header(index, PolyteClusterTriangleWord);
    const uint32 items = ((triangles >> PolyteTriangleCountShift) & PolyteTriangleCountMask) + 1;
    if ((vertices & PolyteVoxels) != 0) {
        cluster.vertexCount = triangles & PolyteOffsetMask;
        cluster.brickCount = items;
        cluster.voxelSize = platform::BitCast<float>(words_[cluster.positionPlace]);
        cluster.voxelRoughness = (vertices & PolyteVoxelRoughness) != 0;
        cluster.voxelCoverage = (vertices & PolyteVoxelCoverage) != 0;
    } else {
        cluster.vertexCount = ((vertices >> PolyteVertexCountShift) & PolyteVertexCountMask) + 1;
        cluster.trianglePlace = triangles & PolyteOffsetMask;
        cluster.triangleCount = items;
    }

    cluster.level = (triangles >> PolyteLevelShift) & PolyteLevelMask;

    const uint32 attributes = Header(index, PolyteClusterAttributeWord);
    cluster.attributePlace = attributes & PolyteOffsetMask;
    cluster.attributeBits = (attributes >> PolyteAttributeBitsShift) & PolyteAttributeBitsMask;

    const uint32 skin = Header(index, PolyteClusterFlagsWord);
    cluster.finest = (skin & PolyteClusterFinest) != 0;
    cluster.skinPlace = (skin >> PolyteSkinPlaceShift) & PolyteOffsetMask;
    cluster.influences = (skin >> PolyteInfluenceCountShift) & PolyteInfluenceCountMask;
    cluster.boneIndexBits = (skin >> PolyteBoneIndexBitsShift) & PolyteBoneBitsMask;
    cluster.boneWeightBits = (skin >> PolyteBoneWeightBitsShift) & PolyteBoneBitsMask;
    cluster.boneCount = triangles >> PolyteBoneCountShift;

    const uint32 precision = Header(index, PolyteClusterPrecisionWord);
    for (uint32 axis = 0; axis < 3; ++axis) {
        cluster.positionMin[axis] =
            static_cast<int32>(Header(index, PolyteClusterPositionMin + axis));
        cluster.positionBits[axis] =
            (precision >> (axis * PolytePositionBitsShift)) & PolytePositionBitsMask;
    }

    cluster.positionPrecision =
        static_cast<int32>((precision >> PolytePrecisionShift) & PolytePrecisionMask) -
        static_cast<int32>(PolytePrecisionBias);
    cluster.normalBits = (precision >> PolyteNormalBitsShift) & PolyteDirectionBitsMask;
    cluster.tangentBits = (precision >> PolyteTangentBitsShift) & PolyteDirectionBitsMask;

    const uint32 colors = Header(index, PolyteClusterColorUvWord);
    for (uint32 channel = 0; channel < 4; ++channel) {
        cluster.colorMin[channel] = (Header(index, PolyteClusterColorMin) >> (channel * 8)) & 255u;
        cluster.colorBits[channel] =
            (colors >> (channel * PolyteColorBitsShift)) & PolyteColorBitsMask;
    }

    cluster.uvInfoPlace = colors >> PolyteUvInfoShift;
    const uint32 sections = Header(index, PolyteClusterSectionWord);
    if ((sections & PolyteSectionTable) != 0) {
        cluster.sectionRangeCount = (sections >> PolyteSectionCountShift) & PolyteSectionCountMask;
    } else {
        const uint32 lengths = Header(index, PolyteClusterSectionLengthWord);
        const uint32 first = lengths & PolyteInlineLengthMask;
        const uint32 second = (lengths >> PolyteInlineLengthShift) & PolyteInlineLengthMask;
        cluster.sectionRangeCount = first >= items ? 1 : first + second >= items ? 2 : 3;
    }

    cluster.lodCenter = Vec3(HeaderFloat(index, PolyteClusterLodSphere),
                             HeaderFloat(index, PolyteClusterLodSphere + 1),
                             HeaderFloat(index, PolyteClusterLodSphere + 2));
    cluster.lodRadius = HeaderFloat(index, PolyteClusterLodSphere + 3);
    cluster.boxCenter = Vec3(HeaderFloat(index, PolyteClusterBoxCenter),
                             HeaderFloat(index, PolyteClusterBoxCenter + 1),
                             HeaderFloat(index, PolyteClusterBoxCenter + 2));
    cluster.boxExtent = Vec3(HeaderFloat(index, PolyteClusterBoxExtent),
                             HeaderFloat(index, PolyteClusterBoxExtent + 1),
                             HeaderFloat(index, PolyteClusterBoxExtent + 2));
    const uint32 errors = Header(index, PolyteClusterErrorWord);
    cluster.lodError = platform::PlatformMath::HalfToFloat(static_cast<uint16>(errors & 0xffffu));
    cluster.edgeLength = platform::PlatformMath::HalfToFloat(static_cast<uint16>(errors >> 16));
    cluster.group = Header(index, PolyteClusterGroupWord);
    return cluster;
}

PolyteSectionRange PolytePageView::SectionRange(uint32 cluster, uint32 range) const noexcept {
    PolyteSectionRange result;
    const uint32 sections = Header(cluster, PolyteClusterSectionWord);
    if ((sections & PolyteSectionTable) != 0) {
        const uint32 entry = words_[(sections & PolyteOffsetMask) + range];
        result.section = entry & PolyteSectionNumberMask;
        result.firstTriangle = (entry >> PolyteSectionFirstShift) & PolyteSectionTriangleMask;
        result.triangleCount = entry >> PolyteSectionLengthShift;
        return result;
    }

    const uint32 lengths = Header(cluster, PolyteClusterSectionLengthWord);
    const uint32 first = lengths & PolyteInlineLengthMask;
    const uint32 second = (lengths >> PolyteInlineLengthShift) & PolyteInlineLengthMask;
    const uint32 total = ((Header(cluster, PolyteClusterTriangleWord) >> PolyteTriangleCountShift) &
                          PolyteTriangleCountMask) +
                         1;
    const uint32 starts[] = {0, first, first + second, total};
    result.section = (sections >> (range * PolyteInlineSectionShift)) & PolyteInlineSectionMask;
    result.firstTriangle = starts[range];
    result.triangleCount = starts[range + 1] - starts[range];
    return result;
}

uint32 PolytePageView::BatchPlace(uint32 cluster, uint32 rangeCount) const noexcept {
    return rangeCount > PolyteInlineSections
               ? Header(cluster, PolyteClusterBatchWord) & PolyteOffsetMask
               : PolytePageHeaderWords + cluster * PolyteClusterWords + PolyteClusterBatchWord;
}

uint32 PolytePageView::BatchCount(uint32 cluster, uint32 range) const noexcept {
    if ((Header(cluster, PolyteClusterVertexWord) & PolyteVoxels) != 0) {
        return 0;
    }

    return Bits(BatchPlace(cluster, Cluster(cluster).sectionRangeCount),
                uint64{range} * PolyteBatchCountBits, PolyteBatchCountBits);
}

PolyteTriangleBatch PolytePageView::Batch(uint32 cluster, uint32 range,
                                          uint32 batch) const noexcept {
    const uint32 rangeCount = Cluster(cluster).sectionRangeCount;
    const uint32 place = BatchPlace(cluster, rangeCount);
    uint64 bit = uint64{math::Max(rangeCount, PolyteInlineSections)} * PolyteBatchCountBits;
    for (uint32 before = 0; before < range; ++before) {
        bit += uint64{BatchCount(cluster, before)} * PolyteBatchTriangleBits;
    }

    PolyteTriangleBatch result;
    result.firstTriangle = SectionRange(cluster, range).firstTriangle;
    for (uint32 index = 0; index <= batch; ++index, bit += PolyteBatchTriangleBits) {
        result.firstTriangle += result.triangleCount;
        result.triangleCount = Bits(place, bit, PolyteBatchTriangleBits) + 1;
    }

    return result;
}

void PolytePageView::Triangle(const PolytePageCluster& cluster, uint32 triangle,
                              uint32 (&vertices)[3]) const noexcept {
    const uint32 code =
        Bits(cluster.trianglePlace, uint64{triangle} * PolyteTriangleBits, PolyteTriangleBits);
    constexpr uint32 DeltaMask = (1u << PolyteTriangleDeltaBits) - 1u;
    vertices[0] = code & ((1u << PolyteTriangleBaseBits) - 1u);
    vertices[1] = vertices[0] + ((code >> PolyteTriangleBaseBits) & DeltaMask);
    vertices[2] = vertices[0] + (code >> (PolyteTriangleBaseBits + PolyteTriangleDeltaBits));
}

PolytePageBrick PolytePageView::Brick(const PolytePageCluster& cluster,
                                      uint32 index) const noexcept {
    const uint32* words =
        words_.Data() + cluster.positionPlace + PolyteBrickHeaderWords + index * PolyteBrickWords;
    PolytePageBrick brick;
    brick.mask = words[0] | (static_cast<uint64>(words[1]) << 32);
    const uint32 places[] = {words[2] & PolyteBrickPlaceMask, words[2] >> PolyteBrickPlaceShift,
                             words[3] & PolyteBrickPlaceMask};
    for (uint32 axis = 0; axis < 3; ++axis) {
        brick.min[axis] =
            static_cast<int32>(static_cast<uint32>(cluster.positionMin[axis]) + places[axis]);
        brick.size[axis] = ((words[3] >> (PolyteBrickSizeShift + axis * PolyteBrickSizeBits)) &
                            PolyteBrickSizeMask) +
                           1;
    }

    brick.firstVoxel = words[3] >> PolyteBrickFirstVoxelShift;
    return brick;
}

Vec3 PolytePageView::Position(const PolytePageCluster& cluster, uint32 vertex) const noexcept {
    const uint32 stride =
        cluster.positionBits[0] + cluster.positionBits[1] + cluster.positionBits[2];
    uint64 bit = uint64{vertex} * stride;
    const float scale = polyte_page_view::GridSpacing(cluster.positionPrecision);
    float result[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const uint32 delta = Bits(cluster.positionPlace, bit, cluster.positionBits[axis]);
        bit += cluster.positionBits[axis];
        const int32 cell =
            static_cast<int32>(static_cast<uint32>(cluster.positionMin[axis]) + delta);
        result[axis] = static_cast<float>(cell) * scale;
    }

    return Vec3(result[0], result[1], result[2]);
}

PolytePageVertex PolytePageView::Attributes(const PolytePageCluster& cluster,
                                            uint32 vertex) const noexcept {
    using namespace polyte_page_view;

    PolytePageVertex result;
    const uint64 start = uint64{vertex} * cluster.attributeBits;
    uint64 bit = start;
    const auto read = [&](uint32 count) noexcept {
        const uint32 value = Bits(cluster.attributePlace, bit, count);
        bit += count;
        return value;
    };
    const uint32 normalCode = read(cluster.normalBits * 2);
    result.normal = DecodePolyteNormal(normalCode, cluster.normalBits);
    if (cluster.tangents) {
        const uint32 angle = read(cluster.tangentBits);
        result.tangent =
            DecodePolyteTangent(angle, normalCode, cluster.normalBits, cluster.tangentBits);
        result.binormalSign = read(1) != 0 ? -1.0f : 1.0f;
    }

    float colors[4] = {};
    for (uint32 channel = 0; channel < 4; ++channel) {
        const uint32 value = cluster.colorMin[channel] + read(cluster.colorBits[channel]);
        colors[channel] = static_cast<float>(value) * ColorScale;
    }

    result.color = Vec4(colors[0], colors[1], colors[2], colors[3]);
    for (uint32 channel = 0; channel < cluster.uvChannels; ++channel) {
        const uint32 place = cluster.uvInfoPlace + channel * PolyteUvInfoWords;
        const uint32 u = words_[place];
        const uint32 v = words_[place + 1];
        bit = start +
              ((u >> PolyteUvPlaceShift) | ((v >> PolyteUvPlaceShift) << PolyteUvPlaceLowBits));
        const uint32 codeU =
            (u & PolyteUvValueMask) + read((u >> PolyteUvBitsShift) & PolyteUvBitsMask);
        const uint32 codeV =
            (v & PolyteUvValueMask) + read((v >> PolyteUvBitsShift) & PolyteUvBitsMask);
        result.uv[channel] = Vec2(DecodePolyteUv(codeU), DecodePolyteUv(codeV));
    }

    // 남은 것은 속성의 끝에 있다.
    bit = start + cluster.attributeBits - (cluster.voxelRoughness ? PolyteVoxelShapeBits : 0) -
          (cluster.voxelCoverage ? PolyteVoxelShapeBits : 0);
    if (cluster.voxelRoughness) {
        result.voxelRoughness = static_cast<uint8>(read(PolyteVoxelShapeBits));
    }

    if (cluster.voxelCoverage) {
        result.voxelCoverage = static_cast<uint8>(read(PolyteVoxelShapeBits));
    }

    return result;
}

uint32 PolytePageView::Bone(const PolytePageCluster& cluster, uint32 index) const noexcept {
    const uint32 word = words_[cluster.skinPlace + index / PolyteBonesPerWord];
    return (word >> (index % PolyteBonesPerWord * PolyteBoneListShift)) & PolyteBoneListMask;
}

PolytePageInfluence PolytePageView::Influence(const PolytePageCluster& cluster, uint32 vertex,
                                              uint32 influence) const noexcept {
    const uint32 stride = cluster.boneIndexBits + cluster.boneWeightBits;
    const uint32 place =
        cluster.skinPlace + (cluster.boneCount + PolyteBonesPerWord - 1) / PolyteBonesPerWord;
    const uint64 bit = (uint64{vertex} * cluster.influences + influence) * stride;
    PolytePageInfluence result;
    result.bone = Bits(place, bit, cluster.boneIndexBits);
    const uint32 total = (1u << cluster.boneWeightBits) - 1u;
    const uint32 weight = Bits(place, bit + cluster.boneIndexBits, cluster.boneWeightBits);
    // 혼자인 영향은 꼭 1이어야 이웃 cluster와 같은 자리로 간다.
    result.weight =
        weight == total ? 1.0f : static_cast<float>(weight) * (1.0f / static_cast<float>(total));
    return result;
}

bool PolytePageView::CheckSkin(uint32 index, uint32 boneCount, bool assembly) const noexcept {
    const PolytePageCluster cluster = Cluster(index);
    if (cluster.influences == 0) {
        return (boneCount == 0 || assembly) && cluster.skinPlace == 0 &&
               cluster.boneIndexBits == 0 && cluster.boneWeightBits == 0 && cluster.boneCount == 0;
    }

    const bool weighted = cluster.influences > 1;
    const uint32 owners = cluster.brickCount != 0 ? cluster.brickCount : cluster.vertexCount;
    const uint32 listWords = (cluster.boneCount + PolyteBonesPerWord - 1) / PolyteBonesPerWord;
    const uint32 stride = cluster.boneIndexBits + cluster.boneWeightBits;
    if (cluster.influences > (cluster.brickCount != 0 ? 1 : PolyteLayoutMaxInfluences) ||
        cluster.boneCount > PolyteLayoutMaxBones ||
        cluster.boneIndexBits > PolyteLayoutMaxBoneIndexBits ||
        cluster.boneWeightBits > PolyteLayoutMaxBoneWeightBits ||
        cluster.boneWeightBits < (weighted ? PolyteLayoutMinBoneWeightBits : 0u) ||
        (!weighted && cluster.boneWeightBits != 0) ||
        !Holds(cluster.skinPlace + listWords, uint64{owners} * cluster.influences * stride)) {
        return false;
    }

    for (uint32 bone = 0; bone < cluster.boneCount; ++bone) {
        if (Bone(cluster, bone) >= boneCount ||
            (bone != 0 && Bone(cluster, bone) <= Bone(cluster, bone - 1))) {
            return false;
        }
    }

    const uint32 total = (1u << cluster.boneWeightBits) - 1u;
    const uint32 first = cluster.skinPlace + listWords;
    uint64 bit = 0;
    for (uint32 owner = 0; owner < owners; ++owner) {
        uint32 sum = 0;
        uint32 last = total;
        for (uint32 influence = 0; influence < cluster.influences; ++influence, bit += stride) {
            const uint32 bone = Bits(first, bit, cluster.boneIndexBits);
            const uint32 weight = Bits(first, bit + cluster.boneIndexBits, cluster.boneWeightBits);
            const bool used = !weighted || weight != 0;
            if (bone >= boneCount || weight > last || (!used && bone != 0)) {
                return false;
            }

            bool listed = !used || cluster.boneCount == 0;
            for (uint32 at = 0; at < cluster.boneCount && !listed; ++at) {
                listed = Bone(cluster, at) == bone;
            }

            if (!listed) {
                return false;
            }

            last = weight;
            sum += weight;
        }

        if (sum != total) {
            return false;
        }
    }

    return true;
}

bool PolytePageView::CheckTriangles(const PolytePageCluster& cluster) const noexcept {
    if (!Holds(cluster.trianglePlace, uint64{cluster.triangleCount} * PolyteTriangleBits)) {
        return false;
    }

    uint32 newest = 0;
    for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
        uint32 vertices[3] = {};
        Triangle(cluster, triangle, vertices);
        const uint32 last = vertices[1] > vertices[2] ? vertices[1] : vertices[2];
        newest = last > newest ? last : newest;
        if (last >= cluster.vertexCount || newest - vertices[0] >= PolyteVertexWindow) {
            return false;
        }
    }

    return true;
}

bool PolytePageView::CheckBatches(uint32 index, const PolytePageCluster& cluster) const noexcept {
    const bool table = cluster.sectionRangeCount > PolyteInlineSections;
    const uint32 place = BatchPlace(index, cluster.sectionRangeCount);
    uint64 bit =
        uint64{math::Max(cluster.sectionRangeCount, PolyteInlineSections)} * PolyteBatchCountBits;
    if (!Holds(place, bit)) {
        return false;
    }

    uint32 batches = 0;
    for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
        batches += Bits(place, uint64{range} * PolyteBatchCountBits, PolyteBatchCountBits);
    }

    const uint64 bits = bit + uint64{batches} * PolyteBatchTriangleBits;
    if (table ? !Holds(place, bits) : bits > PolyteClusterBatchWords * 32) {
        return false;
    }

    uint32 next = 0;
    for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
        const PolyteSectionRange section = SectionRange(index, range);
        const uint32 end = section.firstTriangle + section.triangleCount;
        const uint32 count =
            Bits(place, uint64{range} * PolyteBatchCountBits, PolyteBatchCountBits);
        for (uint32 number = 0; number < count; ++number, bit += PolyteBatchTriangleBits) {
            const uint32 last = next + Bits(place, bit, PolyteBatchTriangleBits) + 1;
            if (last > end) {
                return false;
            }

            uint64 used[PolyteLayoutMaxVertices / 64] = {};
            for (; next < last; ++next) {
                uint32 vertices[3] = {};
                Triangle(cluster, next, vertices);
                for (uint32 corner = 0; corner < 3; ++corner) {
                    used[vertices[corner] / 64] |= uint64{1} << (vertices[corner] % 64);
                }
            }

            uint32 distinct = 0;
            for (const uint64 word : used) {
                distinct += static_cast<uint32>(platform::PlatformMath::PopCount64(word));
            }

            if (distinct > PolyteBatchMaxVertices) {
                return false;
            }
        }

        if (next != end) {
            return false;
        }
    }

    return true;
}

bool PolytePageView::CheckBricks(const PolytePageCluster& cluster) const noexcept {
    using namespace polyte_page_view;

    if (cluster.tangents || cluster.tangentBits != 0 || !IsFinite(cluster.voxelSize) ||
        !(cluster.voxelSize > 0.0f) || cluster.vertexCount > PolyteLayoutMaxVoxels) {
        return false;
    }

    uint32 voxels = 0;
    for (uint32 index = 0; index < cluster.brickCount; ++index) {
        const PolytePageBrick brick = Brick(cluster, index);
        uint32 sizes[3] = {};
        for (uint32 cell = 0; cell < 64; ++cell) {
            if ((brick.mask >> cell & 1) != 0) {
                sizes[0] = math::Max(sizes[0], cell % 4 + 1);
                sizes[1] = math::Max(sizes[1], cell / 4 % 4 + 1);
                sizes[2] = math::Max(sizes[2], cell / 16 + 1);
            }
        }

        // 빈 brick은 크기가 0이라 여기서 걸린다.
        if (sizes[0] != brick.size[0] || sizes[1] != brick.size[1] || sizes[2] != brick.size[2] ||
            brick.firstVoxel != voxels) {
            return false;
        }

        voxels += static_cast<uint32>(platform::PlatformMath::PopCount64(brick.mask));
    }

    return voxels == cluster.vertexCount;
}

bool PolytePageView::CheckCluster(uint32 index, uint32 sectionCount) const noexcept {
    using namespace polyte_page_view;

    // 머리를 풀 때 brick 자료의 첫 word를 읽는다.
    const uint32 firstWord = Header(index, PolyteClusterVertexWord);
    if ((firstWord & PolyteVoxels) != 0 && !Holds(firstWord & PolyteOffsetMask, 32)) {
        return false;
    }

    const PolytePageCluster cluster = Cluster(index);
    const bool voxels = cluster.brickCount != 0;
    if (cluster.uvChannels > PolyteLayoutMaxUvChannels ||
        cluster.normalBits < PolyteMinNormalBits ||
        cluster.tangentBits > PolyteLayoutMaxTangentBits ||
        (cluster.tangents && cluster.tangentBits < PolyteMinTangentBits) ||
        !IsFinite(cluster.lodCenter) || !IsFinite(cluster.lodRadius) ||
        !IsFinite(cluster.lodError) || !IsFinite(cluster.edgeLength) ||
        !IsFinite(cluster.boxCenter) || !IsFinite(cluster.boxExtent) || cluster.lodRadius < 0.0f ||
        cluster.lodError < 0.0f || cluster.edgeLength < 0.0f) {
        return false;
    }

    uint32 positionBits = 0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        // 가장 큰 격자점도 int에 들어야 한다.
        const int64 last = int64{cluster.positionMin[axis]} +
                           (voxels ? int64{PolyteLayoutMaxBrickPlace} + PolyteBrickSizeMask + 1
                                   : (int64{1} << cluster.positionBits[axis]) - 1);
        if (cluster.positionBits[axis] > (voxels ? 0 : PolyteLayoutMaxPositionBits) ||
            last > NumericLimits<int32>::Max()) {
            return false;
        }

        positionBits += cluster.positionBits[axis];
    }

    uint32 attributeBits =
        cluster.normalBits * 2 + (cluster.tangents ? cluster.tangentBits + 1 : 0);
    for (uint32 channel = 0; channel < 4; ++channel) {
        if (cluster.colorBits[channel] > MaxColorBits) {
            return false;
        }

        attributeBits += cluster.colorBits[channel];
    }

    if (!Holds(cluster.uvInfoPlace, uint64{cluster.uvChannels} * PolyteUvInfoWords * 32)) {
        return false;
    }

    for (uint32 channel = 0; channel < cluster.uvChannels; ++channel) {
        const uint32 u = words_[cluster.uvInfoPlace + channel * PolyteUvInfoWords];
        const uint32 v = words_[cluster.uvInfoPlace + channel * PolyteUvInfoWords + 1];
        const uint32 bitsU = (u >> PolyteUvBitsShift) & PolyteUvBitsMask;
        const uint32 bitsV = (v >> PolyteUvBitsShift) & PolyteUvBitsMask;
        const uint32 place =
            (u >> PolyteUvPlaceShift) | ((v >> PolyteUvPlaceShift) << PolyteUvPlaceLowBits);
        if (bitsU > PolyteUvValueBits || bitsV > PolyteUvValueBits || place != attributeBits) {
            return false;
        }

        attributeBits += bitsU + bitsV;
    }

    attributeBits += cluster.voxelRoughness ? PolyteVoxelShapeBits : 0;
    attributeBits += cluster.voxelCoverage ? PolyteVoxelShapeBits : 0;
    const uint64 placeBits =
        voxels ? (PolyteBrickHeaderWords + uint64{cluster.brickCount} * PolyteBrickWords) * 32
               : uint64{cluster.vertexCount} * positionBits;
    if (attributeBits != cluster.attributeBits || !Holds(cluster.positionPlace, placeBits) ||
        !Holds(cluster.attributePlace, uint64{cluster.vertexCount} * attributeBits) ||
        !(voxels ? CheckBricks(cluster) : CheckTriangles(cluster))) {
        return false;
    }

    const uint32 sections = Header(index, PolyteClusterSectionWord);
    if (cluster.sectionRangeCount == 0 ||
        ((sections & PolyteSectionTable) != 0 &&
         !Holds(sections & PolyteOffsetMask, uint64{cluster.sectionRangeCount} * 32))) {
        return false;
    }

    uint32 covered = 0;
    for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
        const PolyteSectionRange found = SectionRange(index, range);
        if (found.section >= sectionCount || found.triangleCount == 0 ||
            found.firstTriangle != covered) {
            return false;
        }

        covered += found.triangleCount;
    }

    return voxels ? covered == cluster.brickCount
                  : covered == cluster.triangleCount && CheckBatches(index, cluster);
}

} // namespace rocks
