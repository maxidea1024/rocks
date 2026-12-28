// 볼륨 파일을 읽어 저장할 Level마다 나누는 시험이다(Docs/Design/Ignis 14.18.8·14.18.10절). 나눈
// 몫을 렌더러와 같은 규칙으로 다시 합쳐 나누기 전과 견준다.
#include "../../IgnisRunner/Tests/BakeRunFolder.h"
#include "../Private/Lightmap/VolumeAtlasLayout.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/ReadBakedVolume.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <TestSupport/Test.h>

namespace rocks::read_baked_volume_test {

namespace {

constexpr AssetId MainLevel{Guid{0x564f4c0000ull, 1}};
constexpr AssetId SubLevel{Guid{0x564f4c0000ull, 2}};
constexpr Guid FirstPlacement{0x504c4143ull, 1};
constexpr Guid SecondPlacement{0x504c4143ull, 2};
// 장면의 Level 번호다. 번호 1은 저장하지 않은 Level이고 벽돌이 없다.
constexpr uint32 SubNumber = 2;
constexpr uint32 SecondPlacementNumber = 3;
constexpr uint32 FirstPlacementNumber = 4;
constexpr usize ColorBytes = 4;
constexpr int32 AxisBricks = 256;

String VolumeName(Allocator& allocator) noexcept {
    auto name =
        TryFormat(allocator, "{}/{}", ignis::BakeAllocationFolderName, ignis::BakeVolumeFileName);
    CHECK(name);
    return Move(name.Value());
}

// 가장 거친 벽돌 여섯을 단계 0까지 나눈 볼륨과 그 결과 폴더다. 축마다 칸 수가 다르고, 주 Level의
// 벽돌이 256개를 넘어 atlas가 여러 줄이다.
struct VolumeResult {
    explicit VolumeResult(Allocator& allocator, bool hasSkyLayer = true) noexcept
        : folder(allocator), result(allocator), baked(allocator), memory(allocator) {
        extracted.mainLevel = MainLevel;
        for (const BakeTargetLevel& level :
             {BakeTargetLevel{MainLevel, Guid{}}, BakeTargetLevel{},
              BakeTargetLevel{SubLevel, Guid{}}, BakeTargetLevel{SubLevel, SecondPlacement},
              BakeTargetLevel{SubLevel, FirstPlacement}}) {
            CHECK(extracted.levels.TryPushBack(level));
        }

        CHECK((extracted.publishLevels.TryPushBack(MainLevel) &&
               extracted.publishLevels.TryPushBack(SubLevel)));
        result.sceneRevision.bytes[2] = 5;
        baked.key.sceneRevision = result.sceneRevision;
        baked.first = ignis::BakeVolumeGridPoint{-12, 2, 1};
        baked.cellSize = 25.0;
        baked.indexCells = IntVec3(32, 16, 48);
        baked.hasSkyLayer = hasSkyLayer;
        baked.invalidSamples = 13;
        baked.buriedBricks = 17;
        baked.trimmedBricks = 19;
        AddBricks();
        FillTexels();
        CHECK(Write());
    }

    void AddBricks() noexcept {
        for (uint32 step = ignis::BakeVolumeStepCount; step-- > 0;) {
            const int32 stride = ignis::BakeVolumeBrickCells(step);
            for (int32 z = 0; z < baked.indexCells.z; z += stride) {
                for (int32 y = 0; y < baked.indexCells.y; y += stride) {
                    for (int32 x = 0; x < baked.indexCells.x; x += stride) {
                        ignis::BakeVolumeBrick brick;
                        brick.cell = IntVec3(x, y, z);
                        brick.step = step;
                        // 단계 0은 아래 여덟 칸에만 있다.
                        if (step > 0 || z < 8) {
                            brick.level = step > 0 ? 0 : LevelAt(brick.cell);
                            CHECK(baked.bricks.TryPushBack(brick));
                        }
                    }
                }
            }
        }
    }

    static uint32 LevelAt(const IntVec3& cell) noexcept {
        if (cell.x < 28) {
            return 0;
        }

        return cell.y < 8 ? SubNumber : cell.y < 12 ? FirstPlacementNumber : SecondPlacementNumber;
    }

