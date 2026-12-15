// heightmap 렌더 데이터 시험(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 1–4·7·8, 12.1절 "법선·mip"·
// "렌더 배치", 10.1절 TN1d1).
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/RenderData/TerrainHeightmapSharing.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_render_data_tests_file {

namespace {

constexpr usize TexelBytes = TerrainComponentTexels::BytesPerTexel;
constexpr usize MaxReferenceMips = 9;
constexpr usize MaxReferenceDeltas = 36;

// UE 식 참조 계산(GenerateMipsPS·UpdateCachedBounds를 줄마다 옮김).

// HLSL round(정확히 반이면 짝수 쪽) — 정수 변환으로 따로 구현한다.
float UeRound(float value) noexcept {
    const float truncated = static_cast<float>(static_cast<int64>(value));
    const float lower = value < truncated ? truncated - 1.0f : truncated;
    const float fraction = value - lower;
    if (fraction != 0.5f) {
        return fraction < 0.5f ? lower : lower + 1.0f;
    }

    return (static_cast<int64>(lower) % 2 == 0) ? lower : lower + 1.0f;
}

uint8 UeUnorm(float value) noexcept {
    const float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    return static_cast<uint8>(math::Floor(clamped * 255.0f + 0.5f));
}

constexpr uint32 HeightByteBits = 8;
constexpr uint32 HeightLowMask = 0xFFu;

uint16 ReadTexelHeight(const uint8* texel) noexcept {
    return static_cast<uint16>(
        (static_cast<uint32>(texel[TerrainRenderData::HeightHighByte]) << HeightByteBits) |
        texel[TerrainRenderData::HeightLowByte]);
}

// GenerateMipsPS 한 mip(텍스처 전체 — usf:244–311·426–488). 높이는 정수로 읽어 float 평균을 짝수
// 쪽으로 반올림한다(11.2절), 나머지 channel은 표본 × 가중치를 더해 가중치 합으로 나눈다.
void UeGenerateMip(const uint8* source, int32 sourceWidth, uint8* target, int32 targetWidth,
                   int32 targetHeight, int32 subsectionSize, bool heightmap) noexcept {
    const int32 offsets[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    for (int32 y = 0; y < targetHeight; ++y) {
        for (int32 x = 0; x < targetWidth; ++x) {
            const bool lastMip = subsectionSize == 1;
            const bool minX = x % subsectionSize == 0;
            const bool minY = y % subsectionSize == 0;
            const bool maxX = x % subsectionSize == subsectionSize - 1;
            const bool maxY = y % subsectionSize == subsectionSize - 1;
            const float weights[4] = {((maxX || maxY) && !lastMip) ? 0.0f : 1.0f,
                                      ((minX || maxY) && !lastMip) ? 0.0f : 1.0f,
                                      ((maxX || minY) && !lastMip) ? 0.0f : 1.0f,
                                      ((minX || minY) && !lastMip) ? 0.0f : 1.0f};
            float channels[4] = {};
            float heightSum = 0.0f;
            float total = 0.0f;
            for (int32 sample = 0; sample < 4; ++sample) {
                const uint8* texel =
                    source + (static_cast<usize>(2 * y + offsets[sample][1]) * sourceWidth +
                              static_cast<usize>(2 * x + offsets[sample][0])) *
                                 TexelBytes;
                for (usize channel = 0; channel < TexelBytes; ++channel) {
                    channels[channel] +=
                        static_cast<float>(texel[channel]) / 255.0f * weights[sample];
                }

                heightSum += static_cast<float>(ReadTexelHeight(texel)) * weights[sample];
                total += weights[sample];
            }

            uint8* out =
                target + (static_cast<usize>(y) * targetWidth + static_cast<usize>(x)) * TexelBytes;
            for (usize channel = 0; channel < TexelBytes; ++channel) {
                out[channel] = UeUnorm(channels[channel] / total);
            }

            if (heightmap) {
                const uint32 height = static_cast<uint32>(UeRound(heightSum / total));
                out[TerrainRenderData::HeightHighByte] =
                    static_cast<uint8>(height >> HeightByteBits);
                out[TerrainRenderData::HeightLowByte] = static_cast<uint8>(height & HeightLowMask);
            }
        }
    }
}

// 텍스처(mip 0 채움)의 mip 1 – M − 1을 UE처럼 텍스처 전체에서 만든다.
void UeGenerateTextureMips(Span<uint8> chain, IntVec2 size, int32 subsectionTexels, int32 mipCount,
                           bool heightmap) noexcept {
    for (int32 mip = 1; mip < mipCount; ++mip) {
        const IntVec2 source(size.x >> (mip - 1), size.y >> (mip - 1));
        const IntVec2 target(size.x >> mip, size.y >> mip);
        UeGenerateMip(chain.Data() + TerrainRenderData::TextureMipByteOffset(size, mip - 1),
                      source.x, chain.Data() + TerrainRenderData::TextureMipByteOffset(size, mip),
                      target.x, target.y, subsectionTexels >> mip, heightmap);
    }
}

// FLandscapeComponentDataInterfaceBase::VertexXYToTexelXY(LandscapeDataAccess.h:177–208).
int32 UeVertexToTexel(int32 vertex, int32 subsectionSizeVerts) noexcept {
    int32 subNum = (vertex - 1) / (subsectionSizeVerts - 1);
    int32 sub = (vertex - 1) % (subsectionSizeVerts - 1) + 1;
    if (subNum < 0) {
        subNum = 0;
        sub = 0;
    }

    return subNum * subsectionSizeVerts + sub;
}

struct UeQuadHeightInfo {
    double min = 0.0;
    double max = 0.0;
    double average = 0.0;
};

void UeComputeMaxDelta(const UeQuadHeightInfo& source, const UeQuadHeightInfo& target,
                       double& delta) noexcept {
    delta = math::Max(delta, math::Max(math::Abs(source.min - target.average),
                                       math::Abs(source.max - target.average)));
}

// UpdateCachedBounds(LandscapeEdit.cpp:331–464)와 ComputeMipToMipMaxDeltas(:239–328) 한 스레드판.
Box<double> UeUpdateCachedBounds(const TerrainComponentTexels& texels, Span<const uint8> chain,
                                 SystemAllocator& allocator, double* outDeltas) noexcept {
    const int32 textureSize = texels.ComponentTexels();
    const int32 numSubsections = texels.NumSubsections();
    const int32 relevant = texels.RelevantMipCount();
    Array<UeQuadHeightInfo> infos[MaxReferenceMips] = {
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator)};
    double totalMin = 1.0e300;
    double totalMax = -1.0e300;
    for (int32 mip = 0; mip < relevant; ++mip) {
        const int32 mipTextureSize = textureSize >> mip;
        const int32 mipSubsectionSize = mipTextureSize / numSubsections;
        const int32 stride = mipTextureSize / 2;
        const int32 subsectionVerts = texels.SubsectionTexels() >> mip;
        const uint8* mipData = chain.Data() + texels.MipByteOffset(mip);
        const auto localHeight = [&](int32 vertexX, int32 vertexY) {
            const int32 texelX = UeVertexToTexel(vertexX, subsectionVerts);
            const int32 texelY = UeVertexToTexel(vertexY, subsectionVerts);
            const uint8* texel =
                mipData + (static_cast<usize>(texelY) * mipTextureSize + texelX) * TexelBytes;
            return static_cast<double>(TerrainHeightCodec::ToLocalHeight(ReadTexelHeight(texel)));
        };

        (void)infos[mip].TryResize(static_cast<usize>(stride) * stride);
        for (int32 quad = 0; quad < stride * stride; ++quad) {
            const int32 quadY = quad / stride;
            const int32 quadX = quad - quadY * stride;
            int32 x = quadX * 2;
            int32 y = quadY * 2;
            x -= (x >= mipSubsectionSize) ? 1 : 0;
            y -= (y >= mipSubsectionSize) ? 1 : 0;
            const double vertices[4] = {localHeight(x, y), localHeight(x + 1, y),
                                        localHeight(x, y + 1), localHeight(x + 1, y + 1)};
            UeQuadHeightInfo info;
            info.min =
                math::Min(vertices[0], math::Min(vertices[1], math::Min(vertices[2], vertices[3])));
            info.max =
                math::Max(vertices[0], math::Max(vertices[1], math::Max(vertices[2], vertices[3])));
            info.average = (vertices[0] + vertices[1] + vertices[2] + vertices[3]) / 4.0;
            infos[mip][static_cast<usize>(quad)] = info;
            if (mip == 0) {
                totalMin = math::Min(totalMin, info.min);
                totalMax = math::Max(totalMax, info.max);
            }
        }
    }

    // ComputeMipToMipMaxDeltas: 자리 Σ_{x<s}(R − 1 − x) + (대상 − s − 1).
    usize offset = 0;
    for (int32 source = 0; source < relevant - 1; ++source) {
        const int32 sourceStride = (textureSize >> source) / 2;
        for (int32 quad = 0; quad < sourceStride * sourceStride; ++quad) {
            const UeQuadHeightInfo& sourceInfo = infos[source][static_cast<usize>(quad)];
            const int32 quadX = quad % sourceStride;
            const int32 quadY = quad / sourceStride;
            UeComputeMaxDelta(sourceInfo, sourceInfo, outDeltas[offset]);
            int32 targetStride = sourceStride / 2;
            int32 targetX = quadX / 2;
            int32 targetY = quadY / 2;
            for (int32 target = source + 2; target < relevant; ++target) {
                targetStride /= 2;
                targetX /= 2;
                targetY /= 2;
                const UeQuadHeightInfo& targetInfo =
                    infos[target][static_cast<usize>(targetX + targetY * targetStride)];
                UeComputeMaxDelta(sourceInfo, targetInfo, outDeltas[offset + target - source - 1]);
            }
        }

        offset += static_cast<usize>(relevant - 1 - source);
    }

    const double quads = static_cast<double>(texels.VerticesPerSide() - 1);
    Box<double> box(Vector3<double>(0.0, 0.0, totalMin), Vector3<double>(quads, quads, totalMax));
    if ((box.max.z - box.min.z) * 0.5 == 0.0) {
        box.min.z -= 1.0;
        box.max.z += 1.0;
    }

    return box;
}

// 도우미.

struct RenderTestRandom {
    uint32 state = 0x2545F491u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

TerrainComponentTexels MakeTexels(int32 subsectionSizeQuads, int32 numSubsections) noexcept {
    auto texels = TerrainComponentTexels::Create(subsectionSizeQuads, numSubsections);
    return texels ? texels.Value() : TerrainComponentTexels();
}

// 병합 결과 평면 셋(높이·법선 X·Y)이다.
struct ComponentPlanes {
    Array<uint16> heights;
    Array<uint8> normalX;
    Array<uint8> normalY;

    explicit ComponentPlanes(SystemAllocator& allocator) noexcept
        : heights(allocator), normalX(allocator), normalY(allocator) {
    }

    bool Resize(usize count) noexcept {
        return heights.TryResize(count) && normalX.TryResize(count) && normalY.TryResize(count);
    }
};

// heightRange 안 무작위 높이(작은 범위면 반올림 경계가 자주 생긴다).
void FillRandomPlanes(ComponentPlanes& planes, RenderTestRandom& random,
                      uint32 heightRange) noexcept {
    for (usize index = 0; index < planes.heights.Size(); ++index) {
        planes.heights[index] = static_cast<uint16>(32000 + random.Next() % heightRange);
        planes.normalX[index] = static_cast<uint8>(random.Next());
        planes.normalY[index] = static_cast<uint8>(random.Next());
    }
}

Result<void> BuildChain(const TerrainComponentTexels& texels, const ComponentPlanes& planes,
                        Array<uint8>& chain) noexcept {
    return TerrainRenderData::BuildHeightmapMips(
        texels, Span<const uint16>(planes.heights.Data(), planes.heights.Size()),
        Span<const uint8>(planes.normalX.Data(), planes.normalX.Size()),
        Span<const uint8>(planes.normalY.Data(), planes.normalY.Size()), chain.View());
}

} // namespace

TEST(TerrainTools_ComponentTexelsSizes) {
    const TerrainComponentTexels small = MakeTexels(7, 1);
    CHECK(small.SubsectionTexels() == 8 && small.ComponentTexels() == 8 && small.MipCount() == 4);
    CHECK(small.VerticesPerSide() == 8 && small.VertexCount() == 64);
    CHECK(small.MipChainByteSize() == (64 + 16 + 4 + 1) * TexelBytes);
    CHECK(small.MipByteOffset(2) == (64 + 16) * TexelBytes);
    CHECK(small.RelevantMipCount() == 3 && small.MipToMipMaxDeltaCount() == 3);
    CHECK(small.MipToMipMaxDeltaIndex(0, 1) == 0 && small.MipToMipMaxDeltaIndex(0, 2) == 1 &&
          small.MipToMipMaxDeltaIndex(1, 2) == 2);

    const TerrainComponentTexels split = MakeTexels(63, 2);
    CHECK(split.SubsectionTexels() == 64 && split.ComponentTexels() == 128 &&
          split.MipCount() == 7);
    CHECK(split.VerticesPerSide() == 127 && split.MipTexels(6) == 2 &&
          split.MipSubsectionTexels(6) == 1);
    // R = 6: 원천 0은 5개, 원천 1은 자리 5부터.
    CHECK(split.MipToMipMaxDeltaCount() == 15 && split.MipToMipMaxDeltaIndex(1, 2) == 5 &&
          split.MipToMipMaxDeltaIndex(4, 5) == 14);

    const TerrainComponentTexels large = MakeTexels(255, 1);
    CHECK(large.ComponentTexels() == 256 && large.MipCount() == 9);

    for (const int32 quads : {0, 6, 8, 64, 256}) {
        auto invalid = TerrainComponentTexels::Create(quads, 1);
        CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    }

    for (const int32 subsections : {0, 3}) {
        auto invalid = TerrainComponentTexels::Create(63, subsections);
        CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    }
}

// texel k · S + i ← 정점 k · subsectionSizeQuads + i, byte 순서 B·G·R·A(규칙 1).
TEST(TerrainTools_HeightmapTexelLayout) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 2); // S 8, T 16, 정점 15
    ComponentPlanes planes(allocator);
    REQUIRE(planes.Resize(texels.VertexCount()));
    for (usize vertex = 0; vertex < texels.VertexCount(); ++vertex) {
        planes.heights[vertex] = static_cast<uint16>(0x1000 + vertex);
        planes.normalX[vertex] = static_cast<uint8>(vertex % 251);
        planes.normalY[vertex] = static_cast<uint8>(255 - vertex % 251);
    }

    Array<uint8> chain(allocator);
    REQUIRE(chain.TryResize(texels.MipChainByteSize()));
    REQUIRE(BuildChain(texels, planes, chain));
    const auto texelVertex = [&](int32 x, int32 y) {
        const uint8* texel = chain.Data() + (static_cast<usize>(y) * 16 + x) * TexelBytes;
        return static_cast<usize>(ReadTexelHeight(texel) - 0x1000);
    };

    // 행 0: texel 7과 8은 모두 정점 7(subsection 경계 중복), texel 15는 정점 14.
    CHECK(texelVertex(0, 0) == 0 && texelVertex(7, 0) == 7 && texelVertex(8, 0) == 7);
    CHECK(texelVertex(9, 0) == 8 && texelVertex(15, 0) == 14);
    // 열 방향도 같다: texel (0, 8)은 정점 (0, 7).
    CHECK(texelVertex(0, 8) == 7 * 15 && texelVertex(15, 15) == 14 * 15 + 14);

    const uint8* texel = chain.Data() + (static_cast<usize>(9) * 16 + 9) * TexelBytes;
    const usize vertex = 8 * 15 + 8;
    CHECK(texel[TerrainRenderData::NormalXByte] == planes.normalX[vertex]);
    CHECK(texel[TerrainRenderData::NormalYByte] == planes.normalY[vertex]);
    CHECK(texel[TerrainRenderData::HeightHighByte] == (planes.heights[vertex] >> HeightByteBits));
    CHECK(texel[TerrainRenderData::HeightLowByte] == (planes.heights[vertex] & HeightLowMask));

    // weightmap channel byte 자리(UE ChannelOffsets).
    CHECK(TerrainRenderData::WeightChannelByte(0) == 2 &&
          TerrainRenderData::WeightChannelByte(1) == 1 &&
          TerrainRenderData::WeightChannelByte(2) == 0 &&
          TerrainRenderData::WeightChannelByte(3) == 3);
}

