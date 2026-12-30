// 할당 파일(.rigl) 시험(Docs/Design/Ignis 14.15.2·14.15.10절): 쓰고 읽은 값이 같은지, 헤더의 칸마다
// 조건을 읽는지, 손상과 잘림을 찾는지, 규칙에 맞지 않는 값을 쓰지 않는지 본다.
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::baked_allocation_file_tests_file {

namespace {

constexpr uint32 Width = 4;
constexpr uint32 Height = 3;
constexpr uint32 LightCount = 6;
constexpr uint32 UsedChannel = 2;
constexpr usize ColorBytes = 4;

bool Fill(Array<uint8>& out, usize count, uint32 seed) noexcept {
    if (!out.TryResize(count)) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        out[index] = static_cast<uint8>(seed + index * 7);
    }

    return true;
}

// 모든 라이트맵 층과 그림자 채널 하나가 있는 할당이다.
bool FillAll(BakedAllocation& baked) noexcept {
    baked.key.sceneRevision.bytes[0] = 1;
    baked.key.postProcessVersion = 2;
    baked.key.denoiser.bytes[1] = 3;
    baked.key.allocation = 4;
    baked.key.width = Width;
    baked.key.height = Height;
    baked.key.units.bytes[2] = 5;
    baked.layers = BakedHighQualityLayer | BakedLowQualityLayer | BakedSkyOcclusionLayer |
                   BakedShadowLayer(UsedChannel);
    baked.coveredTexels = 9;
    baked.invalidTexels = 2;
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        const auto value = static_cast<float>(index + 1);
        baked.quantization.scaleVectors[index] = Vec4(value, 0.5f, 0.25f, -value);
        baked.quantization.addVectors[index] = Vec4(-0.125f, value, 0.0f, 0.75f);
    }

    baked.invUniformPenumbraSize = Vec4(0.0f, 0.0f, 20.0f, 0.0f);
    const uint32 relevant[] = {0, 3};
    const uint32 irrelevant[] = {1, 2, 5};
    const usize texels = baked.TexelCount();
    bool isFilled = baked.relevantStaticLights.TryAppend(Span<const uint32>(relevant)) &&
                    baked.irrelevantLights.TryAppend(Span<const uint32>(irrelevant)) &&
                    baked.coverage.TryResize(texels) &&
                    Fill(baked.skyOcclusion, texels * ColorBytes, 90) &&
                    Fill(baked.shadows[UsedChannel], texels, 50);
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        isFilled = isFilled && Fill(baked.coefficients[index], texels * ColorBytes, index * 11);
    }

    for (usize texel = 0; isFilled && texel < texels; ++texel) {
        baked.coverage[texel] = static_cast<uint8>(
            (texel % 2 != 0 ? BakedLightmapCoverage : 0) |
            (texel % 3 != 0 ? static_cast<uint8>(BakedShadowLayer(UsedChannel)) : 0));
    }

    return isFilled;
}

template <class T>
bool IsSame(const Array<T>& left, const Array<T>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryCompare(left.Data(), right.Data(), left.Size() * sizeof(T)) == 0);
}

bool IsSame(const BakedAllocation& left, const BakedAllocation& right) noexcept {
    bool isSame =
        left.key == right.key && left.layers == right.layers &&
        left.coveredTexels == right.coveredTexels && left.invalidTexels == right.invalidTexels &&
        platform::MemoryCompare(&left.quantization, &right.quantization,
                                sizeof(left.quantization)) == 0 &&
        left.invUniformPenumbraSize == right.invUniformPenumbraSize &&
        IsSame(left.relevantStaticLights, right.relevantStaticLights) &&
        IsSame(left.irrelevantLights, right.irrelevantLights) &&
        IsSame(left.coverage, right.coverage) && IsSame(left.skyOcclusion, right.skyOcclusion);
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        isSame = isSame && IsSame(left.coefficients[index], right.coefficients[index]);
    }

    for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
        isSame = isSame && IsSame(left.shadows[channel], right.shadows[channel]);
    }

    return isSame;
}

} // namespace

TEST(BakedAllocationFile_RoundTripIsExact) {
    SystemAllocator allocator;
    BakedAllocation baked(allocator);
    REQUIRE(FillAll(baked));
    Array<uint8> bytes(allocator);
    auto hash = WriteBakedAllocationFile(baked, bytes);
    REQUIRE(hash);
    CHECK(bytes.Size() >= BakedAllocationFileMinBytes);
    CHECK(bytes.Size() <= MaxBakedAllocationFileBytes(Width, Height, LightCount));

    auto read = ReadBakedAllocationFile(bytes.View(), LightCount, allocator);
    REQUIRE(read);
    CHECK(read.Value().hash == hash.Value());
    CHECK(IsSame(read.Value().baked, baked));

    // 부모는 파일 끝만 읽고 해시를 얻는다.
    auto tail = ReadBakeUnitFileHash(
        bytes.View().Slice(bytes.Size() - BakeUnitFileMinBytes, BakeUnitFileMinBytes));
    REQUIRE(tail);
    CHECK(tail.Value() == hash.Value());

    // 같은 값은 같은 byte다.
    Array<uint8> again(allocator);
    REQUIRE(WriteBakedAllocationFile(read.Value().baked, again));
    CHECK(IsSame(bytes, again));
}

