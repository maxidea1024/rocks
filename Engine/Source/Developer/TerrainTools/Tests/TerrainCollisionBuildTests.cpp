// 지형 충돌 데이터 만들기 시험(Docs/Design/Terrain 4.6절 4, 12.1절 충돌 행, 10.1절 TN3b).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TestSupport/Test.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks::test::terrain_collision_build_tests_file {

namespace {

constexpr usize TexelBytes = TerrainComponentTexels::BytesPerTexel;
constexpr uint32 HeightHighShift = 8;
constexpr uint32 LcgMultiplier = 1664525u;
constexpr uint32 LcgIncrement = 1013904223u;
constexpr uint32 LcgShift = 16;
constexpr usize MaxTableEntries = 8;

// UE FColor(B·G·R·A 순서)의 R·G byte 자리다(높이 R << 8 | G, weight는 R channel).
constexpr usize UeColorRByte = 2;
constexpr usize UeColorGByte = 1;

// UE 원문의 숫자 값이다: 우세 layer 없음 255, 구멍 문턱 170, weight 배수 255, 구멍 재질 255.
constexpr uint8 UeNoDominantLayer = 255;
constexpr uint8 UeHoleThreshold = 170;
constexpr float UeWeightScale = 255.0f;
constexpr int32 UeHoleMaterialIndex = 255;

// 물리 재질 읽기 실패 Warning 템플릿이다(구현 문구 그대로).
constexpr char UnresolvedTemplate[] =
    "Terrain collision physical material {Asset} could not be read ({Error}); the engine default "
    "material is used ({Code})";

AssetId MakeId(uint64 low) noexcept {
    AssetId id;
    id.value.high = 0x7E44A1;
    id.value.low = low;
    return id;
}

const AssetId LayerA = MakeId(1);
const AssetId LayerB = MakeId(2);
const AssetId LayerC = MakeId(3);
const AssetId MaterialA = MakeId(11);
const AssetId MaterialC = MakeId(13);
const AssetId ProxyDefault = MakeId(20);

TerrainComponentTexels MakeTexels(int32 quads, int32 subsections) noexcept {
    auto texels = TerrainComponentTexels::Create(quads, subsections);
    return texels ? texels.Value() : TerrainComponentTexels{};
}

uint32 NextRandom(uint32& state) noexcept {
    state = state * LcgMultiplier + LcgIncrement;
    return state >> LcgShift;
}

// 시험 표 원천이다. 물은 횟수를 센다.
class TableCollisionSource final : public TerrainCollisionSource {
public:
    struct LayerRow {
        AssetId id{};
        TerrainCollisionLayer value;
    };

    struct MaterialRow {
        AssetId id{};
        BodyMaterial value;
        ErrorCode failure = ErrorCode::None;
    };