// mip 경계 규칙과 높이 짝수 쪽 반올림을 손 계산 값으로 본다(S = 8, subsection 하나).
TEST(TerrainTools_HeightmapMipRules) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    ComponentPlanes planes(allocator);
    REQUIRE(planes.Resize(texels.VertexCount()));
    // 행 0: 높이 1·2·2·3·5·6·7·9, 나머지 행은 100. 법선 X는 (2, 0)만 255이고 나머지는 0이다.
    for (usize vertex = 0; vertex < texels.VertexCount(); ++vertex) {
        planes.heights[vertex] = 100;
        planes.normalX[vertex] = 0;
        planes.normalY[vertex] = 0;
    }

    const uint16 row0[8] = {1, 2, 2, 3, 5, 6, 7, 9};
    for (usize x = 0; x < 8; ++x) {
        planes.heights[x] = row0[x];
    }

    planes.normalX[2] = 255;
    planes.normalX[3] = 0;
    Array<uint8> chain(allocator);
    REQUIRE(chain.TryResize(texels.MipChainByteSize()));
    REQUIRE(BuildChain(texels, planes, chain));
    const uint8* mip1 = chain.Data() + texels.MipByteOffset(1);
    const auto mip1Height = [&](int32 x, int32 y) {
        return ReadTexelHeight(mip1 + (static_cast<usize>(y) * 4 + x) * TexelBytes);
    };

    // (0, 0): 경계 모서리 — 원천 (0, 0) 하나. (1, 0): 위 경계 — (2, 0)·(3, 0) 평균 2.5 → 2(짝수).
    // (2, 0): (4, 0)·(5, 0) 평균 5.5 → 6. (3, 0): 오른쪽 위 모서리 — 원천 (7, 0) 하나 = 9.
    CHECK(mip1Height(0, 0) == 1 && mip1Height(1, 0) == 2 && mip1Height(2, 0) == 6 &&
          mip1Height(3, 0) == 9);
    // (1, 1): 안쪽 — 넷 모두 100.
    CHECK(mip1Height(1, 1) == 100);
    // 법선 X (1, 0): (255 / 255 + 0) / 2 = 0.5 → floor(127.5 + 0.5) = 128.
    CHECK(mip1[(0 * 4 + 1) * TexelBytes + TerrainRenderData::NormalXByte] == 128);

    // 마지막 mip(1 texel)은 mip 2의 넷 모두를 평균한다.
    const uint8* mip2 = chain.Data() + texels.MipByteOffset(2);
    uint32 sum = 0;
    for (int32 index = 0; index < 4; ++index) {
        sum += ReadTexelHeight(mip2 + static_cast<usize>(index) * TexelBytes);
    }

    const uint8* mip3 = chain.Data() + texels.MipByteOffset(3);
    const uint32 expected = static_cast<uint32>(UeRound(static_cast<float>(sum) / 4.0f));
    CHECK(ReadTexelHeight(mip3) == expected);
}

