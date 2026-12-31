// 진행 중 미리보기의 형식 시험(Docs/Design/Ignis 14.20.4·14.20.5·14.20.10절): 양자화하지 않은
// texel을 셰이더와 같은 식으로 풀면 원래 빛이 나오는지, tile의 빈 texel 채우기, 묶음 파일의 왕복과
// 손상, 사건과 우선순위의 글자, 파일 이름을 본다.
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Preview/BakePreviewEvent.h>
#include <IgnisCore/Preview/BakePreviewFile.h>
#include <IgnisCore/Preview/BakePriority.h>
#include <IgnisCore/Preview/EncodeBakePreviewTile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

#include "BakeSerialSplitter.h"

namespace rocks::ignis::test::bake_preview_tests_file {

namespace {

constexpr uint32 Hq = LightmapHqCoefficientIndex;
// 셰이더(LightmapDecode.rsh)의 상수를 시험 안에 따로 쓴다.
constexpr float ShaderUnormMaximum = 255.0f;
constexpr float ShaderLogBlackPoint = 0.01858136f;

Vec4 AsHalf(const Vec4& value) noexcept {
    return Vec4(
        Float16::FromFloatClamped(value.x).ToFloat(), Float16::FromFloatClamped(value.y).ToFloat(),
        Float16::FromFloatClamped(value.z).ToFloat(), Float16::FromFloatClamped(value.w).ToFloat());
}

// 셰이더의 DecodeLightmapHighQuality를 옮긴 것이다. 텍스처가 byte가 아니라 half라 CPU의
// DecodeLightmapHq(byte 입력)를 쓰지 못한다.
Vec3 DecodeAsShader(const Vec4& color, const Vec4& direction, const LightmapQuantization& range,
                    const Vec3& normal) noexcept {
    float logL = color.w;
    logL += direction.w * (1.0f / ShaderUnormMaximum) - (0.5f / ShaderUnormMaximum);
    logL = logL * range.scaleVectors[Hq].w + range.addVectors[Hq].w;
    const Vec3 uvw(color.x * color.x * range.scaleVectors[Hq].x + range.addVectors[Hq].x,
                   color.y * color.y * range.scaleVectors[Hq].y + range.addVectors[Hq].y,
                   color.z * color.z * range.scaleVectors[Hq].z + range.addVectors[Hq].z);
    const Vec4& scale = range.scaleVectors[Hq + 1];
    const Vec4& add = range.addVectors[Hq + 1];
    const float directionality =
        (direction.x * scale.x + add.x) * normal.y + (direction.y * scale.y + add.y) * normal.z +
        (direction.z * scale.z + add.z) * normal.x + (direction.w * scale.w + add.w);
    const float luminance = platform::PlatformMath::Pow(2.0f, logL) - ShaderLogBlackPoint;
    return uvw * (luminance * math::Max(0.0f, directionality));
}

LightmapTexelValue TexelOf(const Vec3& color, const Vec3& direction) noexcept {
    LightmapTexelValue out;
    out.mapped = true;
    out.coefficients[Hq] = color;
    out.coefficients[Hq + 1] = direction;
    return out;
}

// half의 오차 안인지다. LogL은 16 아래에서 1 / 256 stop까지, √UVW는 상대 1 / 2048까지 어긋난다.
bool IsNear(float actual, float expected, float brightest) noexcept {
    constexpr float RelativeError = 0.006f;
    return math::Abs(actual - expected) <= brightest * RelativeError + 1.0e-4f;
}

void CheckDecodes(const LightmapTexelValue& texel) noexcept {
    const Vec3 normals[] = {Vec3::UnitX(), -Vec3::UnitY(), Vec3::UnitZ(), Vec3(0.6f, 0.0f, 0.8f)};
    const LightmapPreviewTexel encoded = EncodeLightmapPreviewTexel(texel);
    const LightmapQuantization range = LightmapPreviewQuantization();
    const Vec3& color = texel.coefficients[Hq];
    const Vec3& sh = texel.coefficients[Hq + 1];
    const float brightest = math::Max(color.x, math::Max(color.y, color.z));
    for (const Vec3& normal : normals) {
        const Vec3 decoded =
            DecodeAsShader(AsHalf(encoded.color), AsHalf(encoded.direction), range, normal);
        const Vec3 expected = color * math::Max(0.0f, sh.x * normal.y + sh.y * normal.z +
                                                          sh.z * normal.x + 0.282095f);
        CHECK(IsNear(decoded.x, expected.x, brightest));
        CHECK(IsNear(decoded.y, expected.y, brightest));
        CHECK(IsNear(decoded.z, expected.z, brightest));
    }
}

BakeAllocation AllocationOf(uint32 resolution) noexcept {
    BakeAllocation out;
    out.resolution = resolution;
    return out;
}

// 칸마다 다른 값이 든 tile이다.
BakePreviewTile MakeTile(uint32 allocation, const BakeTexelRect& rect, bool hasSky,
                         Allocator& allocator) noexcept {
    BakePreviewTile out(allocator);
    out.allocation = allocation;
    out.rect = rect;
    out.sampleCount = 16 + allocation;
    const usize texels = rect.TexelCount();
    CHECK((out.color.TryResize(texels * BakePreviewChannels) &&
           out.direction.TryResize(texels * BakePreviewChannels) &&
           out.skyOcclusion.TryResize(hasSky ? texels : 0)));
    for (usize index = 0; index < out.color.Size(); ++index) {
        out.color[index] = Float16::FromFloat(static_cast<float>(index) * 0.25f);
        out.direction[index] = Float16::FromFloat(-static_cast<float>(index) * 0.125f);
    }

    for (usize index = 0; index < out.skyOcclusion.Size(); ++index) {
        out.skyOcclusion[index] = Color{static_cast<uint8>(index), 2, 3, 4};
    }

    return out;
}

template <class T>
bool SameBytes(const Array<T>& left, const Array<T>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryCompare(left.Data(), right.Data(), left.Size() * sizeof(T)) == 0);
}

// tile 둘(하늘 가림이 있는 것과 없는 것)이 든 파일이다.
struct FileFixture {
    explicit FileFixture(Allocator& allocator) noexcept : file(allocator), bytes(allocator) {
        file.sceneRevision.bytes[5] = 7;
        file.number = 9;
        CHECK(file.tiles.TryPushBack(MakeTile(0, {0, 0, 5, 5}, false, allocator)));
        CHECK(file.tiles.TryPushBack(MakeTile(1, {64, 64, 6, 3}, true, allocator)));
        CHECK(WriteBakePreviewFile(file, bytes));
    }