    void FillTexels() noexcept {
        RandomStream random(7);
        const auto next = [&]() noexcept {
            return static_cast<uint8>(random.NextUInt32Below(256));
        };
        const auto color = [&]() noexcept {
            const uint8 r = next();
            const uint8 g = next();
            const uint8 b = next();
            const uint8 a = next();
            return Color(r, g, b, a);
        };
        CHECK(baked.texels.TryResize(baked.bricks.Size() * ignis::BakedVolumeBrickTexels));
        for (VolumeLightmapTexel& texel : baked.texels) {
            const float r = random.NextFloat01();
            const float g = random.NextFloat01();
            const float b = random.NextFloat01();
            texel.ambient = Float3Packed::FromVector(Vec3(r, g, b));
            for (Color& coefficient : texel.shCoefficients) {
                coefficient = color();
            }

            texel.skyBentNormal = baked.hasSkyLayer ? color() : Color(0, 0, 0, 0);
            texel.directionalLightShadowing = next();
        }
    }

    // 파일을 쓰고 그 해시를 결과에 적는다.
    bool Write() noexcept {
        Array<uint8> bytes(memory);
        auto hash = ignis::WriteBakedVolumeFile(baked, bytes);
        if (!hash) {
            return false;
        }

        result.volume = hash.Value();
        return folder.WriteOut(VolumeName(memory).View(), bytes.View());
    }

    ErrorCode Read(BakedVolumeParts& out,
                   Array<ignis::BakeRunDiagnostic>& diagnostics) const noexcept {
        return ReadBakedVolume(extracted, result, folder.Out(), out, diagnostics).Error();
    }

    ignis::test::BakeRunFolder folder;
    BakeExtractResult extracted;
    ignis::BakeResultFile result;
    ignis::BakedVolume baked;
    Allocator& memory;
};

usize IndexOf(const IntVec3& at, const IntVec3& size) noexcept {
    return static_cast<usize>(at.x) +
           static_cast<usize>(size.x) *
               (static_cast<usize>(at.y) + static_cast<usize>(size.y) * static_cast<usize>(at.z));
}

bool SameColor(const Array<uint8>& layer, usize texel, const Color& color) noexcept {
    const uint8* const bytes = layer.Data() + texel * ColorBytes;
    return Color(bytes[0], bytes[1], bytes[2], bytes[3]) == color;
}

// part의 atlas 자리 slot에 볼륨의 벽돌 number가 그대로 있는지다.
bool HasBrick(const BakedVolumePart& part, const IntVec3& slot, const ignis::BakedVolume& baked,
              uint32 number) noexcept {
    constexpr int32 Size = ignis::BakedVolumeBrickSize;
    const IntVec3 atlas = part.atlasBricks * Size;
    if (slot.x >= part.atlasBricks.x || slot.y >= part.atlasBricks.y ||
        slot.z >= part.atlasBricks.z || part.skyBentNormal.IsEmpty() == baked.hasSkyLayer) {
        return false;
    }

    bool isSame = true;
    const VolumeLightmapTexel* texel =
        baked.texels.Data() + static_cast<usize>(number) * ignis::BakedVolumeBrickTexels;
    for (int32 z = 0; z < Size; ++z) {
        for (int32 y = 0; y < Size; ++y) {
            for (int32 x = 0; x < Size; ++x, ++texel) {
                const usize at = IndexOf(slot * Size + IntVec3(x, y, z), atlas);
                const uint8* const ambient = part.ambientVector.Data() + at * ColorBytes;
                const uint32 bits = uint32{ambient[0]} | uint32{ambient[1]} << 8 |
                                    uint32{ambient[2]} << 16 | uint32{ambient[3]} << 24;
                isSame =
                    isSame && bits == texel->ambient.bits &&
                    part.directionalLightShadowing[at] == texel->directionalLightShadowing &&
                    (!baked.hasSkyLayer || SameColor(part.skyBentNormal, at, texel->skyBentNormal));
                for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
                    isSame = isSame && SameColor(part.shCoefficients[layer], at,
                                                 texel->shCoefficients[layer]);
                }
            }
        }
    }