// component 둘을 한 텍스처에 놓고 UE처럼 텍스처 전체에서 만든 mip과 component별 mip이 같다.
TEST(TerrainTools_HeightmapMipsMatchReference) {
    SystemAllocator allocator;
    RenderTestRandom random;
    const int32 sizes[][2] = {{7, 1}, {7, 2}, {15, 2}, {31, 1}, {63, 1}};
    for (const auto& size : sizes) {
        const TerrainComponentTexels texels = MakeTexels(size[0], size[1]);
        const int32 side = texels.ComponentTexels();
        const IntVec2 textureSize(side * 2, side);
        const usize textureBytes =
            TerrainRenderData::TextureMipChainByteSize(textureSize, texels.MipCount());
        Array<uint8> texture(allocator);
        Array<uint8> reference(allocator);
        REQUIRE(texture.TryResize(textureBytes) && reference.TryResize(textureBytes));
        for (const uint32 heightRange : {3u, 1000u}) {
            for (int32 component = 0; component < 2; ++component) {
                ComponentPlanes planes(allocator);
                REQUIRE(planes.Resize(texels.VertexCount()));
                FillRandomPlanes(planes, random, heightRange);
                Array<uint8> chain(allocator);
                REQUIRE(chain.TryResize(texels.MipChainByteSize()));
                REQUIRE(BuildChain(texels, planes, chain));
                TerrainHeightmapPlacement placement;
                placement.texelOffset = IntVec2(component * side, 0);
                REQUIRE(TerrainRenderData::CopyComponentMips(
                    texels, Span<const uint8>(chain.Data(), chain.Size()), placement, textureSize,
                    texture.View()));
            }

            // 참조: mip 0만 가져와 텍스처 전체에서 mip을 만든다.
            const usize mip0Bytes = TerrainRenderData::TextureMipByteOffset(textureSize, 1);
            for (usize index = 0; index < textureBytes; ++index) {
                reference[index] = index < mip0Bytes ? texture[index] : uint8{0};
            }

            UeGenerateTextureMips(reference.View(), textureSize, texels.SubsectionTexels(),
                                  texels.MipCount(), true);
            for (usize index = 0; index < textureBytes; ++index) {
                if (texture[index] != reference[index]) {
                    CHECK(texture[index] == reference[index]);
                    return;
                }
            }
        }
    }
}