// 구웠지만 빛이 없는 할당은 층 없이 목록만 적는다.
TEST(BakedAllocationFile_KeepsAllocationWithoutLayers) {
    SystemAllocator allocator;
    BakedAllocation baked(allocator);
    baked.key.width = Width;
    baked.key.height = Height;
    baked.coveredTexels = 3;
    REQUIRE(baked.irrelevantLights.TryPushBack(uint32{4}));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakedAllocationFile(baked, bytes));
    auto read = ReadBakedAllocationFile(bytes.View(), LightCount, allocator);
    REQUIRE(read);
    CHECK(IsSame(read.Value().baked, baked));
}

// 헤더만 읽은 조건은 칸이 하나만 달라도 다르다.
TEST(BakedAllocationFile_KeyNamesEveryCondition) {
    SystemAllocator allocator;
    BakedAllocation baked(allocator);
    REQUIRE(FillAll(baked));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakedAllocationFile(baked, bytes));
    auto key = ReadBakedAllocationKey(bytes.View());
    REQUIRE(key);
    CHECK(key.Value() == baked.key);

    constexpr uint32 Conditions = 5;
    for (uint32 condition = 0; condition < Conditions; ++condition) {
        BakedAllocation other(allocator);
        REQUIRE(FillAll(other));
        switch (condition) {
        case 0:
            other.key.sceneRevision.bytes[31] ^= 1;
            break;
        case 1:
            ++other.key.postProcessVersion;
            break;
        case 2:
            other.key.denoiser.bytes[31] ^= 1;
            break;
        case 3:
            ++other.key.allocation;
            break;
        default:
            other.key.units.bytes[31] ^= 1;
            break;
        }

        Array<uint8> otherBytes(allocator);
        REQUIRE(WriteBakedAllocationFile(other, otherBytes));
        auto otherKey = ReadBakedAllocationKey(otherBytes.View());
        REQUIRE(otherKey);
        CHECK(otherKey.Value() == other.key);
        CHECK(!(otherKey.Value() == baked.key));
        // 해시가 헤더까지 덮는다.
        auto hash = ReadBakeUnitFileHash(bytes.View());
        auto otherHash = ReadBakeUnitFileHash(otherBytes.View());
        REQUIRE((hash && otherHash));
        CHECK(hash.Value() != otherHash.Value());
    }
}

TEST(BakedAllocationFile_EveryDamagedByteIsFound) {
    SystemAllocator allocator;
    BakedAllocation baked(allocator);
    REQUIRE(FillAll(baked));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakedAllocationFile(baked, bytes));
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x01;
        const ErrorCode error =
            ReadBakedAllocationFile(bytes.View(), LightCount, allocator).Error();
        // 판은 매직 다음 4 byte다.
        const bool isVersion = index >= 4 && index < 8;
        CHECK(error == (isVersion ? ErrorCode::Unsupported : ErrorCode::CorruptData));
        bytes[index] ^= 0x01;
    }

    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(ReadBakedAllocationFile(bytes.View().Slice(0, size), LightCount, allocator).Error() ==
              ErrorCode::CorruptData);
    }

    // 장면에 없는 광원의 번호다.
    CHECK(ReadBakedAllocationFile(bytes.View(), LightCount - 1, allocator).Error() ==
          ErrorCode::CorruptData);
}

TEST(BakedAllocationFile_WriteRejectsWrongData) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    constexpr uint32 Cases = 10;
    for (uint32 index = 0; index < Cases; ++index) {
        BakedAllocation baked(allocator);
        REQUIRE(FillAll(baked));
        switch (index) {
        case 0:
            baked.key.width = 0;
            break;
        case 1:
            // HQ 없이 LQ만 있다.
            baked.layers &= ~BakedHighQualityLayer;
            break;
        case 2:
            baked.layers |= BakedAoMaterialMaskLayer;
            break;
        case 3:
            baked.invalidTexels = baked.coveredTexels + 1;
            break;
        case 4:
            REQUIRE(baked.coefficients[3].TryPopBack());
            break;
        case 5:
            // 없는 층의 덮음이다.
            baked.coverage[0] |= static_cast<uint8>(BakedShadowLayer(0));
            break;
        case 6:
            // 폭은 1 이하라 역수는 1 이상이다.
            baked.invUniformPenumbraSize.z = 0.5f;
            break;
        case 7:
            baked.invUniformPenumbraSize.x = 1.0f;
            break;
        case 8:
            baked.irrelevantLights[1] = baked.irrelevantLights[0];
            break;
        default:
            baked.shadows[0] = Array<uint8>(allocator);
            REQUIRE(baked.shadows[0].TryResize(baked.TexelCount()));
            break;
        }

        CHECK(WriteBakedAllocationFile(baked, bytes).Error() == ErrorCode::InvalidArgument);
        CHECK(bytes.IsEmpty());
    }
}

} // namespace rocks::ignis::test::baked_allocation_file_tests_file
