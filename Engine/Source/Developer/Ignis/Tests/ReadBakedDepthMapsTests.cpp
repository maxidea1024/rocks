#include "../../IgnisRunner/Tests/BakeRunFolder.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/ReadBakedDepthMaps.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <TestSupport/Test.h>

namespace rocks::read_baked_depth_maps_test {

namespace {

// 깊이 맵을 만드는 광원 둘(Stationary) 사이에 만들지 않는 광원(Static)이 있는 장면과 그 결과
// 폴더다.
struct DepthResult {
    explicit DepthResult(Allocator& allocator) noexcept
        : folder(allocator), result(allocator), units(allocator), memory(allocator) {
        result.sceneRevision.bytes[2] = 5;
        for (uint32 index = 0; index < 3; ++index) {
            BakeLight light;
            light.key = {1, index + 1};
            light.type = BakeLightType::Spot;
            light.attenuationRadius = 100.0f;
            light.mobility = index == 1 ? BakeLightMobility::Static : BakeLightMobility::Stationary;
            CHECK(extracted.scene.lights.TryPushBack(Move(light)));
            CHECK(extracted.scene.shadowChannels.TryPushBack(NoShadowMapChannel));
        }

        auto listed = ignis::ListBakeWorkUnits(extracted.scene, 0, allocator);
        CHECK(listed);
        units = Move(listed.Value());
        CHECK(units.Size() == 2);
        for (const ignis::BakeWorkUnit& unit : units) {
            CHECK(Write(unit, result.sceneRevision));
        }
    }

    // 깊이가 단위마다 다른 파일을 쓴다.
    bool Write(const ignis::BakeWorkUnit& unit, const ContentHash& revision) noexcept {
        ignis::BakeDepthMapUnitData data(memory);
        data.unit = unit;
        data.worldToLight.m[12] = static_cast<double>(unit.light);
        if (!data.depths.TryResize(unit.rect.TexelCount())) {
            return false;
        }

        for (uint16& depth : data.depths) {
            depth = static_cast<uint16>(unit.light + 1);
        }

        ignis::BakeUnitFileHeader header;
        header.sceneRevision = revision;
        header.unit = unit;
        header.targetSamples = 1;
        Array<uint8> bytes(memory);
        return ignis::WriteBakeDepthMapUnitFile(header, data, bytes) &&
               folder.WriteOut(Name(unit).View(), bytes.View());
    }

    String Name(const ignis::BakeWorkUnit& unit) noexcept {
        auto file = ignis::BakeUnitFileName(unit.index, memory);
        CHECK(file);
        auto name = TryFormat(memory, "{}/{}", ignis::BakeUnitFolderName, file.Value().View());
        CHECK(name);
        return Move(name.Value());
    }

    ignis::test::BakeRunFolder folder;
    BakeExtractResult extracted;
    ignis::BakeResultFile result;
    Array<ignis::BakeWorkUnit> units;
    Allocator& memory;
};

} // namespace

TEST(ReadBakedDepthMaps_ReadsInLightOrder) {
    SystemAllocator allocator;
    DepthResult scene(allocator);
    Array<ignis::BakeDepthMapUnitData> maps(allocator);
    Array<ignis::BakeRunDiagnostic> diagnostics(allocator);
    REQUIRE(
        ReadBakedDepthMaps(scene.extracted, scene.result, scene.folder.Out(), maps, diagnostics));
    CHECK(diagnostics.IsEmpty());
    REQUIRE(maps.Size() == 2);
    for (usize index = 0; index < maps.Size(); ++index) {
        const uint32 light = index == 0 ? 0 : 2;
        CHECK(maps[index].unit == scene.units[index] && maps[index].unit.light == light);
        CHECK(maps[index].worldToLight.m[12] == static_cast<double>(light));
        REQUIRE(maps[index].depths.Size() == scene.units[index].rect.TexelCount());
        CHECK(maps[index].depths[0] == light + 1);
    }

    // 다시 부르면 앞의 내용을 버린다.
    REQUIRE(
        ReadBakedDepthMaps(scene.extracted, scene.result, scene.folder.Out(), maps, diagnostics));
    CHECK(maps.Size() == 2);
}

TEST(ReadBakedDepthMaps_ReportsWrongFiles) {
    enum class Damage : uint8 {
        Missing,
        Byte,
        Revision,
        OtherUnit
    };
    for (const Damage damage :
         {Damage::Missing, Damage::Byte, Damage::Revision, Damage::OtherUnit}) {
        SystemAllocator allocator;
        DepthResult scene(allocator);
        const ignis::BakeWorkUnit unit = scene.units[1];
        const String name = scene.Name(unit);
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
        case Damage::Revision:
            REQUIRE(scene.Write(unit, ContentHash{}));
            break;
        case Damage::OtherUnit:
            REQUIRE(scene.folder.Read(scene.Name(scene.units[0]).View(), bytes));
            REQUIRE(scene.folder.WriteOut(name.View(), bytes.View()));
            break;
        }

        Array<ignis::BakeDepthMapUnitData> maps(allocator);
        Array<ignis::BakeRunDiagnostic> diagnostics(allocator);
        const auto read = ReadBakedDepthMaps(scene.extracted, scene.result, scene.folder.Out(),
                                             maps, diagnostics);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(maps.IsEmpty());
        REQUIRE(diagnostics.Size() == 1);
        CHECK(diagnostics[0].code == IgnisDiagnosticCode::ResultChecksumMismatch);
        CHECK(diagnostics[0].severity == IgnisDiagnosticSeverity::Error);
    }
}

} // namespace rocks::read_baked_depth_maps_test