    return isSame;
}

// 합친 색인의 한 칸이다.
struct MergedCell {
    const BakedVolumePart* part = nullptr;
    IntVec3 slot;
};

// 몫을 렌더러처럼 합친 칸마다, hasLevel(번호)이 참인 Level의 벽돌만 남긴 볼륨에서 가장 고운
// 벽돌이 있는지다. 없는 Level의 자리에는 부모가 있어야 한다.
template <class Predicate>
bool MergesTo(const BakedVolumeParts& volume, const ignis::BakedVolume& baked,
              const Predicate& hasLevel) noexcept {
    SystemAllocator allocator;
    const IntVec3 cells = volume.indexCells;
    const usize count = volume.mainIndirection.Size() / ColorBytes;
    Array<MergedCell> merged(allocator);
    Array<uint32> expected(allocator);
    if (volume.parts.IsEmpty() || !volume.parts[0].isMain || !(cells == baked.indexCells) ||
        count != 32 * 16 * 48 || !merged.TryResize(count) || !expected.TryResize(count)) {
        return false;
    }

    for (uint32 number = 0; number < baked.bricks.Size(); ++number) {
        const ignis::BakeVolumeBrick& brick = baked.bricks[number];
        const int32 size = ignis::BakeVolumeBrickCells(brick.step);
        for (int32 z = 0; z < size && hasLevel(brick.level); ++z) {
            for (int32 y = 0; y < size; ++y) {
                for (int32 x = 0; x < size; ++x) {
                    expected[IndexOf(brick.cell + IntVec3(x, y, z), cells)] = number;
                }
            }
        }
    }

    for (usize cell = 0; cell < count; ++cell) {
        const uint8* const bytes = volume.mainIndirection.Data() + cell * ColorBytes;
        merged[cell] = {&volume.parts[0], IntVec3(bytes[0], bytes[1], bytes[2])};
    }

    for (const BakedVolumePart& part : volume.parts) {
        for (usize brick = 0; brick < part.brickCells.Size(); ++brick) {
            const auto number = static_cast<int32>(brick);
            merged[IndexOf(part.brickCells[brick], cells)] = {
                &part, IntVec3(number % AxisBricks, number / AxisBricks, 0)};
        }
    }

    for (usize cell = 0; cell < count; ++cell) {
        if (!HasBrick(*merged[cell].part, merged[cell].slot, baked, expected[cell])) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ReadBakedVolume_PartsMergeToTheWhole) {
    for (const bool hasSkyLayer : {true, false}) {
        SystemAllocator allocator;
        const VolumeResult scene(allocator, hasSkyLayer);
        BakedVolumeParts volume;
        Array<ignis::BakeRunDiagnostic> diagnostics(allocator);
        REQUIRE(scene.Read(volume, diagnostics) == ErrorCode::None);
        CHECK(diagnostics.IsEmpty());
        CHECK(!volume.IsEmpty());
        CHECK(volume.bounds.min == scene.baked.WorldMinimum());
        CHECK(volume.bounds.max == scene.baked.WorldMaximum());
        CHECK(volume.statistics.bricks == scene.baked.bricks.Size());
        CHECK((volume.statistics.invalidSamples == 13 && volume.statistics.buriedBricks == 17 &&
               volume.statistics.trimmedBricks == 19));

        // 배치의 몫은 주 Level 뒤에 Guid 순으로 온다. 벽돌이 없는 Level은 몫도 없다.
        REQUIRE(volume.parts.Size() == 4);
        const Guid instances[] = {Guid{}, FirstPlacement, SecondPlacement, Guid{}};
        const uint32 levels[] = {0, 0, 0, 1};
        const uint32 bricks[] = {6 + 6 * 64 + 28 * 16 * 8, 128, 128, 256};
        const IntVec3 atlases[] = {IntVec3(256, 16, 1), IntVec3(128, 1, 1), IntVec3(128, 1, 1),
                                   IntVec3(256, 1, 1)};
        for (usize index = 0; index < volume.parts.Size(); ++index) {
            const BakedVolumePart& part = volume.parts[index];
            CHECK((part.level == levels[index] && part.levelInstance == instances[index]));
            CHECK(part.isMain == (index == 0));
            CHECK(part.brickCount == bricks[index]);
            CHECK(part.atlasBricks == atlases[index]);
            CHECK(part.brickCells.Size() == (part.isMain ? 0 : part.brickCount));
            const uint64 texels = static_cast<uint64>(part.atlasBricks.x) *
                                  static_cast<uint64>(part.atlasBricks.y) *
                                  ignis::BakedVolumeBrickTexels;
            CHECK(part.LayerBytes() == texels * (hasSkyLayer ? 33 : 29));
        }

        CHECK(MergesTo(volume, scene.baked, [](uint32) noexcept { return true; }));

        // 몫 하나가 없으면 그 자리는 부모의 값이다.
        (void)volume.parts.TryPopBack();
        CHECK(MergesTo(volume, scene.baked,
                       [](uint32 level) noexcept { return level != SubNumber; }));
    }
}

// 벽돌이 한 줄, 한 면을 채우고 넘치는 자리다.
TEST(ReadBakedVolume_AtlasFillsRowsThenSlices) {
    using bake_publish::VolumeAtlasBricks;
    using bake_publish::VolumeAtlasSlot;
    struct Case {
        uint32 count;
        IntVec3 size;
        IntVec3 last;
    };
    const Case cases[] = {{1, IntVec3(1, 1, 1), IntVec3(0, 0, 0)},
                          {256, IntVec3(256, 1, 1), IntVec3(255, 0, 0)},
                          {257, IntVec3(256, 2, 1), IntVec3(0, 1, 0)},
                          {65536, IntVec3(256, 256, 1), IntVec3(255, 255, 0)},
                          {65537, IntVec3(256, 256, 2), IntVec3(0, 0, 1)},
                          {65536 * 2 + 300, IntVec3(256, 256, 3), IntVec3(43, 1, 2)}};
    for (const Case& test : cases) {
        CHECK(VolumeAtlasBricks(test.count) == test.size);
        CHECK(VolumeAtlasSlot(test.count - 1) == test.last);
    }
}

// 게시하지 않는 Level의 벽돌은 버린다. 주 Level이 없어도 견줄 색인은 전체 굽기의 것과 같다.
TEST(ReadBakedVolume_KeepsPublishedLevels) {
    SystemAllocator allocator;
    VolumeResult scene(allocator);
    BakedVolumeParts whole;
    BakedVolumeParts part;
    Array<ignis::BakeRunDiagnostic> diagnostics(allocator);
    REQUIRE(scene.Read(whole, diagnostics) == ErrorCode::None);
    REQUIRE(scene.extracted.publishLevels.TryPopBack());
    REQUIRE(scene.Read(part, diagnostics) == ErrorCode::None);
    REQUIRE(part.parts.Size() == 3);
    CHECK((part.parts[0].isMain && part.parts[2].levelInstance == SecondPlacement));
    CHECK(part.mainIndirection == whole.mainIndirection);
    CHECK(MergesTo(part, scene.baked, [](uint32 level) noexcept { return level != SubNumber; }));

    scene.extracted.publishLevels[0] = SubLevel;
    REQUIRE(scene.Read(part, diagnostics) == ErrorCode::None);
    REQUIRE(part.parts.Size() == 1);
    CHECK((!part.parts[0].isMain && part.parts[0].level == 0));
    CHECK(part.parts[0].brickCells == whole.parts[3].brickCells);
    CHECK(part.parts[0].ambientVector == whole.parts[3].ambientVector);
    CHECK(part.mainIndirection == whole.mainIndirection);
    CHECK(part.bounds.min == whole.bounds.min);

    // 볼륨이 없는 결과는 앞의 내용을 버린다.
    scene.result.volume.Reset();
    REQUIRE(scene.Read(part, diagnostics) == ErrorCode::None);
    CHECK((part.IsEmpty() && part.parts.IsEmpty() && diagnostics.IsEmpty()));
}

TEST(ReadBakedVolume_ReportsWrongFiles) {
    enum class Damage : uint8 {
        Missing,
        Byte,
        Hash,
        Revision,
        UnknownLevel
    };
    for (const Damage damage :
         {Damage::Missing, Damage::Byte, Damage::Hash, Damage::Revision, Damage::UnknownLevel}) {
        SystemAllocator allocator;
        VolumeResult scene(allocator);
        const String name = VolumeName(allocator);
        Array<uint8> bytes(allocator);
        REQUIRE(scene.folder.Read(name.View(), bytes));
        switch (damage) {
        case Damage::Missing:
            REQUIRE(scene.folder.Remove(name.View()));
            break;
        case Damage::Byte:
            bytes[bytes.Size() / 2] ^= 1;
            REQUIRE(scene.folder.WriteOut(name.View(), bytes.View()));
            break;
        case Damage::Hash:
            scene.result.volume = ContentHash{};
            break;
        case Damage::Revision:
            scene.baked.key.sceneRevision = ContentHash{};
            REQUIRE(scene.Write());
            break;
        case Damage::UnknownLevel:
            REQUIRE(scene.extracted.levels.TryPopBack());
            break;
        }

        BakedVolumeParts volume;
        Array<ignis::BakeRunDiagnostic> diagnostics(allocator);
        CHECK(scene.Read(volume, diagnostics) == ErrorCode::CorruptData);
        CHECK((volume.IsEmpty() && volume.parts.IsEmpty() && volume.mainIndirection.IsEmpty()));
        REQUIRE(diagnostics.Size() == 1);
        CHECK(diagnostics[0].code == IgnisDiagnosticCode::ResultChecksumMismatch);
        CHECK(diagnostics[0].severity == IgnisDiagnosticSeverity::Error);
    }
}

} // namespace rocks::read_baked_volume_test