    ErrorCode Read(Allocator& allocator) const noexcept {
        auto read = ReadBakePreviewFile(bytes.View(), file.sceneRevision,
                                        Span<const BakeAllocation>(allocations), allocator);
        return read ? ErrorCode::None : read.Error();
    }

    // 고친 tile들을 다시 쓴다.
    bool Rewrite() noexcept {
        return static_cast<bool>(WriteBakePreviewFile(file, bytes));
    }

    BakeAllocation allocations[2] = {AllocationOf(5), AllocationOf(70)};
    BakePreviewFile file;
    Array<uint8> bytes;
};

} // namespace

TEST(BakePreview_TexelDecodesLikeFinalLightmap) {
    RandomStream random(31);
    constexpr uint32 Texels = 256;
    for (uint32 index = 0; index < Texels; ++index) {
        // 밝기는 2⁻⁶에서 2¹²까지다.
        const float brightness =
            platform::PlatformMath::Pow(2.0f, random.NextFloatInRange(-6.0f, 12.0f));
        const Vec3 color(random.NextFloatInRange(0.05f, 1.0f), random.NextFloatInRange(0.05f, 1.0f),
                         random.NextFloatInRange(0.05f, 1.0f));
        const Vec3 direction(random.NextFloatInRange(-0.3f, 0.3f),
                             random.NextFloatInRange(-0.3f, 0.3f),
                             random.NextFloatInRange(-0.3f, 0.3f));
        CheckDecodes(TexelOf(color * brightness, direction));
    }

    // √UVW가 가장 큰 순수한 파랑과, 검은 texel이다.
    CheckDecodes(TexelOf(Vec3(0.0f, 0.0f, 5.0f), Vec3()));
    CheckDecodes(TexelOf(Vec3(), Vec3()));
}