    Result<void> FindLayer(const AssetId& id, TerrainCollisionLayer& out) noexcept override {
        ++layerCalls;
        for (usize index = 0; index < layerCount; ++index) {
            if (layers[index].id == id) {
                out = layers[index].value;
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> FindBodyMaterial(const AssetId& id, BodyMaterial& out) noexcept override {
        ++materialCalls;
        for (usize index = 0; index < materialCount; ++index) {
            if (materials[index].id == id) {
                if (materials[index].failure != ErrorCode::None) {
                    return Result<void>::Failure(materials[index].failure);
                }

                out = materials[index].value;
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    void AddLayer(const AssetId& id, float minimum, const AssetId& material) noexcept {
        layers[layerCount].id = id;
        layers[layerCount].value.minimumCollisionRelevanceWeight = minimum;
        layers[layerCount].value.physicalMaterial = material;
        ++layerCount;
    }

    // friction으로 구별되는 유효 재질을 더한다(source는 자기 id).
    void AddMaterial(const AssetId& id, double friction) noexcept {
        materials[materialCount].id = id;
        materials[materialCount].value.friction = friction;
        materials[materialCount].value.source = id;
        ++materialCount;
    }

    LayerRow layers[MaxTableEntries];
    MaterialRow materials[MaxTableEntries];
    usize layerCount = 0;
    usize materialCount = 0;
    uint32 layerCalls = 0;
    uint32 materialCalls = 0;
};

// 시험 동안 Manual LogSystem에 붙여 로그를 템플릿으로 센다.
class CollisionLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 320;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = math::Min(event.messageTemplate.ByteCount(), TextBytes - 1);
            for (usize index = 0; index < bytes; ++index) {
                templates[count][index] = event.messageTemplate.Data()[index];
            }

            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct CollisionLogs {
    CollisionLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        ready = logs.Start() && logs.AddSink(capture);
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, StringView text) noexcept {
        (void)logs.Pump();
        uint32 matches = 0;
        for (uint32 index = 0; index < capture.count; ++index) {
            if (capture.levels[index] == level && StringView(capture.templates[index]) == text) {
                ++matches;
            }
        }

        return matches;
    }

    SystemAllocator allocator;
    CollisionLogCapture capture;
    LogSystem logs;
    bool ready = false;
};

// ---- UE 식 참조 계산 ----
// 구현과 같은 실수를 하지 않도록 구현 도우미를 쓰지 않고 UE 원문을 옮긴다(mip 평균만 이미 시험한
// TerrainRenderData::GenerateMips를 쓴다). 줄 끝 주석이 옮긴 UE 줄이다.
//   E = Source/Runtime/Landscape/Private/LandscapeEdit.cpp
//   L = Source/Runtime/Landscape/Private/LandscapeCollision.cpp

// FMath::CeilLogTwo.
int32 UeCeilLogTwo(uint32 value) noexcept {
    int32 log = 0;
    while ((1u << log) < value) {
        ++log;
    }

    return log;
}

struct UeCollisionSize {
    int32 subsectionSizeVerts = 0;
    int32 subsectionSizeQuads = 0;
    int32 sizeVerts = 0;
};

UeCollisionSize UeMakeCollisionSize(int32 numSubsections, int32 subsectionSizeQuads,
                                    int32 mipLevel) noexcept {
    UeCollisionSize size;
    size.subsectionSizeVerts = (subsectionSizeQuads + 1) >> mipLevel; // E:1478
    size.subsectionSizeQuads = size.subsectionSizeVerts - 1;          // E:1479
    size.sizeVerts = numSubsections * size.subsectionSizeQuads + 1;   // E:1480
    return size;
}

// UpdateCollisionHeightBuffer 전체 영역(E:1757–1829, HeightmapOffset 0 — component 사슬).
void UeCollisionHeights(const TerrainComponentTexels& texels, Span<const uint8> chain, int32 mip,
                        Array<uint16>& out) noexcept {
    const int32 numSubsections = texels.NumSubsections();
    const UeCollisionSize size =
        UeMakeCollisionSize(numSubsections, texels.SubsectionSizeQuads(), mip);
    (void)out.TryResize(static_cast<usize>(size.sizeVerts * size.sizeVerts));
    const int32 mipSizeU = texels.ComponentTexels() >> mip; // E:1771
    const uint8* data = chain.Data() + texels.MipByteOffset(mip);
    for (int32 subsectionY = 0; subsectionY < numSubsections; ++subsectionY) {
        for (int32 subsectionX = 0; subsectionX < numSubsections; ++subsectionX) {
            for (int32 vertY = 0; vertY <= size.subsectionSizeQuads; vertY++) {
                for (int32 vertX = 0; vertX <= size.subsectionSizeQuads; vertX++) {
                    const int32 compVertX =
                        size.subsectionSizeQuads * subsectionX + vertX; // E:1803
                    const int32 compVertY = size.subsectionSizeQuads * subsectionY + vertY;
                    const int32 texX = size.subsectionSizeVerts * subsectionX + vertX; // E:1815
                    const int32 texY = size.subsectionSizeVerts * subsectionY + vertY;
                    const uint8* texel =
                        data + static_cast<usize>(texX + texY * mipSizeU) * TexelBytes;
                    // FColor B·G·R·A: R << 8 | G(E:1821).
                    out[static_cast<usize>(compVertX + compVertY * size.sizeVerts)] =
                        static_cast<uint16>(
                            (static_cast<uint32>(texel[UeColorRByte]) << HeightHighShift) |
                            texel[UeColorGByte]);
                }
            }
        }
    }
}

// weight 평면 하나의 weightmap mip 사슬(R channel)이다. mip 0은 texel (k · S + i)에 정점
// (k · SSQ + i)를 둔다(UE 규칙 1).
void UeWeightChain(const TerrainComponentTexels& texels, Span<const uint8> plane,
                   Array<uint8>& chain) noexcept {
    (void)chain.TryResize(texels.MipChainByteSize());
    for (usize index = 0; index < chain.Size(); ++index) {
        chain[index] = 0;
    }

    const int32 side = texels.ComponentTexels();
    const int32 s = texels.SubsectionTexels();
    const int32 quads = texels.SubsectionSizeQuads();
    const int32 verts = texels.VerticesPerSide();
    for (int32 y = 0; y < side; ++y) {
        const int32 vertexY = (y / s) * quads + y % s;
        for (int32 x = 0; x < side; ++x) {
            const int32 vertexX = (x / s) * quads + x % s;
            chain[static_cast<usize>(y * side + x) * TexelBytes + UeColorRByte] =
                plane[static_cast<usize>(vertexY * verts + vertexX)];
        }
    }

    (void)TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap, chain.View());
}

// UpdateDominantLayerBuffer 전체 영역(E:1831–1908).
void UeDominantLayers(const TerrainComponentTexels& texels, int32 mip,
                      Span<const Array<uint8>* const> layerChains, Span<const float> minimums,
                      int32 visibilityLayerIdx, Array<uint8>& out) noexcept {
    const int32 numSubsections = texels.NumSubsections();
    const int32 mipSizeU = texels.ComponentTexels() >> mip; // E:1833
    const UeCollisionSize size =
        UeMakeCollisionSize(numSubsections, texels.SubsectionSizeQuads(), mip);
    (void)out.TryResize(static_cast<usize>(size.sizeVerts * size.sizeVerts));
    for (int32 subsectionY = 0; subsectionY < numSubsections; ++subsectionY) {
        for (int32 subsectionX = 0; subsectionX < numSubsections; ++subsectionX) {
            for (int32 vertY = 0; vertY <= size.subsectionSizeQuads; vertY++) {
                for (int32 vertX = 0; vertX <= size.subsectionSizeQuads; vertX++) {
                    const int32 texX = size.subsectionSizeVerts * subsectionX + vertX; // E:1869
                    const int32 texY = size.subsectionSizeVerts * subsectionY + vertY;
                    const usize dataOffset =
                        texels.MipByteOffset(mip) +
                        static_cast<usize>(texX + texY * mipSizeU) * TexelBytes;
                    uint8 dominantLayer = UeNoDominantLayer; // E:1873
                    int32 dominantWeight = 0;
                    for (usize layerIdx = 0; layerIdx < layerChains.Size(); layerIdx++) {
                        const uint8 layerWeight =
                            (*layerChains[layerIdx])[dataOffset + UeColorRByte];
                        const uint8 layerMinimumWeight =
                            static_cast<uint8>(minimums[layerIdx] * UeWeightScale); // E:1879
                        if (static_cast<int32>(layerIdx) == visibilityLayerIdx) {
                            if (layerWeight > UeHoleThreshold) { // E:1883
                                dominantLayer = static_cast<uint8>(layerIdx);
                                dominantWeight = NumericLimits<int32>::Max();
                            }
                        } else if (layerWeight > dominantWeight &&
                                   layerWeight >= layerMinimumWeight) { // E:1889
                            dominantLayer = static_cast<uint8>(layerIdx);
                            dominantWeight = layerWeight;
                        }
                    }

                    const int32 compVertX = size.subsectionSizeQuads * subsectionX + vertX;
                    const int32 compVertY = size.subsectionSizeQuads * subsectionY + vertY;
                    out[static_cast<usize>(compVertX + compVertY * size.sizeVerts)] = dominantLayer;
                }
            }
        }
    }
}

// ResolveMaterials(L:1259–1301, 거울 아님, 렌더 재질 없음).
void UeResolveMaterials(int32 collisionVertExtent, Span<const uint8> dominantLayers,
                        Span<const AssetId> layerMaterials, int32 visibilityLayerIndex,
                        const AssetId& defMaterial, Array<AssetId>& inOutMaterials,
                        Array<uint8>& materialIndices) noexcept {
    for (int32 rowIndex = 0; rowIndex < collisionVertExtent; rowIndex++) {
        for (int32 colIndex = 0; colIndex < collisionVertExtent; colIndex++) {
            const int32 srcSampleIndex = rowIndex * collisionVertExtent + colIndex;
            if (rowIndex < collisionVertExtent - 1 && colIndex < collisionVertExtent - 1) {
                int32 materialIndex = 0;
                const uint8 dominantLayerIdx =
                    dominantLayers.IsEmpty() ? UeNoDominantLayer
                                             : dominantLayers[static_cast<usize>(srcSampleIndex)];
                const bool validLayer = dominantLayerIdx < layerMaterials.Size();
                if (dominantLayerIdx == visibilityLayerIndex) { // L:1275
                    materialIndex = UeHoleMaterialIndex;
                } else {
                    const AssetId dominant =
                        validLayer && !layerMaterials[dominantLayerIdx].IsNull()
                            ? layerMaterials[dominantLayerIdx]
                            : defMaterial;                       // L:1287
                    usize found = inOutMaterials.Find(dominant); // AddUnique
                    if (found == Array<AssetId>::NotFound) {
                        found = inOutMaterials.Size();
                        (void)inOutMaterials.TryPushBack(dominant);
                    }

                    materialIndex = static_cast<int32>(found);
                }

                (void)materialIndices.TryPushBack(static_cast<uint8>(materialIndex));
            }
        }
    }
}

// 높이를 채우고 법선 0으로 heightmap 사슬을 만든다.
bool BuildHeightChain(const TerrainComponentTexels& texels, uint32 seed, Array<uint16>& heights,
                      Array<uint8>& chain) noexcept {
    Array<uint8> normals(heights.GetAllocator());
    if (!heights.TryResize(texels.VertexCount()) || !normals.TryResize(texels.VertexCount()) ||
        !chain.TryResize(texels.MipChainByteSize())) {
        return false;
    }

    uint32 state = seed;
    for (uint16& height : heights) {
        height = static_cast<uint16>(NextRandom(state));
    }

    return TerrainRenderData::BuildHeightmapMips(texels, heights.View(), normals.View(),
                                                 normals.View(), chain.View())
        .IsOk();
}

bool SameValues(Span<const uint16> left, Span<const uint16> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

TerrainCollisionBuildInput MakeInput(const TerrainComponentTexels& texels,
                                     const Array<uint8>& chain) noexcept {
    TerrainCollisionBuildInput input;
    input.texels = texels;
    input.heightmapMipChain = chain.View();
    input.cachedLocalBox =
        Box<double>(Vector3<double>(0.0, 0.0, -5.0), Vector3<double>(7.0, 7.0, 9.0));
    return input;
}

// 정점마다 offset(x, y)만큼 옮기고 물리 머티리얼 number(x, y)를 쓰는 충돌 map이다. materials가
// 비어 있으면 번호가 없다. 만들지 못하면 null이다.
template <class Offset, class Number>
SharedPtr<const TerrainCollisionMap> MakeCollisionMap(int32 quads, const Offset& offset,
                                                      const Number& number,
                                                      Span<const AssetId> materials) noexcept {
    Array<int16> offsets(TerrainAllocator());
    Array<uint8> numbers(TerrainAllocator());
    Array<AssetId> list(TerrainAllocator());
    bool ok = list.TryAppend(materials).IsOk();
    for (int32 y = 0; y <= quads; ++y) {
        for (int32 x = 0; x <= quads; ++x) {
            ok = ok && offsets.TryPushBack(static_cast<int16>(offset(x, y)));
            if (materials.Size() != 0) {
                ok = ok && numbers.TryPushBack(static_cast<uint8>(number(x, y)));
            }
        }
    }

    if (!ok) {
        return {};
    }

    auto map = TerrainCollisionMap::TryCreate(quads, Move(offsets), Move(numbers), Move(list));
    return map ? Move(map.Value()) : SharedPtr<const TerrainCollisionMap>{};
}

// 0 이상 numerator ÷ denominator의 반올림이다(반은 올린다).
int32 RoundedRatio(int32 numerator, int32 denominator) noexcept {
    return (numerator * 2 + denominator) / (denominator * 2);
}

} // namespace

// 크기는 UE FCollisionSize·CollisionScale과 같고 mip은 [0, CeilLogTwo(SSQ + 1) − 1]로 clamp한다.
// 단순 형상은 단순 mip > 복잡 mip일 때만 둔다.
TEST(TerrainTools_CollisionSizesFollowUe) {
    for (const int32 quads : {7, 15, 31, 63, 127, 255}) {
        for (const int32 subsections : {1, 2}) {
            const TerrainComponentTexels texels = MakeTexels(quads, subsections);
            const int32 maxMip = UeCeilLogTwo(static_cast<uint32>(quads + 1)) - 1; // E:5389
            CHECK(TerrainCollisionBuild::MaxMipLevel(texels) == maxMip);
            for (int32 mip = -1; mip <= maxMip + 2; ++mip) {
                for (int32 simpleMip = -1; simpleMip <= maxMip + 2; ++simpleMip) {
                    const int32 clamped = math::Clamp(mip, 0, maxMip);
                    const int32 simpleClamped = math::Clamp(simpleMip, 0, maxMip);
                    const UeCollisionSize size = UeMakeCollisionSize(subsections, quads, clamped);
                    const int32 collisionSizeQuads =
                        size.subsectionSizeQuads * subsections; // E:1729
                    const int32 simpleSizeQuads =
                        simpleClamped > clamped
                            ? UeMakeCollisionSize(subsections, quads, simpleClamped)
                                      .subsectionSizeQuads *
                                  subsections
                            : 0;
                    const TerrainCollisionSizes sizes =
                        TerrainCollisionBuild::Sizes(texels, mip, simpleMip);
                    CHECK(sizes.collisionMipLevel == clamped);
                    CHECK(sizes.simpleCollisionMipLevel == simpleClamped);
                    CHECK(sizes.collisionSizeQuads == collisionSizeQuads);
                    CHECK(sizes.simpleCollisionSizeQuads == simpleSizeQuads);
                    CHECK(sizes.collisionScale ==
                          static_cast<float>(quads * subsections) /
                              static_cast<float>(collisionSizeQuads)); // E:1730
                }
            }
        }
    }

    // 무효 texels는 크기 0인 값이다.
    const TerrainCollisionSizes invalid =
        TerrainCollisionBuild::Sizes(TerrainComponentTexels{}, 0, 0);
    CHECK(invalid.collisionSizeQuads == 0 && invalid.simpleCollisionSizeQuads == 0);
    CHECK(TerrainCollisionBuild::MaxMipLevel(TerrainComponentTexels{}) == 0);
}

// 높이는 mip 0–최대에서 UE UpdateCollisionHeightBuffer와 같고 mip 0은 병합 높이 그대로다.
// 칠 layer가 없으면 우세 layer·표가 비고 칸은 모두 기본 재질이다.
TEST(TerrainTools_CollisionHeightsMatchUe) {
    SystemAllocator allocator;
    for (const int32 quads : {7, 15, 31}) {
        for (const int32 subsections : {1, 2}) {
            const TerrainComponentTexels texels = MakeTexels(quads, subsections);
            Array<uint16> heights(allocator);
            Array<uint8> chain(allocator);
            REQUIRE(BuildHeightChain(texels, static_cast<uint32>(quads * 7 + subsections), heights,
                                     chain));
            const int32 maxMip = TerrainCollisionBuild::MaxMipLevel(texels);
            for (int32 mip = 0; mip <= maxMip; ++mip) {
                TableCollisionSource source;
                TerrainCollisionBuildInput input = MakeInput(texels, chain);
                input.collisionMipLevel = mip;
                input.simpleCollisionMipLevel = maxMip;
                TerrainCollisionData data(allocator);
                REQUIRE(TerrainCollisionBuild::Build(input, source, data));

                Array<uint16> expected(allocator);
                UeCollisionHeights(texels, chain.View(), mip, expected);
                CHECK(SameValues(data.heights.View(), expected.View()));
                if (mip == 0) {
                    CHECK(SameValues(data.heights.View(), heights.View()));
                }

                if (maxMip > mip) {
                    Array<uint16> simple(allocator);
                    UeCollisionHeights(texels, chain.View(), maxMip, simple);
                    CHECK(SameValues(data.simpleHeights.View(), simple.View()));
                } else {
                    CHECK(data.simpleCollisionSizeQuads == 0 && data.simpleHeights.IsEmpty());
                }

                CHECK(data.componentLayerInfos.IsEmpty() && data.dominantLayers.IsEmpty() &&
                      data.simpleDominantLayers.IsEmpty());
                CHECK(data.cellMaterials.Size() ==
                      data.ComplexCellCount() + data.SimpleCellCount());
                bool allDefault = true;
                for (const uint8 material : data.cellMaterials) {
                    allDefault = allDefault && material == 0;
                }

                CHECK(allDefault);
                REQUIRE(data.materials.Size() == 1);
                CHECK(data.materials[0] == BodyMaterial{});
                CHECK(data.cachedLocalBox.min == input.cachedLocalBox.min &&
                      data.cachedLocalBox.max == input.cachedLocalBox.max);
                CHECK(source.layerCalls == 0 && source.materialCalls == 0);
                CHECK(data.Validate());
            }
        }
    }
}

// subsection 공유 경계 정점은 뒤 subsection(오른쪽·아래)의 texel 값을 쓴다(UE 반복 순서).
TEST(TerrainTools_CollisionSharedBorderTakesLaterSubsection) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 2);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 5, heights, chain));
    // mip 0 texel 7(왼쪽 subsection 끝)과 texel 8(오른쪽 subsection 시작)은 같은 정점 7이다. 두
    // 값을 다르게 바꾼다(행·열 모두).
    const int32 side = texels.ComponentTexels();
    for (int32 line = 0; line < side; ++line) {
        for (const int32 texel : {7, 8}) {
            const uint8 high = texel == 7 ? 0x11 : 0x22;
            chain[static_cast<usize>(line * side + texel) * TexelBytes + UeColorRByte] = high;
            chain[static_cast<usize>(texel * side + line) * TexelBytes + UeColorRByte] = high;
        }
    }