// weightmap mip: channel 넷 모두 UE float 식(규칙 3).
TEST(TerrainTools_WeightmapMipsMatchReference) {
    SystemAllocator allocator;
    RenderTestRandom random;
    const int32 sizes[][2] = {{7, 1}, {15, 2}, {63, 2}};
    for (const auto& size : sizes) {
        const TerrainComponentTexels texels = MakeTexels(size[0], size[1]);
        Array<uint8> chain(allocator);
        Array<uint8> reference(allocator);
        REQUIRE(chain.TryResize(texels.MipChainByteSize()) &&
                reference.TryResize(texels.MipChainByteSize()));
        for (usize index = 0; index < chain.Size(); ++index) {
            chain[index] =
                index < texels.MipByteSize(0) ? static_cast<uint8>(random.Next()) : uint8{0};
            reference[index] = chain[index];
        }

        REQUIRE(TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap, chain.View()));
        const IntVec2 square(texels.ComponentTexels(), texels.ComponentTexels());
        UeGenerateTextureMips(reference.View(), square, texels.SubsectionTexels(),
                              texels.MipCount(), false);
        for (usize index = 0; index < chain.Size(); ++index) {
            if (chain[index] != reference[index]) {
                CHECK(chain[index] == reference[index]);
                return;
            }
        }
    }
}