TEST(BakePreview_TileFillsHolesInside) {
    SystemAllocator allocator;
    BakeSerialSplitter splitter;
    constexpr uint32 Width = 4;
    constexpr uint32 Height = 3;
    LightmapTexelValue texels[Width * Height];
    // 왼쪽 줄만 덮였다.
    for (uint32 y = 0; y < Height; ++y) {
        texels[y * Width] = TexelOf(Vec3(1.0f, 2.0f, 3.0f), Vec3(0.1f, 0.0f, 0.0f));
        texels[y * Width].skyOcclusion = Vec3(0.0f, 0.0f, 0.5f);
    }

    BakePreviewTile tile(allocator);
    tile.rect = {0, 0, Width, Height};
    REQUIRE(EncodeBakePreviewTile(Span<const LightmapTexelValue>(texels), true, splitter, tile) ==
            ErrorCode::None);
    REQUIRE(tile.color.Size() == Width * Height * BakePreviewChannels);
    REQUIRE(tile.skyOcclusion.Size() == Width * Height);
    const LightmapPreviewTexel lit = EncodeLightmapPreviewTexel(texels[0]);
    CHECK(tile.color[0] == Float16::FromFloatClamped(lit.color.x));
    CHECK(tile.color[3] == Float16::FromFloatClamped(lit.color.w));
    CHECK(tile.direction[0] == Float16::FromFloatClamped(lit.direction.x));
    CHECK(tile.direction[3] == Float16::FromFloat(0.5f));
    // 덮인 줄에 붙은 texel은 이웃의 값이다.
    CHECK(platform::MemoryCompare(&tile.color[BakePreviewChannels], tile.color.Data(),
                                  BakePreviewChannels * sizeof(Float16)) == 0);
    CHECK(platform::MemoryCompare(&tile.skyOcclusion[1], tile.skyOcclusion.Data(), sizeof(Color)) ==
          0);

    // 덮인 것이 없으면 검고, 하늘 가림을 두지 않으면 비어 있다.
    const LightmapTexelValue empty[Width * Height];
    REQUIRE(EncodeBakePreviewTile(Span<const LightmapTexelValue>(empty), false, splitter, tile) ==
            ErrorCode::None);
    const LightmapPreviewTexel black = EncodeLightmapPreviewTexel(LightmapTexelValue());
    CHECK(tile.color[0] == Float16::FromFloatClamped(black.color.x));
    CHECK(tile.color[3] == Float16::FromFloatClamped(black.color.w));
    CHECK(tile.skyOcclusion.IsEmpty());
    CHECK(EncodeBakePreviewTile(Span<const LightmapTexelValue>(empty, 3), false, splitter, tile) ==
          ErrorCode::InvalidArgument);
}

TEST(BakePreview_FileRoundTrips) {
    SystemAllocator allocator;
    const FileFixture fixture(allocator);
    CHECK(fixture.bytes.Size() < MaxBakePreviewFileBytes());
    auto read = ReadBakePreviewFile(fixture.bytes.View(), fixture.file.sceneRevision,
                                    Span<const BakeAllocation>(fixture.allocations), allocator);
    REQUIRE(read);
    CHECK(read.Value().number == fixture.file.number);
    CHECK(read.Value().sceneRevision == fixture.file.sceneRevision);
    REQUIRE(read.Value().tiles.Size() == fixture.file.tiles.Size());
    for (usize index = 0; index < fixture.file.tiles.Size(); ++index) {
        const BakePreviewTile& expected = fixture.file.tiles[index];
        const BakePreviewTile& tile = read.Value().tiles[index];
        CHECK(tile.allocation == expected.allocation);
        CHECK((tile.rect.x == expected.rect.x && tile.rect.y == expected.rect.y));
        CHECK((tile.rect.width == expected.rect.width && tile.rect.height == expected.rect.height));
        CHECK(tile.sampleCount == expected.sampleCount);
        CHECK(SameBytes(tile.color, expected.color));
        CHECK(SameBytes(tile.direction, expected.direction));
        CHECK(SameBytes(tile.skyOcclusion, expected.skyOcclusion));
    }
}