    TableCollisionSource source;
    TerrainCollisionData data(allocator);
    REQUIRE(TerrainCollisionBuild::Build(MakeInput(texels, chain), source, data));
    REQUIRE(data.collisionSizeQuads == 14);
    for (int32 line = 0; line < 15; ++line) {
        CHECK((data.heights[static_cast<usize>(line * 15 + 7)] >> HeightHighShift) == 0x22);
        CHECK((data.heights[static_cast<usize>(7 * 15 + line)] >> HeightHighShift) == 0x22);
    }
}

// 우세 layer 규칙: 최소 weight(버림), 같은 weight는 앞 layer, 구멍은 170 초과면 이기고 뒤 layer가
// 이기지 못함, 빈 id는 후보가 아님, 구멍 layer는 원천에 묻지 않음. 칸 재질은 왼쪽 위 정점으로
// 정하고 표는 처음 나온 순서다.
TEST(TerrainTools_CollisionDominantLayerRules) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 9, heights, chain));
    const usize vertexCount = texels.VertexCount();
    Array<uint8> a(allocator);
    Array<uint8> hole(allocator);
    Array<uint8> b(allocator);
    Array<uint8> c(allocator);
    REQUIRE(a.TryResize(vertexCount) && hole.TryResize(vertexCount) && b.TryResize(vertexCount) &&
            c.TryResize(vertexCount));
    // 정점 (x, 0)을 쓴다(칸 (x, 0)의 왼쪽 위 정점).
    // 0: A 127 ≥ uint8(0.5 × 255) = 127 → A.
    a[0] = 127;
    b[0] = 100;
    // 1: A 126 < 127 → B.
    a[1] = 126;
    b[1] = 100;
    // 2: B·C 같은 90 → 앞의 B.
    b[2] = 90;
    c[2] = 90;
    // 3: 구멍 171이 앞에서 이기면 뒤 B 255도 못 이긴다.
    hole[3] = 171;
    b[3] = 255;
    // 4: 구멍 170은 겨루지 않는다 → B.
    hole[4] = 170;
    b[4] = 10;
    // 5: 모두 0 → 없음(255).
    // 6: C 200 → C.
    c[6] = 200;
    // 행 1의 정점 (0, 1): 앞의 A 200이 이긴 뒤 구멍 171이 이긴다 → 구멍.
    const usize rowOne = static_cast<usize>(texels.VerticesPerSide());
    a[rowOne] = 200;
    hole[rowOne] = 171;

    TableCollisionSource source;
    source.AddLayer(LayerA, 0.5f, MaterialA);
    source.AddLayer(LayerB, 0.0f, AssetId{});
    source.AddLayer(LayerC, 0.0f, MaterialC);
    source.AddMaterial(MaterialA, 0.1);
    source.AddMaterial(MaterialC, 0.3);
    source.AddMaterial(ProxyDefault, 0.9);
    const TerrainCollisionLayerWeights layers[] = {{AssetId{}, Span<const uint8>()},
                                                   {LayerA, a.View()},
                                                   {EngineTerrainHoleLayerId, hole.View()},
                                                   {LayerB, b.View()},
                                                   {LayerC, c.View()}};
    TerrainCollisionBuildInput input = MakeInput(texels, chain);
    input.layers = Span<const TerrainCollisionLayerWeights>(layers);
    input.defaultPhysicalMaterial = ProxyDefault;
    TerrainCollisionData data(allocator);
    REQUIRE(TerrainCollisionBuild::Build(input, source, data));

    REQUIRE(data.componentLayerInfos.Size() == 4);
    CHECK(data.componentLayerInfos[0] == LayerA &&
          data.componentLayerInfos[1] == EngineTerrainHoleLayerId &&
          data.componentLayerInfos[2] == LayerB && data.componentLayerInfos[3] == LayerC);
    CHECK(source.layerCalls == 3);
    const uint8 expected[] = {0, 2, 2, 1, 2, TerrainCollisionNoDominantLayer, 3};
    for (usize x = 0; x < 7; ++x) {
        CHECK(data.dominantLayers[x] == expected[x]);
    }

    // 칸 재질(행 0): A → MaterialA(0), B → 기본(1), B, 구멍, B, 없음 → 기본, C → MaterialC(2).
    const uint8 cells[] = {0, 1, 1, HeightfieldHoleMaterial, 1, 1, 2};
    for (usize x = 0; x < 7; ++x) {
        CHECK(data.cellMaterials[x] == cells[x]);
    }

    // 행 1 칸 0(정점 (0, 1))은 구멍이 이긴다.
    CHECK(data.dominantLayers[rowOne] == 1);
    CHECK(data.cellMaterials[static_cast<usize>(data.collisionSizeQuads)] ==
          HeightfieldHoleMaterial);

    REQUIRE(data.materials.Size() == 3);
    CHECK(data.materials[0].source == MaterialA && data.materials[0].friction == 0.1);
    CHECK(data.materials[1].source == ProxyDefault && data.materials[1].friction == 0.9);
    CHECK(data.materials[2].source == MaterialC && data.materials[2].friction == 0.3);
    CHECK(source.materialCalls == 3);
    CHECK(data.Validate());
}