// cachedLocalBox·mipToMipMaxDeltas가 UE 식(정점 좌표로 읽는 원래 구현)과 bit까지 같다.
TEST(TerrainTools_HeightBoundsMatchReference) {
    SystemAllocator allocator;
    RenderTestRandom random;
    const int32 sizes[][2] = {{7, 1}, {7, 2}, {31, 2}, {63, 1}, {127, 2}};
    for (const auto& size : sizes) {
        const TerrainComponentTexels texels = MakeTexels(size[0], size[1]);
        for (const uint32 heightRange : {1u, 5u, 4000u}) {
            ComponentPlanes planes(allocator);
            REQUIRE(planes.Resize(texels.VertexCount()));
            FillRandomPlanes(planes, random, heightRange);
            Array<uint8> chain(allocator);
            REQUIRE(chain.TryResize(texels.MipChainByteSize()));
            REQUIRE(BuildChain(texels, planes, chain));
            Array<double> deltas(allocator);
            REQUIRE(deltas.TryResize(texels.MipToMipMaxDeltaCount()));
            auto box = TerrainRenderData::ComputeHeightBounds(
                texels, Span<const uint8>(chain.Data(), chain.Size()), deltas.View());
            REQUIRE(box);
            double expectedDeltas[MaxReferenceDeltas] = {};
            REQUIRE(texels.MipToMipMaxDeltaCount() <= MaxReferenceDeltas);
            const Box<double> expected = UeUpdateCachedBounds(
                texels, Span<const uint8>(chain.Data(), chain.Size()), allocator, expectedDeltas);
            CHECK(box.Value().min.x == expected.min.x && box.Value().min.y == expected.min.y &&
                  box.Value().min.z == expected.min.z);
            CHECK(box.Value().max.x == expected.max.x && box.Value().max.y == expected.max.y &&
                  box.Value().max.z == expected.max.z);
            for (usize index = 0; index < deltas.Size(); ++index) {
                CHECK(deltas[index] == expectedDeltas[index]);
            }

            // 높이가 모두 같으면(범위 1) Z는 ±1이다.
            if (heightRange == 1) {
                const double flat = static_cast<double>(TerrainHeightCodec::ToLocalHeight(32000));
                CHECK(box.Value().min.z == flat - 1.0 && box.Value().max.z == flat + 1.0);
                for (const double delta : deltas) {
                    CHECK(delta == 0.0);
                }
            }
        }
    }
}

