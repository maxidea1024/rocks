// heightmap 렌더 데이터 시험(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 1–4·7·8, 12.1절 "법선·mip"·
// "렌더 배치", 10.1절 TN1d1).
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TerrainTools/RenderData/TerrainHeightmapSharing.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_render_data_tests_file {

namespace {

constexpr usize TexelBytes = TerrainComponentTexels::BytesPerTexel;
constexpr usize MaxReferenceMips = 9;
constexpr usize MaxReferenceDeltas = 36;
constexpr uint32 HeightByteBits = 8;
constexpr uint32 HeightLowMask = 0xFFu;

// UE 식 참조 계산. 구현과 같은 실수를 하지 않도록 구현의 도우미(terrain_shader_math·
// TerrainHeightCodec)를 쓰지 않고 UE 원문을 줄마다 옮긴다. 줄 끝 주석이 옮긴 UE 줄이다.
//   H = Shaders/Private/Landscape/LandscapeEditLayersHeightmaps.usf
//   W = Shaders/Private/Landscape/LandscapeEditLayersWeightmaps.usf
//   C = Shaders/Private/Landscape/LandscapeCommon.ush
//   E = Source/Runtime/Landscape/Private/LandscapeEdit.cpp
//   A = Source/Runtime/Landscape/Public/LandscapeDataAccess.h
//   U = Source/Runtime/Landscape/Private/LandscapeUtilsPrivate.cpp

constexpr float UeUnormMax = 255.0f;
constexpr float UeMaxPackedHeight = 65535.0f;
constexpr float UeHeightHighScale = 256.0f;
constexpr float UeMidValue = 32768.0f;     // A:27
constexpr float UeZScale = 1.0f / 128.0f;  // A:13
constexpr double UeQuadVertexCount = 4.0;  // E:186
constexpr double UeFlatBoundsExpand = 1.0; // E:456

// HLSL round(DXIL Round_ne — 정확히 반이면 짝수 쪽).
float UeRound(float value) noexcept {
    const float truncated = static_cast<float>(static_cast<int64>(value));
    const float lower = value < truncated ? truncated - 1.0f : truncated;
    const float fraction = value - lower;
    if (fraction != 0.5f) {
        return fraction < 0.5f ? lower : lower + 1.0f;
    }

    return (static_cast<int64>(lower) % 2 == 0) ? lower : lower + 1.0f;
}

// D3D float → UNORM 8 bit render target 쓰기.
uint8 UeUnorm(float value) noexcept {
    const float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    return static_cast<uint8>(math::Floor(clamped * UeUnormMax + 0.5f));
}

// HLSL Load가 unorm 8 bit texel에서 읽는 값.
float UeLoadUnorm(uint8 value) noexcept {
    return static_cast<float>(value) / UeUnormMax;
}

uint16 ReadTexelHeight(const uint8* texel) noexcept {
    return static_cast<uint16>(
        (static_cast<uint32>(texel[TerrainRenderData::HeightHighByte]) << HeightByteBits) |
        texel[TerrainRenderData::HeightLowByte]);
}

// GetLocalHeight(A:30–33).
float UeGetLocalHeight(uint16 height) noexcept {
    return (static_cast<float>(height) - UeMidValue) * UeZScale; // A:32
}

// 높이 표본 읽기: Integer는 Rocks 규칙(11.2절 — 16 bit 정수 그대로), UeFloat는 UE UnpackHeight.
enum class UeHeightRead : uint8 {
    Integer,
    UeFloat,
};

// UnpackHeight(C:33–41).
float UeUnpackHeight(const uint8* texel) noexcept {
    const float r = UeLoadUnorm(texel[TerrainRenderData::HeightHighByte]);
    const float g = UeLoadUnorm(texel[TerrainRenderData::HeightLowByte]);
    return (r * UeHeightHighScale + g) * UeUnormMax; // C:40
}

// GenerateMipsPS 한 mip(H:244–311, W:426–488). 높이 읽기만 heightRead로 고른다.
void UeGenerateMip(const uint8* source, int32 sourceWidth, uint8* target, int32 targetWidth,
                   int32 targetHeight, int32 subsectionSize, bool heightmap,
                   UeHeightRead heightRead) noexcept {
    const int32 offsets[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}}; // H:250–253, W:432–435
    for (int32 y = 0; y < targetHeight; ++y) {
        for (int32 x = 0; x < targetWidth; ++x) {
            const bool lastMip = subsectionSize == 1;                              // H:281, W:463
            const int32 relativeX = x % subsectionSize;                            // H:283, W:465
            const int32 relativeY = y % subsectionSize;                            // H:283, W:465
            const bool minX = relativeX == 0;                                      // H:284, W:466
            const bool minY = relativeY == 0;                                      // H:284, W:466
            const bool maxX = relativeX == subsectionSize - 1;                     // H:285, W:467
            const bool maxY = relativeY == subsectionSize - 1;                     // H:285, W:467
            const float weights[4] = {((maxX || maxY) && !lastMip) ? 0.0f : 1.0f,  // H:290, W:472
                                      ((minX || maxY) && !lastMip) ? 0.0f : 1.0f,  // H:291, W:473
                                      ((maxX || minY) && !lastMip) ? 0.0f : 1.0f,  // H:292, W:474
                                      ((minX || minY) && !lastMip) ? 0.0f : 1.0f}; // H:293, W:475
            float channels[4] = {};                                                // H:297, W:479
            float heightSum = 0.0f;
            float total = 0.0f;
            for (int32 sample = 0; sample < 4; ++sample) {
                const uint8* texel =
                    source + (static_cast<usize>(2 * y + offsets[sample][1]) * sourceWidth +
                              static_cast<usize>(2 * x + offsets[sample][0])) *
                                 TexelBytes; // H:250–253, W:432–435
                for (usize channel = 0; channel < TexelBytes; ++channel) {
                    // H:304(zw), W:484
                    channels[channel] += UeLoadUnorm(texel[channel]) * weights[sample];
                }

                const float height = heightRead == UeHeightRead::Integer
                                         ? static_cast<float>(ReadTexelHeight(texel))
                                         : UeUnpackHeight(texel);
                heightSum += height * weights[sample]; // H:304(x)
                total += weights[sample];              // H:305, W:485
            }

            uint8* out =
                target + (static_cast<usize>(y) * targetWidth + static_cast<usize>(x)) * TexelBytes;
            for (usize channel = 0; channel < TexelBytes; ++channel) {
                out[channel] = UeUnorm(channels[channel] / total); // H:307·310, W:487
            }

            if (heightmap) {
                // H:307·309, C:29
                const float packed =
                    math::Clamp(UeRound(heightSum / total), 0.0f, UeMaxPackedHeight);
                const uint32 height = static_cast<uint32>(packed); // C:29
                out[TerrainRenderData::HeightHighByte] =
                    static_cast<uint8>(height >> HeightByteBits); // C:30
                out[TerrainRenderData::HeightLowByte] =
                    static_cast<uint8>(height & HeightLowMask); // C:30
            }
        }
    }
}

// 텍스처(mip 0 채움)의 mip 1 – M − 1을 UE처럼 텍스처 전체에서 만든다(높이는 Rocks 정수 규칙 —
// 11.2절. UE float 경로와의 차이는 TerrainTools_HeightmapMipsVersusUeFloatPath가 본다).
void UeGenerateTextureMips(Span<uint8> chain, IntVec2 size, int32 subsectionTexels, int32 mipCount,
                           bool heightmap) noexcept {
    for (int32 mip = 1; mip < mipCount; ++mip) {
        const IntVec2 source(size.x >> (mip - 1), size.y >> (mip - 1));
        const IntVec2 target(size.x >> mip, size.y >> mip);
        UeGenerateMip(chain.Data() + TerrainRenderData::TextureMipByteOffset(size, mip - 1),
                      source.x, chain.Data() + TerrainRenderData::TextureMipByteOffset(size, mip),
                      target.x, target.y, subsectionTexels >> mip, heightmap,
                      UeHeightRead::Integer);
    }
}

// VertexXYToTexelXY 한 축(A:177–208 — ComponentXYToSubsectionXY를 합침).
int32 UeVertexToTexel(int32 vertex, int32 subsectionSizeVerts) noexcept {
    int32 subNum = (vertex - 1) / (subsectionSizeVerts - 1);  // A:181
    int32 sub = (vertex - 1) % (subsectionSizeVerts - 1) + 1; // A:183
    if (subNum < 0) {                                         // A:188
        subNum = 0;                                           // A:190
        sub = 0;                                              // A:191
    }

    return subNum * subsectionSizeVerts + sub; // A:206
}

// FQuadHeightInfo(E:179–191).
struct UeQuadHeightInfo {
    double min = 0.0;
    double max = 0.0;
    double average = 0.0;
};

// ComputeMaxDelta(E:231–237).
void UeComputeMaxDelta(const UeQuadHeightInfo& source, const UeQuadHeightInfo& target,
                       double& delta) noexcept {
    delta = math::Max(delta, math::Max(math::Abs(source.min - target.average),   // E:233–235
                                       math::Abs(source.max - target.average))); // E:236
}

// UpdateCachedBounds(E:331–464)와 ComputeMipToMipMaxDeltas(E:239–328) 한 스레드판.
Box<double> UeUpdateCachedBounds(const TerrainComponentTexels& texels, Span<const uint8> chain,
                                 SystemAllocator& allocator, double* outDeltas) noexcept {
    const int32 textureSize = texels.ComponentTexels(); // E:361
    const int32 numSubsections = texels.NumSubsections();
    const int32 relevant = texels.RelevantMipCount(); // E:365
    Array<UeQuadHeightInfo> infos[MaxReferenceMips] = {
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator), Array<UeQuadHeightInfo>(allocator),
        Array<UeQuadHeightInfo>(allocator)};
    double totalMin = 1.0e300;                                           // E:376
    double totalMax = -1.0e300;                                          // E:377
    for (int32 mip = 0; mip < relevant; ++mip) {                         // E:394
        const int32 mipTextureSize = textureSize >> mip;                 // E:399
        const int32 mipSubsectionSize = mipTextureSize / numSubsections; // E:400
        const int32 stride = mipTextureSize / 2;                         // E:401
        // E:396 — mip의 FLandscapeComponentDataInterface(subsection 정점 수 = S >> mip).
        const int32 subsectionVerts = texels.SubsectionTexels() >> mip;
        const uint8* mipData = chain.Data() + texels.MipByteOffset(mip);
        const auto localHeight = [&](int32 vertexX, int32 vertexY) {
            const int32 texelX = UeVertexToTexel(vertexX, subsectionVerts);
            const int32 texelY = UeVertexToTexel(vertexY, subsectionVerts);
            const uint8* texel =
                mipData + (static_cast<usize>(texelY) * mipTextureSize + texelX) * TexelBytes;
            return static_cast<double>(UeGetLocalHeight(ReadTexelHeight(texel)));
        };

        if (!infos[mip].TryResize(static_cast<usize>(stride) * stride)) {
            return Box<double>(Vector3<double>(), Vector3<double>());
        }

        for (int32 quad = 0; quad < stride * stride; ++quad) {
            const int32 quadY = quad / stride;                      // E:409
            const int32 quadX = quad - quadY * stride;              // E:410
            int32 x = quadX * 2;                                    // E:411
            int32 y = quadY * 2;                                    // E:412
            x -= (x >= mipSubsectionSize) ? 1 : 0;                  // E:415
            y -= (y >= mipSubsectionSize) ? 1 : 0;                  // E:416
            const double vertices[4] = {localHeight(x, y),          // E:418
                                        localHeight(x + 1, y),      // E:419
                                        localHeight(x, y + 1),      // E:420
                                        localHeight(x + 1, y + 1)}; // E:421
            UeQuadHeightInfo info;
            info.min = math::Min(
                vertices[0], math::Min(vertices[1], math::Min(vertices[2], vertices[3]))); // E:184
            info.max = math::Max(
                vertices[0], math::Max(vertices[1], math::Max(vertices[2], vertices[3]))); // E:185
            info.average = (vertices[0] + vertices[1] + vertices[2] + vertices[3]) /
                           UeQuadVertexCount;             // E:186
            infos[mip][static_cast<usize>(quad)] = info;  // E:423
            if (mip == 0) {                               // E:425
                totalMin = math::Min(totalMin, info.min); // E:427
                totalMax = math::Max(totalMax, info.max); // E:428
            }
        }
    }

    // ComputeMipToMipMaxDeltas(E:274–311). 원천 mip 자리는 U:33–63(Σ_{x<s}(R − 1 − x)).
    usize offset = 0;
    for (int32 source = 0; source < relevant - 1; ++source) {   // E:274
        const int32 sourceStride = (textureSize >> source) / 2; // E:278
        for (int32 quad = 0; quad < sourceStride * sourceStride; ++quad) {
            const UeQuadHeightInfo& sourceInfo = infos[source][static_cast<usize>(quad)];
            const int32 quadX = quad % sourceStride;                       // E:291
            const int32 quadY = quad / sourceStride;                       // E:291
            UeComputeMaxDelta(sourceInfo, sourceInfo, outDeltas[offset]);  // E:297
            int32 targetStride = sourceStride / 2;                         // E:295
            int32 targetX = quadX / 2;                                     // E:296
            int32 targetY = quadY / 2;                                     // E:296
            for (int32 target = source + 2; target < relevant; ++target) { // E:299
                targetStride /= 2;                                         // E:301
                targetX /= 2;                                              // E:302
                targetY /= 2;                                              // E:302
                const UeQuadHeightInfo& targetInfo =
                    infos[target][static_cast<usize>(targetX + targetY * targetStride)]; // E:303
                // E:309–310
                UeComputeMaxDelta(sourceInfo, targetInfo, outDeltas[offset + target - source - 1]);
            }
        }

        offset += static_cast<usize>(relevant - 1 - source); // U:33–63
    }

    const double quads = static_cast<double>(texels.VerticesPerSide() - 1);
    Box<double> box(Vector3<double>(0.0, 0.0, totalMin),
                    Vector3<double>(quads, quads, totalMax)); // E:442
    if ((box.max.z - box.min.z) * 0.5 == 0.0) {               // E:453
        box.min.z -= UeFlatBoundsExpand;                      // E:456
        box.max.z += UeFlatBoundsExpand;                      // E:456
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

// heightBase부터 heightRange 안 무작위 높이(작은 범위면 반올림 경계가 자주 생긴다).
void FillRandomPlanes(ComponentPlanes& planes, RenderTestRandom& random, uint32 heightRange,
                      uint32 heightBase = 32000) noexcept {
    for (usize index = 0; index < planes.heights.Size(); ++index) {
        planes.heights[index] = static_cast<uint16>(heightBase + random.Next() % heightRange);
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
    // R = 6: 소스 0은 5개, 소스 1은 자리 5부터.
    CHECK(split.MipToMipMaxDeltaCount() == 15 && split.MipToMipMaxDeltaIndex(1, 2) == 5 &&
          split.MipToMipMaxDeltaIndex(4, 5) == 14);
    // 규칙 1: texel k · 64 + i → 정점 k · 63 + i(subsection 경계 정점 63은 texel 63·64 둘).
    CHECK(small.TexelVertex(0) == 0 && small.TexelVertex(7) == 7);
    CHECK(split.TexelVertex(0) == 0 && split.TexelVertex(63) == 63 && split.TexelVertex(64) == 63 &&
          split.TexelVertex(65) == 64 && split.TexelVertex(127) == 126);
    // 역방향은 경계 정점을 뒤 subsection의 texel로 보낸다.
    CHECK(small.VertexTexel(0) == 0 && small.VertexTexel(7) == 7);
    CHECK(split.VertexTexel(62) == 62 && split.VertexTexel(63) == 64 &&
          split.VertexTexel(64) == 65 && split.VertexTexel(126) == 127);
    // 높이 묶음은 8칸이고 끝 묶음은 짧다: 7칸 1개, 126칸 16개(8 × 15 + 6), 255칸 32개.
    CHECK(small.HeightBlockCount() == 1 && split.HeightBlockCount() == 16 * 16 &&
          MakeTexels(255, 1).HeightBlockCount() == 32 * 32 &&
          TerrainComponentTexels().HeightBlockCount() == 0);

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
    CHECK(TerrainRenderData::WeightChannelCount == 4);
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

// component 둘을 한 텍스처에 놓고, UE처럼 텍스처 전체에서 만든 mip(높이는 Rocks 정수 규칙)과
// component별 mip이 같다.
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

// 높이 mip을 UE float 경로(UnpackHeight → 평균 → round)와 mip마다 대조한다(11.2절): 법선 byte는
// 같고, 높이는 차이 1 이하이며 정수 평균 Σh / n이 정확히 .5인 texel에서만 다를 수 있다.
TEST(TerrainTools_HeightmapMipsVersusUeFloatPath) {
    SystemAllocator allocator;
    RenderTestRandom random;
    const int32 sizes[][2] = {{7, 1}, {15, 2}, {63, 1}, {127, 2}};
    // 작은 범위는 .5 경계가 잦고, 큰 범위(65535 근처 포함)는 float 오차가 크다.
    const uint32 ranges[][2] = {{3, 32000}, {2, 65533}, {65536, 0}};
    usize halfTexels = 0;
    for (const auto& size : sizes) {
        const TerrainComponentTexels texels = MakeTexels(size[0], size[1]);
        for (const auto& range : ranges) {
            ComponentPlanes planes(allocator);
            REQUIRE(planes.Resize(texels.VertexCount()));
            FillRandomPlanes(planes, random, range[0], range[1]);
            Array<uint8> chain(allocator);
            REQUIRE(chain.TryResize(texels.MipChainByteSize()));
            REQUIRE(BuildChain(texels, planes, chain));
            for (int32 mip = 1; mip < texels.MipCount(); ++mip) {
                const int32 sourceSide = texels.MipTexels(mip - 1);
                const int32 side = texels.MipTexels(mip);
                const int32 subsection = texels.MipSubsectionTexels(mip);
                const uint8* source = chain.Data() + texels.MipByteOffset(mip - 1);
                const uint8* rocks = chain.Data() + texels.MipByteOffset(mip);
                Array<uint8> ue(allocator);
                REQUIRE(ue.TryResize(texels.MipByteSize(mip)));
                UeGenerateMip(source, sourceSide, ue.Data(), side, side, subsection, true,
                              UeHeightRead::UeFloat);
                for (int32 y = 0; y < side; ++y) {
                    for (int32 x = 0; x < side; ++x) {
                        const usize byte = (static_cast<usize>(y) * side + x) * TexelBytes;
                        CHECK(rocks[byte + TerrainRenderData::NormalXByte] ==
                              ue[byte + TerrainRenderData::NormalXByte]);
                        CHECK(rocks[byte + TerrainRenderData::NormalYByte] ==
                              ue[byte + TerrainRenderData::NormalYByte]);
                        const int32 rocksHeight = ReadTexelHeight(rocks + byte);
                        const int32 ueHeight = ReadTexelHeight(ue.Data() + byte);
                        if (rocksHeight == ueHeight) {
                            continue;
                        }

                        // 다르면 표본 정수 합의 평균이 정확히 .5여야 한다(같은 마스크 규칙).
                        CHECK(rocksHeight - ueHeight == 1 || ueHeight - rocksHeight == 1);
                        const bool lastMip = subsection == 1;
                        const int32 relativeX = x % subsection;
                        const int32 relativeY = y % subsection;
                        const bool minX = relativeX == 0;
                        const bool minY = relativeY == 0;
                        const bool maxX = relativeX == subsection - 1;
                        const bool maxY = relativeY == subsection - 1;
                        const bool use[4] = {
                            !((maxX || maxY) && !lastMip), !((minX || maxY) && !lastMip),
                            !((maxX || minY) && !lastMip), !((minX || minY) && !lastMip)};
                        const int32 offsets[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
                        uint32 sum = 0;
                        uint32 count = 0;
                        for (int32 sample = 0; sample < 4; ++sample) {
                            if (use[sample]) {
                                const usize sampleByte =
                                    (static_cast<usize>(2 * y + offsets[sample][1]) * sourceSide +
                                     static_cast<usize>(2 * x + offsets[sample][0])) *
                                    TexelBytes;
                                sum += ReadTexelHeight(source + sampleByte);
                                ++count;
                            }
                        }

                        CHECK((sum % count) * 2 == count);
                        ++halfTexels;
                    }
                }
            }
        }
    }

    // 큰 범위에서는 float 오차로 .5 값이 한쪽으로 기울어 실제로 다른 texel이 생긴다(시험이 차이를
    // 실제로 거치는지 확인).
    CHECK(halfTexels > 0);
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
                const double flat = static_cast<double>(UeGetLocalHeight(32000));
                CHECK(box.Value().min.z == flat - 1.0 && box.Value().max.z == flat + 1.0);
                for (const double delta : deltas) {
                    CHECK(delta == 0.0);
                }
            }
        }
    }
}

// 높이 묶음(Docs/Design/Renderer 45.2.12절 TNR1d3): 묶음마다 자기 칸의 정점(가장자리 포함) 높이의
// 최소·최대다. 묶음 전체의 범위는 component 상자와 같고, 높이가 같아도 넓히지 않는다.
TEST(TerrainTools_HeightBlocksMatchVertices) {
    SystemAllocator allocator;
    RenderTestRandom random;
    constexpr int32 blockQuads = 8;
    const int32 sizes[][2] = {{7, 1}, {7, 2}, {31, 2}, {63, 1}, {127, 2}};
    for (const auto& size : sizes) {
        const TerrainComponentTexels texels = MakeTexels(size[0], size[1]);
        const int32 side = texels.VerticesPerSide();
        for (const uint32 heightRange : {1u, 4000u}) {
            ComponentPlanes planes(allocator);
            REQUIRE(planes.Resize(texels.VertexCount()));
            FillRandomPlanes(planes, random, heightRange);
            Array<uint8> chain(allocator);
            REQUIRE(chain.TryResize(texels.MipChainByteSize()));
            REQUIRE(BuildChain(texels, planes, chain));
            Array<Vec2> blocks(allocator);
            REQUIRE(blocks.TryResize(texels.HeightBlockCount()));
            const Span<const uint8> bytes(chain.Data(), chain.Size());
            REQUIRE(TerrainRenderData::ComputeHeightBlocks(texels, bytes, blocks.View()));

            // 참조: 정점마다 자기가 속한 묶음(가장자리면 둘 또는 넷) 모두에 넣는다.
            const int32 blockSide = (side - 1 + blockQuads - 1) / blockQuads;
            Array<Vec2> expected(allocator);
            REQUIRE(expected.TryResize(blocks.Size()));
            for (Vec2& block : expected) {
                block = Vec2(1.0e9f, -1.0e9f);
            }

            for (int32 y = 0; y < side; ++y) {
                for (int32 x = 0; x < side; ++x) {
                    const float height = UeGetLocalHeight(
                        planes.heights[static_cast<usize>(y) * static_cast<usize>(side) +
                                       static_cast<usize>(x)]);
                    for (int32 blockY = 0; blockY < blockSide; ++blockY) {
                        for (int32 blockX = 0; blockX < blockSide; ++blockX) {
                            if (x < blockX * blockQuads || x > blockX * blockQuads + blockQuads ||
                                y < blockY * blockQuads || y > blockY * blockQuads + blockQuads) {
                                continue;
                            }

                            Vec2& block = expected[static_cast<usize>(blockY * blockSide + blockX)];
                            block.x = height < block.x ? height : block.x;
                            block.y = height > block.y ? height : block.y;
                        }
                    }
                }
            }

            for (usize index = 0; index < blocks.Size(); ++index) {
                CHECK(blocks[index].x == expected[index].x && blocks[index].y == expected[index].y);
            }
        }
    }
}

// 한 변 component 수 K = min(512 / T, 32), 텍스처 크기·자리·scale bias(규칙 4).
TEST(TerrainTools_HeightmapSharingTable) {
    // 허용 크기 12개 전부: {subsectionSizeQuads, numSubsections, K}.
    const int32 cases[][3] = {{7, 1, 32},  {7, 2, 32},  {15, 1, 32}, {15, 2, 16},
                              {31, 1, 16}, {31, 2, 8},  {63, 1, 8},  {63, 2, 4},
                              {127, 1, 4}, {127, 2, 2}, {255, 1, 2}, {255, 2, 1}};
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

    // 64 texel component 3 × 10: 행 둘(8개·2개) — 마지막 행 V가 줄어든다.
    auto tall = TerrainHeightmapSharing::Create(MakeTexels(63, 1), 3, 10);
    REQUIRE(tall);
    CHECK(tall.Value().TexturesX() == 1 && tall.Value().TexturesY() == 2);
    CHECK(tall.Value().TextureSize(0) == IntVec2(256, 512));
    CHECK(tall.Value().TextureSize(1) == IntVec2(256, 128));
    auto lower = tall.Value().Place(IntVec2(1, 9));
    REQUIRE(lower);
    CHECK(lower.Value().textureIndex == 1 && lower.Value().texelOffset == IntVec2(64, 64));
    CHECK(lower.Value().scaleBias.x == 1.0f / 256.0f &&
          lower.Value().scaleBias.y == 1.0f / 128.0f && lower.Value().scaleBias.z == 0.25f &&
          lower.Value().scaleBias.w == 0.5f);

    // 열 수가 K의 배수(16 = 2 · 8): 텍스처 둘 모두 512 폭.
    auto exact = TerrainHeightmapSharing::Create(MakeTexels(63, 1), 16, 1);
    REQUIRE(exact);
    CHECK(exact.Value().TexturesX() == 2 && exact.Value().TextureCount() == 2);
    CHECK(exact.Value().TextureSize(0) == IntVec2(512, 64) &&
          exact.Value().TextureSize(1) == IntVec2(512, 64));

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

// 배치에서 텍스처 조립까지 잇는다(규칙 4): 8 texel component 3 × 3 → 32 × 32 텍스처 한 장.
// component는 y 오프셋 0·8·16에 놓이고, 3 · 8 = 24를 2의 거듭제곱으로 올린 빈 줄(24–31)은
// 0으로 남는다.
TEST(TerrainTools_HeightmapTextureAssembly) {
    SystemAllocator allocator;
    RenderTestRandom random;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    constexpr int32 GridSide = 3;
    auto sharing = TerrainHeightmapSharing::Create(texels, GridSide, GridSide);
    REQUIRE(sharing);
    REQUIRE(sharing.Value().TextureCount() == 1);
    const IntVec2 textureSize = sharing.Value().TextureSize(0);
    CHECK(textureSize == IntVec2(32, 32));

    Array<uint8> texture(allocator);
    REQUIRE(texture.TryResize(
        TerrainRenderData::TextureMipChainByteSize(textureSize, texels.MipCount())));
    Array<uint8> chains[GridSide * GridSide] = {
        Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
        Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
        Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)};
    TerrainHeightmapPlacement placements[GridSide * GridSide];
    for (int32 cy = 0; cy < GridSide; ++cy) {
        for (int32 cx = 0; cx < GridSide; ++cx) {
            const usize index = static_cast<usize>(cy * GridSide + cx);
            ComponentPlanes planes(allocator);
            REQUIRE(planes.Resize(texels.VertexCount()));
            // 0이 아닌 높이(빈 자리 0과 구별된다).
            FillRandomPlanes(planes, random, 1000, 1);
            REQUIRE(chains[index].TryResize(texels.MipChainByteSize()));
            REQUIRE(BuildChain(texels, planes, chains[index]));
            auto placement = sharing.Value().Place(IntVec2(cx, cy));
            REQUIRE(placement);
            placements[index] = placement.Value();
            CHECK(placements[index].textureIndex == 0 &&
                  placements[index].texelOffset == IntVec2(cx * 8, cy * 8));
            REQUIRE(TerrainRenderData::CopyComponentMips(
                texels, Span<const uint8>(chains[index].Data(), chains[index].Size()),
                placements[index], textureSize, texture.View()));
        }
    }

    for (int32 mip = 0; mip < texels.MipCount(); ++mip) {
        const int32 width = textureSize.x >> mip;
        const int32 mipSide = texels.MipTexels(mip);
        const uint8* mipData =
            texture.Data() + TerrainRenderData::TextureMipByteOffset(textureSize, mip);
        for (int32 y = 0; y < (textureSize.y >> mip); ++y) {
            for (int32 x = 0; x < width; ++x) {
                const int32 cx = x / mipSide;
                const int32 cy = y / mipSide;
                const uint8* actual = mipData + (static_cast<usize>(y) * width + x) * TexelBytes;
                for (usize channel = 0; channel < TexelBytes; ++channel) {
                    uint8 wanted = 0;
                    if (cx < GridSide && cy < GridSide) {
                        const Array<uint8>& chain = chains[cy * GridSide + cx];
                        const int32 localX = x - cx * mipSide;
                        const int32 localY = y - cy * mipSide;
                        wanted =
                            chain[texels.MipByteOffset(mip) +
                                  (static_cast<usize>(localY) * mipSide + localX) * TexelBytes +
                                  channel];
                    }

                    if (actual[channel] != wanted) {
                        CHECK(actual[channel] == wanted);
                        return;
                    }
                }
            }
        }
    }

    // scaleBias로 되찾은 오프셋이 배치와 같다(UE가 mip 복사에서 쓰는 식 —
    // LandscapeEditLayers.cpp:4716).
    for (const TerrainHeightmapPlacement& placement : placements) {
        CHECK(static_cast<int32>(placement.scaleBias.z * static_cast<float>(textureSize.x)) ==
              placement.texelOffset.x);
        CHECK(static_cast<int32>(placement.scaleBias.w * static_cast<float>(textureSize.y)) ==
              placement.texelOffset.y);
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
    expectInvalid(TerrainRenderData::GenerateMips(TerrainComponentTexels(),
                                                  TerrainMipKind::Weightmap, chain.View()));
    CHECK(chainUntouched());

    // mipToMipMaxDeltas 길이·사슬 길이·무효 texels.
    double deltas[4] = {7.0, 7.0, 7.0, 7.0};
    expectInvalid(TerrainRenderData::ComputeHeightBounds(
        texels, Span<const uint8>(chain.Data(), chain.Size()), Span<double>(deltas, 2)));
    expectInvalid(TerrainRenderData::ComputeHeightBounds(
        texels, Span<const uint8>(chain.Data(), chain.Size() - 1), Span<double>(deltas, 3)));
    expectInvalid(TerrainRenderData::ComputeHeightBounds(
        TerrainComponentTexels(), Span<const uint8>(chain.Data(), chain.Size()),
        Span<double>(deltas, 3)));
    CHECK(deltas[0] == 7.0 && deltas[1] == 7.0 && deltas[2] == 7.0);

    // 높이 묶음 수·사슬 길이·무효 texels.
    Vec2 blocks[2] = {Vec2(7.0f, 7.0f), Vec2(7.0f, 7.0f)};
    const Span<const uint8> whole(chain.Data(), chain.Size());
    expectInvalid(TerrainRenderData::ComputeHeightBlocks(texels, whole, Span<Vec2>(blocks, 2)));
    expectInvalid(TerrainRenderData::ComputeHeightBlocks(
        texels, Span<const uint8>(chain.Data(), chain.Size() - 1), Span<Vec2>(blocks, 1)));
    expectInvalid(TerrainRenderData::ComputeHeightBlocks(TerrainComponentTexels(), whole,
                                                         Span<Vec2>(blocks, 1)));
    CHECK(blocks[0].x == 7.0f && blocks[1].y == 7.0f);

    // 텍스처 크기·자리·사슬 길이·무효 texels.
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
    placement.texelOffset = IntVec2(16, 0); // 텍스처 밖(x)
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View()));
    placement.texelOffset = IntVec2(0, 8); // 텍스처 밖(y)
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View()));
    placement.texelOffset = IntVec2(0, -8);
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View()));
    placement.texelOffset = IntVec2(0, 0);
    // 2의 거듭제곱이 아닌 폭·높이, T보다 작은 텍스처.
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(24, 8),
                                                       texture.View()));
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement,
                                                       IntVec2(16, 12), texture.View()));
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(4, 4),
                                                       texture.View()));
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component, placement, IntVec2(16, 8),
                                                       texture.View().Mid(4)));
    expectInvalid(TerrainRenderData::CopyComponentMips(texels, component.Mid(1), placement,
                                                       IntVec2(16, 8), texture.View()));
    expectInvalid(TerrainRenderData::CopyComponentMips(TerrainComponentTexels(), component,
                                                       placement, IntVec2(16, 8), texture.View()));
    for (const uint8 value : texture) {
        if (value != 0x11) {
            CHECK(value == 0x11);
            break;
        }
    }
}

} // namespace rocks::test::terrain_render_data_tests_file