// mip > 0의 우세 layer·단순 형상·칸 재질·재질 표가 UE 식과 같다(subsection 1·2, 무작위 weight).
TEST(TerrainTools_CollisionLayersMatchUeMips) {
    SystemAllocator allocator;
    for (const int32 subsections : {1, 2}) {
        const TerrainComponentTexels texels = MakeTexels(15, subsections);
        Array<uint16> heights(allocator);
        Array<uint8> chain(allocator);
        REQUIRE(BuildHeightChain(texels, 31, heights, chain));
        const usize vertexCount = texels.VertexCount();
        constexpr usize LayerCount = 5;
        Array<uint8> planes[LayerCount] = {Array<uint8>(allocator), Array<uint8>(allocator),
                                           Array<uint8>(allocator), Array<uint8>(allocator),
                                           Array<uint8>(allocator)};
        uint32 state = static_cast<uint32>(subsections) * 977u;
        for (Array<uint8>& plane : planes) {
            REQUIRE(plane.TryResize(vertexCount));
            for (uint8& weight : plane) {
                weight = static_cast<uint8>(NextRandom(state));
            }
        }

        // 순서: A(최소 0.3)·B(0)·구멍·C(0.6)·D(0, 물리 재질 없음).
        const AssetId layerD = MakeId(4);
        const AssetId ids[LayerCount] = {LayerA, LayerB, EngineTerrainHoleLayerId, LayerC, layerD};
        const float minimums[LayerCount] = {0.3f, 0.0f, 0.0f, 0.6f, 0.0f};
        const AssetId layerMaterials[LayerCount] = {MaterialA, MakeId(12), AssetId{}, MaterialC,
                                                    AssetId{}};
        TableCollisionSource source;
        source.AddLayer(LayerA, minimums[0], layerMaterials[0]);
        source.AddLayer(LayerB, minimums[1], layerMaterials[1]);
        source.AddLayer(LayerC, minimums[3], layerMaterials[3]);
        source.AddLayer(layerD, minimums[4], layerMaterials[4]);
        source.AddMaterial(MaterialA, 0.1);
        source.AddMaterial(MakeId(12), 0.2);
        source.AddMaterial(MaterialC, 0.3);
        TerrainCollisionLayerWeights layers[LayerCount];
        for (usize index = 0; index < LayerCount; ++index) {
            layers[index].layerInfo = ids[index];
            layers[index].weights = planes[index].View();
        }

        // mip 0–최대(3). 최대 mip에서는 단순 형상이 없다(단순 mip이 clamp되어 복잡 mip과 같다).
        const int32 maxMip = TerrainCollisionBuild::MaxMipLevel(texels);
        REQUIRE(maxMip == 3);
        for (int32 mip = 0; mip <= maxMip; ++mip) {
            const int32 simpleMip = mip + 1;
            const bool simple = simpleMip <= maxMip;
            TerrainCollisionBuildInput input = MakeInput(texels, chain);
            input.layers = Span<const TerrainCollisionLayerWeights>(layers);
            input.collisionMipLevel = mip;
            input.simpleCollisionMipLevel = simpleMip;
            TerrainCollisionData data(allocator);
            REQUIRE(TerrainCollisionBuild::Build(input, source, data));

            Array<uint8> layerChains[LayerCount] = {
                Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                Array<uint8>(allocator), Array<uint8>(allocator)};
            const Array<uint8>* chainPointers[LayerCount] = {};
            for (usize index = 0; index < LayerCount; ++index) {
                UeWeightChain(texels, planes[index].View(), layerChains[index]);
                chainPointers[index] = &layerChains[index];
            }

            Array<uint8> dominant(allocator);
            Array<uint8> simpleDominant(allocator);
            UeDominantLayers(texels, mip,
                             Span<const Array<uint8>* const>(chainPointers, LayerCount),
                             Span<const float>(minimums), 2, dominant);
            if (simple) {
                UeDominantLayers(texels, simpleMip,
                                 Span<const Array<uint8>* const>(chainPointers, LayerCount),
                                 Span<const float>(minimums), 2, simpleDominant);
            }

            CHECK((data.simpleCollisionSizeQuads > 0) == simple);
            CHECK(SameBytes(data.dominantLayers.View(), dominant.View()));
            CHECK(SameBytes(data.simpleDominantLayers.View(), simpleDominant.View()));

            Array<AssetId> materials(allocator);
            Array<uint8> indices(allocator);
            const int32 verts = data.collisionSizeQuads + 1;
            const int32 simpleVerts = data.simpleCollisionSizeQuads + 1;
            UeResolveMaterials(verts, dominant.View(), Span<const AssetId>(layerMaterials), 2,
                               AssetId{}, materials, indices);
            if (simple) {
                UeResolveMaterials(simpleVerts, simpleDominant.View(),
                                   Span<const AssetId>(layerMaterials), 2, AssetId{}, materials,
                                   indices);
            }

            CHECK(SameBytes(data.cellMaterials.View(), indices.View()));
            REQUIRE(data.materials.Size() == materials.Size());
            for (usize index = 0; index < materials.Size(); ++index) {
                CHECK(data.materials[index].source == materials[index]);
            }

            CHECK(data.Validate());
        }
    }
}