// 한 변 component 수 K = min(512 / T, 32), 텍스처 크기·자리·scale bias(규칙 4).
TEST(TerrainTools_HeightmapSharingTable) {
    const int32 cases[][3] = {{7, 1, 32}, {15, 1, 32}, {15, 2, 16}, {31, 2, 8},
                              {63, 1, 8}, {63, 2, 4},  {127, 2, 2}, {255, 2, 1}};
    for (const auto& item : cases) {
        auto sharing = TerrainHeightmapSharing::Create(MakeTexels(item[0], item[1]), 1, 1);
        REQUIRE(sharing);
        CHECK(sharing.Value().ComponentsPerTexture() == item[2]);
    }

    // 64 texel component 10 × 3: 열 둘(8개·2개), 행 하나.
    auto sharing = TerrainHeightmapSharing::Create(MakeTexels(63, 1), 10, 3);
    REQUIRE(sharing);
    CHECK(sharing.Value().TexturesX() == 2 && sharing.Value().TexturesY() == 1 &&
          sharing.Value().TextureCount() == 2);
    CHECK(sharing.Value().TextureSize(0) == IntVec2(512, 256));
    CHECK(sharing.Value().TextureSize(1) == IntVec2(128, 256));
    auto placement = sharing.Value().Place(IntVec2(9, 2));
    REQUIRE(placement);
    CHECK(placement.Value().textureIndex == 1 && placement.Value().texelOffset == IntVec2(64, 128));
    CHECK(placement.Value().scaleBias.x == 1.0f / 128.0f &&
          placement.Value().scaleBias.y == 1.0f / 256.0f && placement.Value().scaleBias.z == 0.5f &&
          placement.Value().scaleBias.w == 0.5f);
    auto first = sharing.Value().Place(IntVec2(7, 0));
    REQUIRE(first);
    CHECK(first.Value().textureIndex == 0 && first.Value().texelOffset == IntVec2(448, 0));

    // 8 texel component 256 × 256: 텍스처 8 × 8장, 모두 256 × 256.
    auto dense = TerrainHeightmapSharing::Create(MakeTexels(7, 1), 256, 256);
    REQUIRE(dense);
    CHECK(dense.Value().TextureCount() == 64 && dense.Value().TextureSize(63) == IntVec2(256, 256));
    auto last = dense.Value().Place(IntVec2(255, 255));
    REQUIRE(last);
    CHECK(last.Value().textureIndex == 63 && last.Value().texelOffset == IntVec2(248, 248));

    // 격자 밖·잘못된 격자 크기.
    for (const IntVec2 coord : {IntVec2(10, 0), IntVec2(0, 3), IntVec2(-1, 0)}) {
        auto outside = sharing.Value().Place(coord);
        CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
    }

    for (const IntVec2 grid : {IntVec2(0, 1), IntVec2(1, 257), IntVec2(-2, 4)}) {
        auto invalid = TerrainHeightmapSharing::Create(MakeTexels(63, 1), grid.x, grid.y);
        CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    }

    auto noTexels = TerrainHeightmapSharing::Create(TerrainComponentTexels(), 1, 1);
    CHECK(!noTexels && noTexels.Error() == ErrorCode::InvalidArgument);
}

