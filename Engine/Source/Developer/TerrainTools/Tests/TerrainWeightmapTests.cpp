// weightmap 렌더 데이터 시험(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 5·6, 12.1절 "렌더 배치",
// 10.1절 TN1d2).
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayout.h>
#include <TestSupport/Test.h>

#include <stdio.h>

namespace rocks::test::terrain_weightmap_tests_file {

namespace {

constexpr int32 ChannelCount = TerrainWeightmapTexture::ChannelCount;
constexpr int32 NoOwner = TerrainWeightmapChannelOwner::NoOwner;

// 시험 묶음 component 하나: 좌표·칠 layer 수·0이 아닌 layer 표지(bit i = layer i에 weight 있음).
struct WeightmapTestSpec {
    IntVec2 coordinate;
    int32 layerCount = 0;
    uint32 nonzeroMask = 0;
};

struct WeightmapTestRandom {
    uint32 state = 0x9E3779B9u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

TerrainComponentTexels MakeWeightmapTexels(int32 subsectionSizeQuads,
                                           int32 numSubsections) noexcept {
    auto texels = TerrainComponentTexels::Create(subsectionSizeQuads, numSubsections);
    return texels ? texels.Value() : TerrainComponentTexels();
}

// 평면 byte·평면 Span·component 입력을 한곳에 둔다(입력은 storage를 빌려 본다).
struct WeightmapTestBatch {
    Array<uint8> storage;
    Array<Span<const uint8>> planes;
    Array<TerrainWeightmapComponentLayers> inputs;

    explicit WeightmapTestBatch(SystemAllocator& allocator) noexcept
        : storage(allocator), planes(allocator), inputs(allocator) {
    }