// Build는 범위 밖 mip을 [0, 최대]로 clamp한다(UE :5389 — 저장 값은 그대로 둔다).
TEST(TerrainTools_CollisionBuildClampsMips) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 8, heights, chain));
    TableCollisionSource source;

    // 복잡 −1 → 0(7칸), 단순 99 → 최대 2(1칸).
    {
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.collisionMipLevel = -1;
        input.simpleCollisionMipLevel = 99;
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        CHECK(data.collisionSizeQuads == 7 && data.simpleCollisionSizeQuads == 1);
        CHECK(data.Validate());
    }

    // 복잡 99 → 최대 2(1칸), 단순은 복잡보다 크지 않아 없다.
    {
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.collisionMipLevel = 99;
        input.simpleCollisionMipLevel = 99;
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        CHECK(data.collisionSizeQuads == 1 && data.simpleCollisionSizeQuads == 0);
        CHECK(data.collisionScale == 7.0f);
        CHECK(data.Validate());
    }
}

// 기본 재질 사슬: layer 물리 재질 → proxy 기본 → 엔진 기본(빈 id — 원천에 묻지 않음). 구멍뿐인
// component는 표가 빈다. 후보가 없으면 모든 칸이 proxy 기본이다.
TEST(TerrainTools_CollisionDefaultMaterialChain) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 3, heights, chain));
    const usize vertexCount = texels.VertexCount();

    // 엔진 기본: proxy 기본이 없고 layer 물리 재질도 없다.
    {
        Array<uint8> b(allocator);
        REQUIRE(b.TryResize(vertexCount));
        for (uint8& weight : b) {
            weight = 255;
        }

        TableCollisionSource source;
        source.AddLayer(LayerB, 0.0f, AssetId{});
        const TerrainCollisionLayerWeights layers[] = {{LayerB, b.View()}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        REQUIRE(data.materials.Size() == 1);
        CHECK(data.materials[0] == BodyMaterial{});
        CHECK(source.materialCalls == 0);
    }

    // proxy 기본이 layer 물리 재질과 같은 id면 표 칸 하나를 나눠 쓴다(UE AddUnique).
    {
        Array<uint8> b(allocator);
        REQUIRE(b.TryResize(vertexCount));
        for (usize vertex = 0; vertex < vertexCount; ++vertex) {
            b[vertex] = vertex % 2 == 0 ? 255 : 0;
        }

        TableCollisionSource source;
        source.AddLayer(LayerB, 0.0f, ProxyDefault);
        source.AddMaterial(ProxyDefault, 0.9);
        const TerrainCollisionLayerWeights layers[] = {{LayerB, b.View()}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        input.defaultPhysicalMaterial = ProxyDefault;
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        REQUIRE(data.materials.Size() == 1);
        CHECK(data.materials[0].source == ProxyDefault);
        bool allZero = true;
        for (const uint8 material : data.cellMaterials) {
            allZero = allZero && material == 0;
        }

        CHECK(allZero && source.materialCalls == 1);
    }

    // 후보 없음 + proxy 기본: 모든 칸이 proxy 기본 재질이다.
    {
        TableCollisionSource source;
        source.AddMaterial(ProxyDefault, 0.9);
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.defaultPhysicalMaterial = ProxyDefault;
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        REQUIRE(data.materials.Size() == 1);
        CHECK(data.materials[0].source == ProxyDefault && data.materials[0].friction == 0.9);
        CHECK(source.materialCalls == 1);
    }

    // 구멍뿐: 칸이 모두 구멍이고 표가 빈다.
    {
        Array<uint8> hole(allocator);
        REQUIRE(hole.TryResize(vertexCount));
        for (uint8& weight : hole) {
            weight = 255;
        }

        TableCollisionSource source;
        const TerrainCollisionLayerWeights layers[] = {{EngineTerrainHoleLayerId, hole.View()}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        input.defaultPhysicalMaterial = ProxyDefault;
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        bool allHoles = true;
        for (const uint8 material : data.cellMaterials) {
            allHoles = allHoles && material == HeightfieldHoleMaterial;
        }

        CHECK(allHoles && data.materials.IsEmpty());
        CHECK(source.layerCalls == 0 && source.materialCalls == 0);
        CHECK(data.Validate());
    }
}

// 물리 재질 읽기 실패·잘못된 값·다른 source는 그 항목만 엔진 기본 값과 Warning이다. id마다 한 번만
// 묻는다.
TEST(TerrainTools_CollisionMaterialReadFailureWarns) {
    CollisionLogs logs;
    REQUIRE(logs.ready);
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 4, heights, chain));
    const usize vertexCount = texels.VertexCount();
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    Array<uint8> c(allocator);
    REQUIRE(a.TryResize(vertexCount) && b.TryResize(vertexCount) && c.TryResize(vertexCount));
    // 열마다 다른 layer가 이기게 한다(x % 3).
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        const usize pick = (vertex % 8) % 3;
        a[vertex] = pick == 0 ? 200 : 0;
        b[vertex] = pick == 1 ? 200 : 0;
        c[vertex] = pick == 2 ? 200 : 0;
    }

    const AssetId materialB = MakeId(12);
    TableCollisionSource source;
    source.AddLayer(LayerA, 0.0f, MaterialA);
    source.AddLayer(LayerB, 0.0f, materialB);
    source.AddLayer(LayerC, 0.0f, MaterialC);
    // A: 읽기 실패, B: 잘못된 값(마찰 음수), C: source가 다른 id.
    source.AddMaterial(MaterialA, 0.1);
    source.materials[0].failure = ErrorCode::NotFound;
    source.AddMaterial(materialB, -1.0);
    source.AddMaterial(MaterialC, 0.3);
    source.materials[2].value.source = MaterialA;
    const TerrainCollisionLayerWeights layers[] = {
        {LayerA, a.View()}, {LayerB, b.View()}, {LayerC, c.View()}};
    TerrainCollisionBuildInput input = MakeInput(texels, chain);
    input.layers = Span<const TerrainCollisionLayerWeights>(layers);
    TerrainCollisionData data(allocator);
    REQUIRE(TerrainCollisionBuild::Build(input, source, data));
    REQUIRE(data.materials.Size() == 3);
    for (const BodyMaterial& material : data.materials) {
        CHECK(material == BodyMaterial{});
    }

    CHECK(source.materialCalls == 3);
    CHECK(logs.Count(LogLevel::Warning, StringView(UnresolvedTemplate)) == 3);
    // 칸 번호는 재질 id별로 따로 남는다(표 칸 셋).
    CHECK(data.cellMaterials[0] == 0 && data.cellMaterials[1] == 1 && data.cellMaterials[2] == 2);
}