// component 영역만 mip마다 offset >> mip에 쓰고 다른 byte는 그대로 둔다.
TEST(TerrainTools_CopyComponentMipsPlacesRegions) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1); // T 8, M 4
    Array<uint8> component(allocator);
    REQUIRE(component.TryResize(texels.MipChainByteSize()));
    for (usize index = 0; index < component.Size(); ++index) {
        component[index] = static_cast<uint8>(index % 250 + 1);
    }

    const IntVec2 textureSize(16, 8);
    Array<uint8> texture(allocator);
    REQUIRE(texture.TryResize(TerrainRenderData::TextureMipChainByteSize(textureSize, 4)));
    for (uint8& value : texture) {
        value = 0xAB;
    }

    TerrainHeightmapPlacement placement;
    placement.texelOffset = IntVec2(8, 0);
    REQUIRE(TerrainRenderData::CopyComponentMips(
        texels, Span<const uint8>(component.Data(), component.Size()), placement, textureSize,
        texture.View()));
    for (int32 mip = 0; mip < 4; ++mip) {
        const int32 width = textureSize.x >> mip;
        const int32 height = textureSize.y >> mip;
        const int32 mipSide = texels.MipTexels(mip);
        const uint8* mipData =
            texture.Data() + TerrainRenderData::TextureMipByteOffset(textureSize, mip);
        const uint8* source = component.Data() + texels.MipByteOffset(mip);
        for (int32 y = 0; y < height; ++y) {
            for (int32 x = 0; x < width; ++x) {
                const int32 localX = x - (8 >> mip);
                const bool inside = localX >= 0 && localX < mipSide && y < mipSide;
                for (usize channel = 0; channel < TexelBytes; ++channel) {
                    const uint8 actual =
                        mipData[(static_cast<usize>(y) * width + x) * TexelBytes + channel];
                    const uint8 wanted =
                        inside ? source[(static_cast<usize>(y) * mipSide + localX) * TexelBytes +
                                        channel]
                               : uint8{0xAB};
                    if (actual != wanted) {
                        CHECK(actual == wanted);
                        return;
                    }
                }
            }
        }
    }
}