    Span<const TerrainWeightmapComponentLayers> Inputs() const noexcept {
        return inputs.View();
    }
};

// 0이 아닌 layer는 무작위 weight에 한 정점을 1 이상으로 두고, 0인 layer는 모두 0이다.
bool BuildWeightmapBatch(const TerrainComponentTexels& texels, Span<const WeightmapTestSpec> specs,
                         WeightmapTestRandom& random, WeightmapTestBatch& batch) noexcept {
    const usize vertexCount = texels.VertexCount();
    usize planeCount = 0;
    for (const WeightmapTestSpec& spec : specs) {
        planeCount += static_cast<usize>(spec.layerCount);
    }

    if (!batch.storage.TryResize(planeCount * vertexCount) || !batch.planes.TryResize(planeCount) ||
        !batch.inputs.TryResize(specs.Size())) {
        return false;
    }

    usize plane = 0;
    for (usize component = 0; component < specs.Size(); ++component) {
        const WeightmapTestSpec& spec = specs[component];
        const usize firstPlane = plane;
        for (int32 layer = 0; layer < spec.layerCount; ++layer) {
            uint8* bytes = batch.storage.Data() + plane * vertexCount;
            const bool nonzero = (spec.nonzeroMask >> layer & 1u) != 0;
            for (usize vertex = 0; vertex < vertexCount; ++vertex) {
                bytes[vertex] = nonzero ? static_cast<uint8>(random.Next()) : uint8{0};
            }

            if (nonzero) {
                bytes[random.Next() % vertexCount] = static_cast<uint8>(1 + random.Next() % 255);
            }

            batch.planes[plane] = Span<const uint8>(bytes, vertexCount);
            ++plane;
        }

        batch.inputs[component].coordinate = spec.coordinate;
        batch.inputs[component].layers = Span<const Span<const uint8>>(
            batch.planes.Data() + firstPlane, static_cast<usize>(spec.layerCount));
    }

    return true;
}

// UE 가져오기 배치를 옮긴 참조(E = Source/Runtime/Landscape/Private/LandscapeEdit.cpp). 구현과
// 달리 촘촘한 격자를 ComponentY·ComponentX 순서로 돌고(E:3394·3399) 다 찬 텍스처도 후보로 본다.
constexpr int32 UeGridSide = 24;
constexpr int32 UeMaxComponents = UeGridSide * UeGridSide;
constexpr int32 UeMaxLayers = 12;
constexpr int32 UeMaxTextures = UeMaxComponents * UeMaxLayers;
constexpr int32 UeMaxInt = 0x7FFFFFFF;

struct UeTextureAllocation {            // FWeightmapTextureAllocation
    int32 x = 0;                        // E:3501 ComponentX
    int32 y = 0;                        // E:3501 ComponentY
    int32 channelsInUse = 0;            // E:3501 ThisAllocationLayers
    int32 owners[ChannelCount][2] = {}; // ChannelUsage: component 번호·layer 번호
};

struct UeComponentResult {
    int32 layerCount = 0;
    int32 layerIndex[UeMaxLayers] = {};
    int32 textureIndex[UeMaxLayers] = {}; // WeightmapTextureIndex
    int32 channel[UeMaxLayers] = {};      // WeightmapTextureChannel
    int32 textureCount = 0;
    int32 textures[UeMaxLayers] = {}; // WeightmapTextures(묶음 번호)
};

struct UeAllocationResult {
    int32 textureCount = 0;
    UeTextureAllocation textures[UeMaxTextures];
    UeComponentResult components[UeMaxComponents];
};

bool UeIsLayerAllZero(Span<const uint8> plane) noexcept { // E:3317–3323
    for (const uint8 weight : plane) {
        if (weight != 0) {
            return false;
        }
    }

    return true;
}

void UeAllocateWeightmaps(Span<const TerrainWeightmapComponentLayers> inputs,
                          UeAllocationResult& result) noexcept {
    int32 grid[UeGridSide][UeGridSide];
    for (auto& row : grid) {
        for (int32& cell : row) {
            cell = NoOwner;
        }
    }

    for (usize index = 0; index < inputs.Size(); ++index) {
        grid[inputs[index].coordinate.y][inputs[index].coordinate.x] = static_cast<int32>(index);
    }

    for (int32 componentY = 0; componentY < UeGridSide; ++componentY) {     // E:3394
        for (int32 componentX = 0; componentX < UeGridSide; ++componentX) { // E:3399
            const int32 componentIndex = grid[componentY][componentX];
            if (componentIndex == NoOwner) {
                continue;
            }

            const TerrainWeightmapComponentLayers& input =
                inputs[static_cast<usize>(componentIndex)];
            UeComponentResult& component = result.components[componentIndex];
            for (usize layer = 0; layer < input.layers.Size(); ++layer) { // E:3302–3341
                if (!UeIsLayerAllZero(input.layers[layer])) {
                    component.layerIndex[component.layerCount++] = static_cast<int32>(layer);
                }
            }

            int32 layerIndex = 0;                                                // E:3429
            while (layerIndex < component.layerCount) {                          // E:3430
                const int32 remainingLayers = component.layerCount - layerIndex; // E:3432
                int32 bestAllocationIndex = -1;                                  // E:3434
                if (remainingLayers < 4) {                                       // E:3437
                    int32 bestDistSquared = UeMaxInt;                            // E:3439
                    for (int32 tryAllocIdx = 0; tryAllocIdx < result.textureCount;
                         ++tryAllocIdx) { // E:3440
                        UeTextureAllocation& tryAllocation = result.textures[tryAllocIdx];
                        if (tryAllocation.channelsInUse + remainingLayers <= 4) { // E:3442
                            const int32 tryDistSquared =
                                (tryAllocation.x - componentX) * (tryAllocation.x - componentX) +
                                (tryAllocation.y - componentY) *
                                    (tryAllocation.y - componentY); // E:3445
                            if (tryDistSquared < bestDistSquared) { // E:3446
                                bestDistSquared = tryDistSquared;
                                bestAllocationIndex = tryAllocIdx;
                            }
                        }
                    }
                }

                if (bestAllocationIndex != -1) { // E:3459
                    UeTextureAllocation& allocation = result.textures[bestAllocationIndex];
                    for (int32 i = 0; i < remainingLayers; ++i) {                        // E:3467
                        component.textureIndex[layerIndex + i] = component.textureCount; // E:3469
                        component.channel[layerIndex + i] = allocation.channelsInUse;    // E:3470
                        allocation.owners[allocation.channelsInUse][0] = componentIndex; // E:3471
                        allocation.owners[allocation.channelsInUse][1] =
                            component.layerIndex[layerIndex + i];
                        ++allocation.channelsInUse; // E:3488
                    }

                    layerIndex += remainingLayers;                                      // E:3491
                    component.textures[component.textureCount++] = bestAllocationIndex; // E:3492
                } else {
                    const int32 thisAllocationLayers =
                        remainingLayers < 4 ? remainingLayers : 4; // E:3500
                    UeTextureAllocation& allocation = result.textures[result.textureCount];
                    allocation.x = componentX; // E:3501
                    allocation.y = componentY;
                    allocation.channelsInUse = thisAllocationLayers;
                    for (int32 i = 0; i < thisAllocationLayers; ++i) { // E:3508–3533
                        component.textureIndex[layerIndex + i] = component.textureCount;
                        component.channel[layerIndex + i] = i;
                        allocation.owners[i][0] = componentIndex;
                        allocation.owners[i][1] = component.layerIndex[layerIndex + i];
                    }

                    component.textures[component.textureCount++] = result.textureCount++; // E:3535
                    layerIndex += thisAllocationLayers;                                   // E:3537
                }
            }
        }
    }
}

// 구현 배치가 참조와 같으면 nullptr, 다르면 처음 어긋난 것의 종류("texture"·"component")를
// 돌려주고 그 번호를 mismatchIndex에 쓴다(텍스처 수가 다르면 "texture count"와 구현의 수).
const char* LayoutUeMismatch(const TerrainWeightmapLayout& layout, const UeAllocationResult& ue,
                             usize componentCount, int32& mismatchIndex) noexcept {
    if (layout.Textures().Size() != static_cast<usize>(ue.textureCount)) {
        mismatchIndex = static_cast<int32>(layout.Textures().Size());
        return "texture count";
    }

    for (int32 index = 0; index < ue.textureCount; ++index) {
        const TerrainWeightmapTexture& texture = layout.Textures()[static_cast<usize>(index)];
        const UeTextureAllocation& expected = ue.textures[index];
        if (texture.creatorCoordinate.x != expected.x ||
            texture.creatorCoordinate.y != expected.y ||
            texture.channelsInUse != expected.channelsInUse) {
            mismatchIndex = index;
            return "texture";
        }

        for (int32 channel = 0; channel < ChannelCount; ++channel) {
            const bool used = channel < expected.channelsInUse;
            const int32 component = used ? expected.owners[channel][0] : NoOwner;
            const int32 layer = used ? expected.owners[channel][1] : NoOwner;
            if (texture.channels[channel].componentIndex != component ||
                texture.channels[channel].layerIndex != layer) {
                mismatchIndex = index;
                return "texture";
            }
        }
    }

    for (usize index = 0; index < componentCount; ++index) {
        const TerrainWeightmapComponentLayout& component = layout.Components()[index];
        const UeComponentResult& expected = ue.components[index];
        if (component.layers.Size() != static_cast<usize>(expected.layerCount) ||
            component.textures.Size() != static_cast<usize>(expected.textureCount)) {
            mismatchIndex = static_cast<int32>(index);
            return "component";
        }

        for (int32 layer = 0; layer < expected.layerCount; ++layer) {
            const TerrainWeightmapLayerChannel& slot = component.layers[static_cast<usize>(layer)];
            if (slot.layerIndex != expected.layerIndex[layer] ||
                slot.textureIndex != expected.textureIndex[layer] ||
                slot.channel != expected.channel[layer]) {
                mismatchIndex = static_cast<int32>(index);
                return "component";
            }
        }

        for (int32 texture = 0; texture < expected.textureCount; ++texture) {
            if (component.textures[static_cast<usize>(texture)] != expected.textures[texture]) {
                mismatchIndex = static_cast<int32>(index);
                return "component";
            }
        }
    }

    return nullptr;
}

// component 하나의 칠 layer 자리를 (layer 번호, 자기 텍스처 번호, channel)로 확인한다.
bool HasSlot(const TerrainWeightmapComponentLayout& component, usize slot, int32 layerIndex,
             int32 textureIndex, int32 channel) noexcept {
    if (slot >= component.layers.Size()) {
        return false;
    }

    const TerrainWeightmapLayerChannel& layer = component.layers[slot];
    return layer.layerIndex == layerIndex && layer.textureIndex == textureIndex &&
           layer.channel == channel;
}

Result<TerrainWeightmapLayout> LayoutFromSpecs(const TerrainComponentTexels& texels,
                                               Span<const WeightmapTestSpec> specs,
                                               WeightmapTestBatch& batch) noexcept {
    WeightmapTestRandom random;
    if (!BuildWeightmapBatch(texels, specs, random, batch)) {
        return Result<TerrainWeightmapLayout>::Failure(ErrorCode::OutOfMemory);
    }

    return TerrainWeightmapLayout::Create(texels, batch.Inputs());
}

} // namespace

// 2.4절 규칙 6의 경우마다 UE 가져오기 규칙의 값.
TEST(TerrainTools_WeightmapLayoutImportRules) {
    SystemAllocator allocator;
    const TerrainComponentTexels texels = MakeWeightmapTexels(7, 1);

    // 4개 이상: 6개 → 새 텍스처 4개 + 남은 2개는 (자기가 만든 꽉 찬 텍스처 말고) 새 텍스처.
    {
        const WeightmapTestSpec specs[] = {{IntVec2(0, 0), 6, 0x3Fu}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 2);
        CHECK(layout.Value().Textures()[0].channelsInUse == 4);
        CHECK(layout.Value().Textures()[1].channelsInUse == 2);
        const TerrainWeightmapComponentLayout& component = layout.Value().Components()[0];
        for (int32 layer = 0; layer < 4; ++layer) {
            CHECK(HasSlot(component, static_cast<usize>(layer), layer, 0, layer));
        }

        CHECK(HasSlot(component, 4, 4, 1, 0));
        CHECK(HasSlot(component, 5, 5, 1, 1));
        REQUIRE(component.textures.Size() == 2);
        CHECK(component.textures[0] == 0 && component.textures[1] == 1);
    }

    // 남은 수 공유(거리와 상관없이 들어가면 쓴다)와 꽉 찬 텍스처 뒤 새 텍스처.
    {
        const WeightmapTestSpec specs[] = {
            {IntVec2(0, 0), 2, 0x3u}, {IntVec2(5, 0), 2, 0x3u}, {IntVec2(6, 0), 1, 0x1u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 2);
        const TerrainWeightmapTexture& shared = layout.Value().Textures()[0];
        CHECK(shared.channelsInUse == 4);
        CHECK(shared.channels[2].componentIndex == 1 && shared.channels[2].layerIndex == 0);
        CHECK(shared.channels[3].componentIndex == 1 && shared.channels[3].layerIndex == 1);
        CHECK(HasSlot(layout.Value().Components()[1], 0, 0, 0, 2));
        CHECK(HasSlot(layout.Value().Components()[1], 1, 1, 0, 3));
        CHECK(layout.Value().Components()[1].textures[0] == 0);
        CHECK(layout.Value().Textures()[1].creatorCoordinate.x == 6);
        CHECK(HasSlot(layout.Value().Components()[2], 0, 0, 0, 0));
        CHECK(layout.Value().Components()[2].textures[0] == 1);
    }

    // 거리가 같으면 먼저 만든 텍스처, 더 가까운 텍스처가 있으면 그것.
    {
        const WeightmapTestSpec specs[] = {{IntVec2(0, 0), 3, 0x7u},
                                           {IntVec2(2, 0), 3, 0x7u},
                                           {IntVec2(1, 1), 1, 0x1u},
                                           {IntVec2(2, 2), 1, 0x1u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 2);
        CHECK(layout.Value().Components()[2].textures[0] == 0);
        CHECK(HasSlot(layout.Value().Components()[2], 0, 0, 0, 3));
        CHECK(layout.Value().Components()[3].textures[0] == 1);
        CHECK(HasSlot(layout.Value().Components()[3], 0, 0, 0, 3));
    }

    // 두 텍스처가 모두 들어갈 때 먼저 만든 것보다 더 가까운 것: (3, 1)에서 (0, 0)은 거리 제곱
    // 10, (4, 0)은 2다.
    {
        const WeightmapTestSpec specs[] = {
            {IntVec2(0, 0), 3, 0x7u}, {IntVec2(4, 0), 3, 0x7u}, {IntVec2(3, 1), 1, 0x1u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 2);
        CHECK(layout.Value().Textures()[0].channelsInUse == 3);
        CHECK(layout.Value().Components()[2].textures[0] == 1);
        CHECK(HasSlot(layout.Value().Components()[2], 0, 0, 0, 3));
    }

    // 맞는 텍스처가 격자 반대편 끝에만 있어도 찾는다(고리를 끝까지 넓힘).
    {
        const WeightmapTestSpec specs[] = {{IntVec2(0, 0), 1, 0x1u}, {IntVec2(255, 255), 3, 0x7u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 1);
        CHECK(layout.Value().Components()[1].textures[0] == 0);
        CHECK(HasSlot(layout.Value().Components()[1], 0, 0, 0, 1));
        CHECK(HasSlot(layout.Value().Components()[1], 2, 2, 0, 3));
    }

    // 가까운 칸의 텍스처가 맞지 않으면 건너뛰고 더 먼 텍스처를 찾는다.
    {
        const WeightmapTestSpec specs[] = {
            {IntVec2(0, 0), 2, 0x3u}, {IntVec2(130, 7), 3, 0x7u}, {IntVec2(255, 255), 2, 0x3u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        // (255, 255)의 2개는 (130, 7)의 텍스처(3 + 2 > 4)가 아니라 (0, 0)의 텍스처로 간다.
        REQUIRE(layout.Value().Textures().Size() == 2);
        CHECK(layout.Value().Components()[2].textures[0] == 0);
        CHECK(HasSlot(layout.Value().Components()[2], 0, 0, 0, 2));
        CHECK(HasSlot(layout.Value().Components()[2], 1, 1, 0, 3));
    }

    // 전부 0인 layer는 빠지고(번호는 입력 번호 그대로) 모두 0이면 텍스처가 없다.
    {
        const WeightmapTestSpec specs[] = {{IntVec2(0, 0), 4, 0xAu}, {IntVec2(1, 0), 2, 0x0u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 1);
        const TerrainWeightmapComponentLayout& component = layout.Value().Components()[0];
        REQUIRE(component.layers.Size() == 2);
        CHECK(HasSlot(component, 0, 1, 0, 0));
        CHECK(HasSlot(component, 1, 3, 0, 1));
        CHECK(layout.Value().Components()[1].layers.Size() == 0);
        CHECK(layout.Value().Components()[1].textures.Size() == 0);
    }

    // 입력 순서가 아니라 행 우선 좌표 순서로 돈다: 뒤에 넣은 (0, 0)이 텍스처 0을 만든다.
    {
        const WeightmapTestSpec specs[] = {
            {IntVec2(0, 1), 3, 0x7u}, {IntVec2(1, 0), 3, 0x7u}, {IntVec2(0, 0), 3, 0x7u}};
        WeightmapTestBatch batch(allocator);
        auto layout = LayoutFromSpecs(texels, Span<const WeightmapTestSpec>(specs), batch);
        REQUIRE(layout);
        REQUIRE(layout.Value().Textures().Size() == 3);
        CHECK(layout.Value().Components()[2].textures[0] == 0);
        CHECK(layout.Value().Components()[1].textures[0] == 1);
        CHECK(layout.Value().Components()[0].textures[0] == 2);
        CHECK(layout.Value().Textures()[2].creatorCoordinate.y == 1);
    }

    // 빈 묶음.
    {
        auto layout =
            TerrainWeightmapLayout::Create(texels, Span<const TerrainWeightmapComponentLayers>());
        REQUIRE(layout);
        CHECK(layout.Value().Textures().Size() == 0);
        CHECK(layout.Value().Components().Size() == 0);
    }
}

// 무작위 묶음(빈 자리·0 layer·섞인 입력 순서)에서 UE 가져오기 코드를 옮긴 참조와 같다.
TEST(TerrainTools_WeightmapLayoutMatchesUeImport) {
    SystemAllocator allocator;
    WeightmapTestRandom random;
    const TerrainComponentTexels texels = MakeWeightmapTexels(7, 1);
    constexpr int32 BatchCount = 200;
    constexpr uint32 MinPresencePercent = 2;
    constexpr uint32 PresencePercentSpan = 95;
    constexpr uint32 Percent = 100;
    constexpr uint32 SharedLayerCounts = 3;
    for (int32 batchIndex = 0; batchIndex < BatchCount; ++batchIndex) {
        const uint32 presencePercent = MinPresencePercent + random.Next() % PresencePercentSpan;
        WeightmapTestSpec specs[UeMaxComponents];
        usize specCount = 0;
        for (int32 y = 0; y < UeGridSide; ++y) {
            for (int32 x = 0; x < UeGridSide; ++x) {
                if (random.Next() % Percent >= presencePercent) {
                    continue;
                }

                WeightmapTestSpec& spec = specs[specCount++];
                spec.coordinate = IntVec2(x, y);
                spec.layerCount = random.Next() % 2 == 0
                                      ? static_cast<int32>(1 + random.Next() % SharedLayerCounts)
                                      : static_cast<int32>(random.Next() % (UeMaxLayers + 1));
                spec.nonzeroMask = random.Next() | random.Next(); // 대략 3/4이 0이 아님
            }
        }

        // 입력 순서를 섞는다(Fisher–Yates).
        for (usize index = specCount; index > 1; --index) {
            const usize other = random.Next() % index;
            const WeightmapTestSpec swapped = specs[index - 1];
            specs[index - 1] = specs[other];
            specs[other] = swapped;
        }

        WeightmapTestBatch batch(allocator);
        REQUIRE(BuildWeightmapBatch(texels, Span<const WeightmapTestSpec>(specs, specCount), random,
                                    batch));
        auto layout = TerrainWeightmapLayout::Create(texels, batch.Inputs());
        REQUIRE(layout);
        // 참조 결과는 커서 정적이고, 텍스처 칸은 만들 때 다시 쓰므로 수와 component만 비운다.
        static UeAllocationResult ue;
        ue.textureCount = 0;
        for (UeComponentResult& component : ue.components) {
            component = UeComponentResult();
        }

        UeAllocateWeightmaps(batch.Inputs(), ue);
        int32 mismatchIndex = 0;
        const char* mismatch = LayoutUeMismatch(layout.Value(), ue, specCount, mismatchIndex);
        if (mismatch != nullptr) {
            fprintf(stderr, "    layout differs from UE import: batch %d, %s %d\n", batchIndex,
                    mismatch, mismatchIndex);
            CHECK(mismatch == nullptr);
            return;
        }
    }
}

// 텍스처 조립: channel byte 자리·규칙 1 배치·빈 channel 0, 주인이 여럿인 텍스처의 mip이 channel마다
// 따로 구한 값과 같다.
TEST(TerrainTools_WeightmapTextureAssembly) {
    SystemAllocator allocator;
    WeightmapTestRandom random;
    const int32 sizes[][2] = {{7, 1}, {15, 2}, {63, 2}};
    for (const auto& size : sizes) {
        const TerrainComponentTexels texels = MakeWeightmapTexels(size[0], size[1]);
        const WeightmapTestSpec specs[] = {
            {IntVec2(0, 0), 5, 0x1Fu}, {IntVec2(1, 0), 2, 0x3u}, {IntVec2(0, 1), 1, 0x1u}};
        WeightmapTestBatch batch(allocator);
        REQUIRE(BuildWeightmapBatch(texels, Span<const WeightmapTestSpec>(specs), random, batch));
        auto layout = TerrainWeightmapLayout::Create(texels, batch.Inputs());
        REQUIRE(layout);
        // (0, 0): 4 + 1 → 텍스처 0 꽉 참, 텍스처 1에 1개. (1, 0): 텍스처 1에 2개 더. (0, 1): 1개
        // 더.
        REQUIRE(layout.Value().Textures().Size() == 2);
        CHECK(layout.Value().Textures()[1].channelsInUse == 4);

        const usize chainBytes = texels.MipChainByteSize();
        const int32 side = texels.ComponentTexels();
        const int32 subsectionTexels = texels.SubsectionTexels();
        const usize verticesPerSide = static_cast<usize>(texels.VerticesPerSide());
        for (const TerrainWeightmapTexture& texture : layout.Value().Textures()) {
            Array<uint8> chain(allocator);
            REQUIRE(chain.TryResize(chainBytes));
            REQUIRE(TerrainRenderData::BuildWeightmapMips(texels, texture, batch.Inputs(),
                                                          chain.View()));
            for (int32 channel = 0; channel < ChannelCount; ++channel) {
                const usize channelByte = TerrainRenderData::WeightChannelByte(channel);
                const bool used = channel < texture.channelsInUse;
                // 한 channel만 든 사슬을 따로 만들어 mip 전체를 대조한다.
                Array<uint8> single(allocator);
                REQUIRE(single.TryResize(chainBytes));
                for (int32 y = 0; y < side; ++y) {
                    const usize vertexY =
                        static_cast<usize>((y / subsectionTexels) * size[0] + y % subsectionTexels);
                    for (int32 x = 0; x < side; ++x) {
                        const usize vertexX = static_cast<usize>((x / subsectionTexels) * size[0] +
                                                                 x % subsectionTexels);
                        uint8 expected = 0;
                        if (used) {
                            const TerrainWeightmapChannelOwner& owner = texture.channels[channel];
                            const auto& layers =
                                batch.inputs[static_cast<usize>(owner.componentIndex)].layers;
                            expected = layers[static_cast<usize>(owner.layerIndex)]
                                             [vertexY * verticesPerSide + vertexX];
                        }

                        const usize texel = (static_cast<usize>(y) * static_cast<usize>(side) +
                                             static_cast<usize>(x)) *
                                            TerrainComponentTexels::BytesPerTexel;
                        if (chain[texel + channelByte] != expected) {
                            CHECK(chain[texel + channelByte] == expected);
                            return;
                        }

                        single[texel + channelByte] = expected;
                    }
                }

                REQUIRE(TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap,
                                                        single.View()));
                for (usize offset = channelByte; offset < chainBytes;
                     offset += TerrainComponentTexels::BytesPerTexel) {
                    if (chain[offset] != single[offset]) {
                        CHECK(chain[offset] == single[offset]);
                        return;
                    }
                }
            }
        }
    }
}

TEST(TerrainTools_WeightmapRejectInvalidArguments) {
    SystemAllocator allocator;
    WeightmapTestRandom random;
    const TerrainComponentTexels texels = MakeWeightmapTexels(7, 1);
    const WeightmapTestSpec specs[] = {{IntVec2(0, 0), 2, 0x3u}, {IntVec2(1, 0), 1, 0x1u}};
    WeightmapTestBatch batch(allocator);
    REQUIRE(BuildWeightmapBatch(texels, Span<const WeightmapTestSpec>(specs), random, batch));

    // 배치 입력.
    CHECK(TerrainWeightmapLayout::Create(TerrainComponentTexels(), batch.Inputs()).Error() ==
          ErrorCode::InvalidArgument);
    const IntVec2 badCoordinates[] = {IntVec2(-1, 0), IntVec2(0, -1), IntVec2(256, 0),
                                      IntVec2(0, 256), IntVec2(0, 0)};
    for (const IntVec2 coordinate : badCoordinates) {
        const IntVec2 saved = batch.inputs[1].coordinate;
        batch.inputs[1].coordinate = coordinate; // (0, 0)은 같은 좌표 두 번
        CHECK(TerrainWeightmapLayout::Create(texels, batch.Inputs()).Error() ==
              ErrorCode::InvalidArgument);
        batch.inputs[1].coordinate = saved;
    }

    batch.inputs[1].coordinate = IntVec2(255, 255);
    CHECK(TerrainWeightmapLayout::Create(texels, batch.Inputs()));
    batch.inputs[1].coordinate = IntVec2(1, 0);

    const Span<const uint8> savedPlane = batch.planes[1];
    batch.planes[1] = savedPlane.Mid(0, savedPlane.Size() - 1);
    CHECK(TerrainWeightmapLayout::Create(texels, batch.Inputs()).Error() ==
          ErrorCode::InvalidArgument);
    batch.planes[1] = savedPlane;

    auto layout = TerrainWeightmapLayout::Create(texels, batch.Inputs());
    REQUIRE(layout);
    REQUIRE(layout.Value().Textures().Size() == 1);
    const TerrainWeightmapTexture good = layout.Value().Textures()[0];

    // 텍스처 조립 입력. 실패하면 사슬은 바뀌지 않는다.
    Array<uint8> chain(allocator);
    REQUIRE(chain.TryResize(texels.MipChainByteSize()));
    constexpr uint8 Sentinel = 0xA5;
    for (uint8& byte : chain) {
        byte = Sentinel;
    }

    const auto rejects = [&](const TerrainComponentTexels& useTexels,
                             const TerrainWeightmapTexture& texture, Span<uint8> target) noexcept {
        return TerrainRenderData::BuildWeightmapMips(useTexels, texture, batch.Inputs(), target)
                   .Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects(TerrainComponentTexels(), good, chain.View()));
    CHECK(rejects(texels, good, chain.View().Mid(0, chain.Size() - 1)));
    TerrainWeightmapTexture bad = good;
    bad.channelsInUse = 5;
    CHECK(rejects(texels, bad, chain.View()));
    bad = good;
    bad.channelsInUse = -1;
    CHECK(rejects(texels, bad, chain.View()));
    bad = good;
    bad.channels[0].componentIndex = 2;
    CHECK(rejects(texels, bad, chain.View()));
    bad = good;
    bad.channels[0].layerIndex = 2;
    CHECK(rejects(texels, bad, chain.View()));
    bad = good;
    bad.channels[0].componentIndex = NoOwner;
    CHECK(rejects(texels, bad, chain.View()));
    bad = good;
    bad.channels[3].componentIndex = 0; // 쓰지 않는 channel에 주인
    CHECK(rejects(texels, bad, chain.View()));
    bad = good;
    bad.channels[3].layerIndex = 0;
    CHECK(rejects(texels, bad, chain.View()));
    batch.planes[0] = savedPlane.Mid(0, 1);
    CHECK(rejects(texels, good, chain.View()));
    batch.planes[0] = Span<const uint8>(batch.storage.Data(), texels.VertexCount());

    bool unchanged = true;
    for (const uint8 byte : chain) {
        unchanged = unchanged && byte == Sentinel;
    }

    CHECK(unchanged);
    CHECK(TerrainRenderData::BuildWeightmapMips(texels, good, batch.Inputs(), chain.View()));
}

} // namespace rocks::test::terrain_weightmap_tests_file