TEST(BakePreview_FileRejectsDamage) {
    SystemAllocator allocator;
    FileFixture fixture(allocator);
    // 어느 byte가 바뀌어도, 어디서 잘려도 받지 않는다. 판만 바뀌면 까닭이 다르다.
    constexpr usize VersionByte = 4;
    for (usize index = 0; index < fixture.bytes.Size(); index += index < 128 ? 1 : 97) {
        fixture.bytes[index] ^= 1;
        CHECK(fixture.Read(allocator) == (index >= VersionByte && index < VersionByte + 4
                                              ? ErrorCode::Unsupported
                                              : ErrorCode::CorruptData));
        fixture.bytes[index] ^= 1;
    }

    REQUIRE(fixture.Read(allocator) == ErrorCode::None);
    const usize sizes[] = {0, 47, 80, fixture.bytes.Size() - 1};
    for (const usize size : sizes) {
        CHECK(!ReadBakePreviewFile(fixture.bytes.View().Slice(0, size), fixture.file.sceneRevision,
                                   Span<const BakeAllocation>(fixture.allocations), allocator));
    }

    ContentHash otherScene = fixture.file.sceneRevision;
    otherScene.bytes[0] ^= 1;
    CHECK(!ReadBakePreviewFile(fixture.bytes.View(), otherScene,
                               Span<const BakeAllocation>(fixture.allocations), allocator));
}

TEST(BakePreview_FileRejectsTilesOutsideTheirAllocation) {
    SystemAllocator allocator;
    FileFixture fixture(allocator);
    BakePreviewTile& tile = fixture.file.tiles[1];
    // 할당 1은 한 변이 70이고 tile은 6 × 3이다.
    struct Corner {
        uint32 x;
        uint32 y;
    };

    const Corner outside[] = {{65, 64}, {64, 68}, {70, 0}, {0xffffffff, 0}, {0, 0xfffffffe}};
    for (const Corner& corner : outside) {
        tile.rect.x = corner.x;
        tile.rect.y = corner.y;
        REQUIRE(fixture.Rewrite());
        CHECK(fixture.Read(allocator) == ErrorCode::CorruptData);
    }

    tile.rect.x = 0;
    tile.rect.y = 0;
    REQUIRE(fixture.Rewrite());
    CHECK(fixture.Read(allocator) == ErrorCode::None);
    tile.allocation = 2;
    REQUIRE(fixture.Rewrite());
    CHECK(fixture.Read(allocator) == ErrorCode::CorruptData);

    // 쓰는 쪽은 배열의 크기와 tile 수가 맞지 않으면 쓰지 않는다.
    tile.allocation = 1;
    tile.rect.width = BakeTileSize + 1;
    CHECK(!fixture.Rewrite());
    tile.rect.width = 5;
    CHECK(!fixture.Rewrite());
    fixture.file.tiles.Clear();
    CHECK(!fixture.Rewrite());
    for (uint32 index = 0; index <= MaxBakePreviewTiles; ++index) {
        REQUIRE(fixture.file.tiles.TryPushBack(MakeTile(0, {0, 0, 1, 1}, false, allocator)));
    }

    CHECK(!fixture.Rewrite());
    REQUIRE(fixture.file.tiles.TryRemoveAt(0));
    CHECK(fixture.Rewrite());
    CHECK(fixture.Read(allocator) == ErrorCode::None);
}