// 입력 오류와 원천 실패, 후보 상한.
TEST(TerrainTools_CollisionBuildInputErrors) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 6, heights, chain));
    Array<uint8> plane(allocator);
    REQUIRE(plane.TryResize(texels.VertexCount()));

    const auto build = [&](const TerrainCollisionBuildInput& input,
                           TableCollisionSource& source) noexcept {
        TerrainCollisionData data(allocator);
        auto built = TerrainCollisionBuild::Build(input, source, data);
        return built ? ErrorCode::None : built.Error();
    };

    TableCollisionSource source;
    source.AddLayer(LayerA, 0.0f, AssetId{});
    {
        TerrainCollisionBuildInput input = MakeInput(TerrainComponentTexels{}, chain);
        CHECK(build(input, source) == ErrorCode::InvalidArgument);
    }

    {
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.heightmapMipChain = chain.View().LeftChop(1);
        CHECK(build(input, source) == ErrorCode::InvalidArgument);
    }

    {
        const TerrainCollisionLayerWeights layers[] = {{LayerA, plane.View().LeftChop(1)}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        CHECK(build(input, source) == ErrorCode::InvalidArgument);
    }

    // 원천에 없는 layer는 그 오류다.
    {
        const TerrainCollisionLayerWeights layers[] = {{LayerB, plane.View()}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        CHECK(build(input, source) == ErrorCode::NotFound);
    }

    // 최소 weight가 유한한 [0, 1] 밖.
    for (const float minimum : {-0.1f, 1.1f, platform::PlatformMath::QuietNaN<float>()}) {
        TableCollisionSource bad;
        bad.AddLayer(LayerA, minimum, AssetId{});
        const TerrainCollisionLayerWeights layers[] = {{LayerA, plane.View()}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        CHECK(build(input, bad) == ErrorCode::InvalidArgument);
    }

    // 후보 254개는 되고 255개는 InvalidArgument다(구멍 layer는 원천에 묻지 않으므로 구멍으로
    // 채운다).
    {
        Array<TerrainCollisionLayerWeights> many(allocator);
        REQUIRE(many.TryResize(TerrainCollisionMaxLayerInfos));
        for (TerrainCollisionLayerWeights& layer : many) {
            layer.layerInfo = EngineTerrainHoleLayerId;
            layer.weights = plane.View();
        }

        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = many.View();
        CHECK(build(input, source) == ErrorCode::None);
        TerrainCollisionLayerWeights extra;
        extra.layerInfo = EngineTerrainHoleLayerId;
        extra.weights = plane.View();
        REQUIRE(many.TryPushBack(extra));
        input.layers = many.View();
        CHECK(build(input, source) == ErrorCode::InvalidArgument);
    }

    // 만들 cachedLocalBox가 무효면 Validate 오류다.
    {
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.cachedLocalBox =
            Box<double>(Vector3<double>(1.0, 0.0, 0.0), Vector3<double>(0.0, 1.0, 1.0));
        CHECK(build(input, source) == ErrorCode::InvalidArgument);
    }

    // 같은 out에 다시 만들면 이전 값이 남지 않는다(성공한 Build 두 번 — 칠 layer·단순 형상 있음 →
    // 없음).
    {
        const TerrainCollisionLayerWeights layers[] = {{LayerA, plane.View()}};
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.layers = Span<const TerrainCollisionLayerWeights>(layers);
        input.simpleCollisionMipLevel = 2;
        TerrainCollisionData data(allocator);
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        CHECK(!data.componentLayerInfos.IsEmpty() && !data.simpleHeights.IsEmpty());
        input.layers = Span<const TerrainCollisionLayerWeights>();
        input.simpleCollisionMipLevel = 0;
        REQUIRE(TerrainCollisionBuild::Build(input, source, data));
        CHECK(data.componentLayerInfos.IsEmpty() && data.dominantLayers.IsEmpty() &&
              data.simpleHeights.IsEmpty() && data.simpleDominantLayers.IsEmpty() &&
              data.simpleCollisionSizeQuads == 0);
        CHECK(data.cellMaterials.Size() == data.ComplexCellCount());
        CHECK(data.Validate());
    }
}

// 칸 재질의 순서는 구멍, 머티리얼 출력 번호, 칠 layer다(4.7.4절). 번호 0과 빈 id는 지형의 기본
// 재질이고 칠 layer로 돌아가지 않는다.
TEST(TerrainTools_CollisionOutputNumbersBeatLayers) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(BuildHeightChain(texels, 21, heights, chain));
    Array<uint8> painted(allocator);
    Array<uint8> hole(allocator);
    REQUIRE(painted.TryResize(texels.VertexCount()) && hole.TryResize(texels.VertexCount()));
    for (uint8& weight : painted) {
        weight = 255;
    }

    hole[3] = 255;
    TableCollisionSource source;
    source.AddLayer(LayerA, 0.0f, MaterialA);
    source.AddMaterial(MaterialA, 0.1);
    source.AddMaterial(MaterialC, 0.3);
    source.AddMaterial(ProxyDefault, 0.9);
    const TerrainCollisionLayerWeights layers[] = {{LayerA, painted.View()},
                                                   {EngineTerrainHoleLayerId, hole.View()}};
    const AssetId outputs[] = {MaterialC, AssetId{}, MaterialC};
    // 첫 줄은 0, 1, 2, 3, 0, 1, 2이고(정점 3은 구멍이다) 나머지는 0이다.
    const auto map = MakeCollisionMap(
        7, [](int32, int32) noexcept { return 0; },
        [](int32 x, int32 y) noexcept { return y == 0 ? x % 4 : 0; }, Span<const AssetId>(outputs));
    REQUIRE(map);
    TerrainCollisionBuildInput input = MakeInput(texels, chain);
    input.layers = Span<const TerrainCollisionLayerWeights>(layers);
    input.defaultPhysicalMaterial = ProxyDefault;
    input.map = map.Get();
    TerrainCollisionData data(allocator);
    REQUIRE(TerrainCollisionBuild::Build(input, source, data));
    REQUIRE(data.Validate());
    CHECK(data.mapHash == map->Hash());
    CHECK(SameValues(data.heights.View(), heights.View()));
    REQUIRE(data.outputMaterials.Size() == 3 && data.outputNumbers.Size() == data.heights.Size());
    CHECK(data.outputMaterials[0] == MaterialC && data.outputMaterials[1].IsNull());
    CHECK(data.outputNumbers[2] == 2 && data.outputNumbers[8] == 0);
    CHECK(data.simpleOutputNumbers.IsEmpty());

    const auto materialOf = [&](usize cell) noexcept {
        const uint8 index = data.cellMaterials[cell];
        return index == HeightfieldHoleMaterial ? LayerB : data.materials[index].source;
    };
    const AssetId expected[] = {ProxyDefault, MaterialC, ProxyDefault, LayerB,
                                ProxyDefault, MaterialC, ProxyDefault};
    for (usize cell = 0; cell < 7; ++cell) {
        CHECK(materialOf(cell) == expected[cell]);
    }

    // 칠 layer의 재질은 어느 칸에도 없다.
    REQUIRE(data.materials.Size() == 2);
    CHECK(data.materials[0].source == ProxyDefault && data.materials[1].friction == 0.3);

    // 저장한 번호로 다시 정해도 같고, 기본 재질을 바꾸면 따른다.
    REQUIRE(TerrainCollisionBuild::RebuildMaterials(data, MaterialA, source));
    CHECK(materialOf(0) == MaterialA && materialOf(1) == MaterialC && materialOf(2) == MaterialA);
    CHECK(materialOf(3) == LayerB);

    // 같은 out에 map 없이 다시 만들면 번호가 남지 않고 칠 layer로 돌아간다.
    input.map = nullptr;
    REQUIRE(TerrainCollisionBuild::Build(input, source, data));
    CHECK(data.outputMaterials.IsEmpty() && data.outputNumbers.IsEmpty());
    CHECK(data.mapHash == ContentHash{});
    CHECK(materialOf(1) == MaterialA && materialOf(3) == LayerB);
}

// 형상의 mip마다 옮긴 높이는 정점의 자리에서 bilinear로, 번호는 가장 가까운 component 정점에서
// 읽는다. subsection이 둘이면 component 전체에 걸친 자리다.
TEST(TerrainTools_CollisionMapFollowsMips) {
    SystemAllocator allocator;
    struct Layout {
        int32 subsectionQuads = 0;
        int32 subsections = 0;
    };

    // 차이는 x와 y에 선형이라 bilinear로 읽은 값이 그 자리의 참값과 같다.
    constexpr int32 StepX = 60;
    constexpr int32 StepY = 25;
    const AssetId outputs[] = {MaterialA, MaterialC};
    for (const Layout layout : {Layout{15, 1}, Layout{15, 2}, Layout{7, 2}}) {
        const TerrainComponentTexels texels =
            MakeTexels(layout.subsectionQuads, layout.subsections);
        const int32 quads = layout.subsectionQuads * layout.subsections;
        Array<uint16> heights(allocator);
        Array<uint8> chain(allocator);
        REQUIRE(BuildHeightChain(texels, 33, heights, chain));
        const auto map = MakeCollisionMap(
            quads, [](int32 x, int32 y) noexcept { return x * StepX + y * StepY; },
            [](int32 x, int32 y) noexcept { return (x + y * 2) % 3; },
            Span<const AssetId>(outputs));
        REQUIRE(map);
        const int32 simpleMip = TerrainCollisionBuild::MaxMipLevel(texels);
        for (int32 mip = 0; mip <= simpleMip; ++mip) {
            TableCollisionSource source;
            source.AddMaterial(MaterialA, 0.1);
            source.AddMaterial(MaterialC, 0.3);
            TerrainCollisionBuildInput input = MakeInput(texels, chain);
            input.collisionMipLevel = mip;
            input.simpleCollisionMipLevel = simpleMip;
            TerrainCollisionData plain(allocator);
            TerrainCollisionData moved(allocator);
            REQUIRE(TerrainCollisionBuild::Build(input, source, plain));
            input.map = map.Get();
            REQUIRE(TerrainCollisionBuild::Build(input, source, moved));
            CHECK((moved.simpleCollisionSizeQuads > 0) == (mip < simpleMip));

            const auto follows = [&](int32 size, const Array<uint16>& before,
                                     const Array<uint16>& after,
                                     const Array<uint8>& numbers) noexcept {
                const int32 side = size + 1;
                bool same = before.Size() == after.Size() && after.Size() == numbers.Size() &&
                            after.Size() == static_cast<usize>(side * side);
                for (int32 y = 0; same && y < side; ++y) {
                    for (int32 x = 0; same && x < side; ++x) {
                        const usize vertex = static_cast<usize>(y * side + x);
                        const int32 offset = RoundedRatio((x * StepX + y * StepY) * quads, size);
                        const int32 expected =
                            math::Min(static_cast<int32>(before[vertex]) + offset, 65535);
                        const int32 mapX = RoundedRatio(x * quads, size);
                        const int32 mapY = RoundedRatio(y * quads, size);
                        same =
                            after[vertex] == expected && numbers[vertex] == (mapX + mapY * 2) % 3;
                    }
                }

                return same;
            };
            CHECK(follows(moved.collisionSizeQuads, plain.heights, moved.heights,
                          moved.outputNumbers));
            if (moved.simpleCollisionSizeQuads > 0) {
                CHECK(follows(moved.simpleCollisionSizeQuads, plain.simpleHeights,
                              moved.simpleHeights, moved.simpleOutputNumbers));
            }
        }
    }
}

// 옮긴 높이는 0–65535에서 자르고, 상자는 옮긴 높이까지 넓어진다. 좁아지지 않는다.
TEST(TerrainTools_CollisionMapClampsAndGrowsTheBox) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(7, 1);
    Array<uint16> heights(allocator);
    Array<uint8> normals(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(heights.TryResize(texels.VertexCount()) && normals.TryResize(texels.VertexCount()) &&
            chain.TryResize(texels.MipChainByteSize()));
    for (uint16& height : heights) {
        height = HeightfieldZeroHeight;
    }

    heights[1] = 10;
    heights[2] = 65530;
    REQUIRE(TerrainRenderData::BuildHeightmapMips(texels, heights.View(), normals.View(),
                                                  normals.View(), chain.View()));
    const auto map = MakeCollisionMap(
        7,
        [](int32 x, int32 y) noexcept {
            const int32 row[] = {1280, -11, 6, 0, -2560, 0, 0, 0};
            return y == 0 ? row[x] : 0;
        },
        [](int32, int32) noexcept { return 0; }, Span<const AssetId>());
    REQUIRE(map);
    TableCollisionSource source;
    TerrainCollisionBuildInput input = MakeInput(texels, chain);
    input.cachedLocalBox =
        Box<double>(Vector3<double>(0.0, 0.0, -300.0), Vector3<double>(7.0, 7.0, 9.0));
    input.map = map.Get();
    TerrainCollisionData data(allocator);
    REQUIRE(TerrainCollisionBuild::Build(input, source, data));
    CHECK(data.heights[0] == HeightfieldZeroHeight + 1280);
    CHECK(data.heights[1] == 0);
    CHECK(data.heights[2] == 65535);
    CHECK(data.heights[4] == HeightfieldZeroHeight - 2560);
    CHECK(data.outputMaterials.IsEmpty() && data.outputNumbers.IsEmpty());
    CHECK(data.cachedLocalBox.min == input.cachedLocalBox.min);
    CHECK(data.cachedLocalBox.max.x == 7.0 && data.cachedLocalBox.max.y == 7.0);
    // (65535 − 32768) ÷ 128이다.
    CHECK(data.cachedLocalBox.max.z == 255.9921875);

    // 크기가 다른 map은 받지 않는다.
    const auto other = MakeCollisionMap(
        15, [](int32, int32) noexcept { return 1; }, [](int32, int32) noexcept { return 0; },
        Span<const AssetId>());
    REQUIRE(other);
    input.map = other.Get();
    CHECK(TerrainCollisionBuild::Build(input, source, data).Error() == ErrorCode::InvalidArgument);
}

// 이웃한 두 component가 나눠 갖는 가장자리는 어느 mip에서도 같은 만큼 움직인다.
TEST(TerrainTools_CollisionMapKeepsBordersTogether) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeTexels(31, 1);
    Array<uint16> heights(allocator);
    Array<uint8> normals(allocator);
    Array<uint8> chain(allocator);
    REQUIRE(heights.TryResize(texels.VertexCount()) && normals.TryResize(texels.VertexCount()) &&
            chain.TryResize(texels.MipChainByteSize()));
    for (uint16& height : heights) {
        height = HeightfieldZeroHeight;
    }

    REQUIRE(TerrainRenderData::BuildHeightmapMips(texels, heights.View(), normals.View(),
                                                  normals.View(), chain.View()));
    // 선형이 아니라 옆 정점을 조금이라도 섞으면 값이 달라진다.
    const auto wave = [](int32 x, int32 y) noexcept { return (x * 977 + y * 613) % 1999 - 999; };
    const auto none = [](int32, int32) noexcept { return 0; };
    const auto left = MakeCollisionMap(31, wave, none, Span<const AssetId>());
    const auto right = MakeCollisionMap(
        31, [&](int32 x, int32 y) noexcept { return wave(x + 31, y); }, none,
        Span<const AssetId>());
    REQUIRE(left && right);
    for (int32 mip = 0; mip <= TerrainCollisionBuild::MaxMipLevel(texels); ++mip) {
        TableCollisionSource source;
        TerrainCollisionBuildInput input = MakeInput(texels, chain);
        input.collisionMipLevel = mip;
        TerrainCollisionData leftData(allocator);
        TerrainCollisionData rightData(allocator);
        input.map = left.Get();
        REQUIRE(TerrainCollisionBuild::Build(input, source, leftData));
        input.map = right.Get();
        REQUIRE(TerrainCollisionBuild::Build(input, source, rightData));
        const usize side = static_cast<usize>(leftData.collisionSizeQuads) + 1;
        bool same = true;
        for (usize y = 0; y < side; ++y) {
            same = same && leftData.heights[y * side + side - 1] == rightData.heights[y * side];
        }

        CHECK(same);
    }
}

} // namespace rocks::test::terrain_collision_build_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