TEST(TerrainTools_RenderDataRejectInvalidArguments) {
    SystemAllocator allocator;
    RenderTestRandom random;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    ComponentPlanes planes(allocator);
    REQUIRE(planes.Resize(texels.VertexCount()));
    FillRandomPlanes(planes, random, 100);
    Array<uint8> chain(allocator);
    REQUIRE(chain.TryResize(texels.MipChainByteSize()));
    for (uint8& value : chain) {
        value = 0x5A;
    }

    const auto expectInvalid = [&](auto result) {
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
    };
    const auto chainUntouched = [&]() {
        for (const uint8 value : chain) {
            if (value != 0x5A) {
                return false;
            }
        }

        return true;
    };

    const Span<const uint16> heights(planes.heights.Data(), planes.heights.Size());
    const Span<const uint8> normalX(planes.normalX.Data(), planes.normalX.Size());
    const Span<const uint8> normalY(planes.normalY.Data(), planes.normalY.Size());
    // 평면 길이·사슬 길이·무효 texels.
    expectInvalid(TerrainRenderData::BuildHeightmapMips(texels, heights.Mid(1), normalX, normalY,
                                                        chain.View()));
    expectInvalid(TerrainRenderData::BuildHeightmapMips(texels, heights, normalX.Mid(1), normalY,
                                                        chain.View()));
    expectInvalid(TerrainRenderData::BuildHeightmapMips(texels, heights, normalX, normalY.Mid(1),
                                                        chain.View()));
    expectInvalid(TerrainRenderData::BuildHeightmapMips(texels, heights, normalX, normalY,
                                                        chain.View().Mid(1)));
    expectInvalid(TerrainRenderData::BuildHeightmapMips(TerrainComponentTexels(), heights, normalX,
                                                        normalY, chain.View()));
    CHECK(chainUntouched());

    expectInvalid(
        TerrainRenderData::GenerateMips(texels, static_cast<TerrainMipKind>(2), chain.View()));
    expectInvalid(
        TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap, chain.View().Mid(4)));
    CHECK(chainUntouched());

    // mipToMipMaxDeltas 길이.
    double deltas[4] = {7.0, 7.0, 7.0, 7.0};
    expectInvalid(TerrainRenderData::ComputeHeightBounds(
        texels, Span<const uint8>(chain.Data(), chain.Size()), Span<double>(deltas, 2)));
    expectInvalid(TerrainRenderData::ComputeHeightBounds(
        texels, Span<const uint8>(chain.Data(), chain.Size() - 1), Span<double>(deltas, 3)));
    CHECK(deltas[0] == 7.0 && deltas[1] == 7.0 && deltas[2] == 7.0);

    // 텍스처 크기·자리·사슬 길이.
    const Span<const uint8> component(chain.Data(), chain.Size());
    Array<uint8> texture(allocator);
    REQUIRE(texture.TryResize(TerrainRenderData::TextureMipChainByteSize(IntVec2(16, 8), 4)));
    for (uint8& value : texture) {
        value = 0x11;
    }

    TerrainHeightmapPlacement placement;
    placement.texelOffset = IntVec2(4, 0); // T(8)의 배수가 아님
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View()));
    placement.texelOffset = IntVec2(16, 0); // 텍스처 밖
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View()));
    placement.texelOffset = IntVec2(0, -8);
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View()));
    placement.texelOffset = IntVec2(0, 0);
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(24, 8),
                                                       texture.View()));
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View().Mid(4)));
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component.Mid(1), placement,
                                                       IntVec2(16, 8), texture.View()));
    for (const uint8 value : texture) {
        if (value != 0x11) {
            CHECK(value == 0x11);
            break;
        }
    }
}

} // namespace rocks::test::terrain_render_data_tests_file