TEST(BakePreview_EventText) {
    struct Case {
        BakePreviewEvent event;
        StringView text;
    };

    SystemAllocator allocator;
    const Case cases[] = {{{BakePreviewEventKind::Tiles, 17}, "17 tiles"},
                          {{BakePreviewEventKind::Volume, 4294967295}, "4294967295 volume"},
                          {{BakePreviewEventKind::Initial, 0}, "0 initial 0"},
                          {{BakePreviewEventKind::Initial, 1}, "0 initial 1"},
                          {{BakePreviewEventKind::Stopped, 0}, "0 stopped"}};
    for (const Case& item : cases) {
        auto text = FormatBakePreviewEvent(item.event, allocator);
        REQUIRE(text);
        CHECK(text.Value().View() == item.text);
        auto parsed = ParseBakePreviewEvent(item.text);
        REQUIRE(parsed);
        CHECK(parsed.Value() == item.event);
    }

    const StringView wrong[] = {
        "",          " tiles",      "0 tiles",     "01 tiles",         "+1 tiles",
        "1  tiles",  "1 Tiles",     "1 tiles ",    "4294967296 tiles", "volume",
        "0 volume",  "0 initial",   "0 initial 2", "0 initial 01",     "1 initial 1",
        "1 stopped", "0 stopped 1", "3 other"};
    for (const StringView text : wrong) {
        CHECK(!ParseBakePreviewEvent(text));
    }
}

TEST(BakePreview_PriorityText) {
    SystemAllocator allocator;
    Array<uint32> parsed(allocator);
    const uint32 allocations[] = {12, 0, 4294967295, 12};
    auto text = FormatBakePriority(Span<const uint32>(allocations), allocator);
    REQUIRE(text);
    CHECK(text.Value().View() == "12 0 4294967295 12");
    REQUIRE(ParseBakePriority(text.Value().View(), parsed));
    REQUIRE(parsed.Size() == 4);
    for (usize index = 0; index < parsed.Size(); ++index) {
        CHECK(parsed[index] == allocations[index]);
    }

    // 잘못된 글자는 앞의 목록을 그대로 둔다.
    const StringView wrong[] = {" ", " 1", "1 ", "1  2", "1,2", "-1", "+1", "4294967296", "1 x"};
    for (const StringView item : wrong) {
        CHECK(!ParseBakePriority(item, parsed));
        CHECK(parsed.Size() == 4);
    }

    auto empty = FormatBakePriority({}, allocator);
    REQUIRE(empty);
    CHECK(empty.Value().View().IsEmpty());
    REQUIRE(ParseBakePriority("", parsed));
    CHECK(parsed.IsEmpty());
}

TEST(BakePreview_FileNames) {
    SystemAllocator allocator;
    auto tiles = BakePreviewTilesFileName(18, allocator);
    auto volume = BakePreviewVolumeFileName(0x1f, allocator);
    REQUIRE(tiles);
    REQUIRE(volume);
    CHECK(tiles.Value().View() == "00000012.tiles");
    CHECK(volume.Value().View() == "0000001f.volume");
    CHECK(MatchBakePreviewTilesFileName(tiles.Value().View()).number == 18);
    CHECK(MatchBakePreviewVolumeFileName(volume.Value().View()).number == 0x1f);
    CHECK(MatchBakePreviewTilesFileName("00000012.tiles.99.tmp").isTemporary);
    CHECK(!MatchBakePreviewTilesFileName(volume.Value().View()).isMatch);
    CHECK(!MatchBakePreviewVolumeFileName(tiles.Value().View()).isMatch);
    // 단위 파일과 섞이지 않는다.
    CHECK(!MatchBakeUnitFileName(tiles.Value().View()).isMatch);
}

// 미리보기가 거절된 뒤에도 나중의 거절이 진단에 남는다.
TEST(BakePreview_ForgottenRefusalMakesRoomForTheNext) {
    BakeMemoryBudget budget(100);
    REQUIRE(budget.TryReserve(60));
    CHECK(!budget.TryReserve(50));
    CHECK((budget.WasRefused() && budget.RefusedRequestBytes() == 50));
    CHECK(!budget.TryReserve(70));
    CHECK(budget.RefusedRequestBytes() == 50);
    budget.ForgetRefusal();
    CHECK(!budget.WasRefused());
    CHECK(budget.UsedBytes() == 60);
    budget.Release(10);
    CHECK(!budget.TryReserve(80));
    CHECK((budget.WasRefused() && budget.RefusedRequestBytes() == 80));
    CHECK(budget.RefusedUsedBytes() == 50);
}

} // namespace rocks::ignis::test::bake_preview_tests_file
