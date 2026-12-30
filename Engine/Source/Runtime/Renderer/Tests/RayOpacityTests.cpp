#include "../Private/RayOpacityTable.h"
#include "RaySceneTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayOpacityCache.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 마스크의 불투명도 테이블 시험이다(Docs/Design/RayScene 8.2절): 작은 삼각형의 자리, level, 열쇠,
// 프레임의 몫, 메모리 상한, 놓기, 구획 기록.
using namespace rocks;
using namespace rocks::render;

namespace ray_opacity_tests_file {

using namespace ray_scene_test;

// level 9인 삼각형 하나의 작은 삼각형 수다.
constexpr uint32 FineTriangle = RayOpacityMicroTriangles(RayOpacityMaxLevel);
constexpr uint32 AnyWords = MaxRayTriangles;

struct CacheBench {
    explicit CacheBench(uint64 words = 1u << 24, uint32 evaluations = 1u << 30) noexcept
        : geometries(allocator), cache(allocator, geometries) {
        cache.SetLimits(words * sizeof(uint32), evaluations);
    }

    static RayOpacityKey KeyOf(uint32 mesh, uint32 section = 0, uint32 material = 0) noexcept {
        return RayOpacityKey{BoxMeshId(mesh), section, MaterialId(material)};
    }

    void Begin() noexcept {
        cache.BeginRequests(++frame);
    }

    bool Request(RayOpacityRef& ref, const RayOpacityKey& key, uint32 triangles,
                 uint32 gpuRow = 0) noexcept {
        return cache.Request(ref, key, {triangles, gpuRow}).IsOk();
    }

    static RayOpacityKey TerrainKeyOf(uint32 row, uint32 view = 0) noexcept {
        RayOpacityKey key;
        key.material = MaterialId(0);
        key.row = row;
        key.view = ViewId{SlotHandle{view, 1}};
        return key;
    }

    bool RequestShape(RayOpacityRef& ref, uint32 row, uint32 triangles, uint64 stamp) noexcept {
        RayOpacityRequest request;
        request.triangleCount = triangles;
        request.terrain.sideVertices = 8;
        request.stamp = stamp;
        return cache.Request(ref, TerrainKeyOf(row), request).IsOk();
    }

    // 이번 프레임의 일을 모두 받아들이고 그 수를 돌려준다.
    uint32 AcceptAll() noexcept {
        uint32 count = 0;
        RayOpacityJob job;
        while (cache.NextJob(AnyWords, job)) {
            cache.Accept(job);
            last = job;
            ++count;
        }

        return count;
    }

    SystemAllocator allocator;
    RayGeometryCache geometries;
    RayOpacityCache cache;
    RayOpacityJob last;
    uint64 frame = 0;
};

// 모든 번호의 가운데가 삼각형 안에 있고 자기 번호로 돌아온다. 번호와 작은 삼각형이 하나씩 맞는다.
TEST(RayOpacityTable_EveryCellIsOneMicroTriangle) {
    for (uint32 level = RayOpacityMinLevel; level <= RayOpacityMaxLevel; ++level) {
        uint32 wrong = 0;
        for (uint32 bit = 0; bit < RayOpacityMicroTriangles(level); ++bit) {
            const Vec2 center = RayOpacityCenterOf(bit, level);
            const bool inside = center.x > 0.0f && center.y > 0.0f && center.x + center.y < 1.0f;
            wrong += inside && RayOpacityBitOf(center, level) == bit ? 0u : 1u;
        }

        CHECK(wrong == 0);
    }
}

// 삼각형 안과 변의 모든 무게가 가까운 작은 삼각형으로 간다.
TEST(RayOpacityTable_EveryPointFindsItsMicroTriangle) {
    constexpr uint32 Steps = 200;
    for (const uint32 level : {RayOpacityMinLevel, 5u, RayOpacityMaxLevel}) {
        const float reach = 0.67f / static_cast<float>(1u << level) + 1.0e-5f;
        uint32 wrong = 0;
        for (uint32 row = 0; row <= Steps; ++row) {
            for (uint32 column = 0; column + row <= Steps; ++column) {
                const Vec2 point{static_cast<float>(column) / Steps,
                                 static_cast<float>(row) / Steps};
                const uint32 bit = RayOpacityBitOf(point, level);
                const Vec2 center = RayOpacityCenterOf(bit, level);
                const bool close = bit < RayOpacityMicroTriangles(level) &&
                                   math::Abs(center.x - point.x) <= reach &&
                                   math::Abs(center.y - point.y) <= reach;
                wrong += close ? 0u : 1u;
            }
        }

        CHECK(wrong == 0);
    }
}

TEST(RayOpacityTable_LevelFollowsTheTriangleCount) {
    constexpr uint32 Cases[][2] = {{1, 9},    {4, 9},    {5, 8},     {16, 8},     {17, 7},
                                   {4096, 4}, {4097, 3}, {16384, 3}, {1000000, 3}};
    for (const auto& test : Cases) {
        CHECK(RayOpacityLevelFor(test[0]) == test[1]);
    }

    CHECK(RayOpacityWordsPerTriangle(3) == 2 && RayOpacityWordsPerTriangle(9) == 8192);
    const uint32 place = EncodeRayOpacityPlace(6, 9);
    CHECK((place & RayOpacityPlaceMask) * RayOpacityWordStep == 6 &&
          place >> RayOpacityLevelShift == 9);
}

// 투과 테이블은 구획 하나에 1 MB까지 쓰는 가장 큰 level을 고르고, level은 나눈 지수보다 하나 크다
// (10.13.4절).
TEST(RayOpacityTable_TransmissionLevelsFollowTheTriangleCount) {
    constexpr RayOpacityLayout Transmission{true};
    constexpr RayOpacityLayout Mask{};
    constexpr uint32 Cases[][2] = {{1, 9}, {2, 9}, {3, 8}, {8, 8}, {9, 7}, {32768, 2}, {32769, 1}};
    for (const auto& test : Cases) {
        const uint32 level = Transmission.LevelFor(test[0]);
        CHECK(level == test[1]);
        CHECK(level == RayTransmissionMinLevel ||
              uint64{test[0]} * Transmission.WordsPerTriangle(level) * sizeof(uint32) <=
                  1024 * 1024);
    }

    CHECK(Transmission.MinLevel() == 1 && Transmission.Subdivision(1) == 0);
    CHECK(Transmission.CellsPerTriangle(1) == 1 && Transmission.WordsPerTriangle(1) == 2);
    CHECK(Transmission.CellsPerTriangle(4) == 64 && Transmission.WordsPerTriangle(4) == 128);
    CHECK(Mask.Subdivision(5) == 5 && Mask.WordsPerTriangle(5) == RayOpacityWordsPerTriangle(5));
    CHECK(Mask.MinLevel() == RayOpacityMinLevel && Mask.LevelFor(5) == RayOpacityLevelFor(5));
}

// 투과 테이블은 같은 구획의 마스크와 따로다. 자리와 프레임의 몫을 작은 삼각형마다의 크기로 센다.
TEST(RayOpacityCache_TransmissionTablesUseTheirOwnLayout) {
    constexpr RayOpacityLayout Layout{true};
    constexpr uint32 Triangles = 12;
    const uint32 level = Layout.LevelFor(Triangles);
    CacheBench bench(1u << 24, 5 * Layout.CellsPerTriangle(level));
    RayOpacityKey key = CacheBench::KeyOf(0);
    key.transmission = true;
    RayOpacityRef ref;
    bench.Begin();
    REQUIRE(bench.Request(ref, key, Triangles));
    const RayOpacitySlot& slot = bench.cache.Slot(ref.slot);
    CHECK(slot.level == level && slot.firstWord % RayOpacityWordStep == 0);
    CHECK(slot.words.count == Triangles * Layout.WordsPerTriangle(level) + 1);
    CHECK(bench.AcceptAll() == 1 && bench.last.triangleCount == 5 && bench.last.key.transmission);
    bench.Begin();
    REQUIRE(bench.Request(ref, key, Triangles));
    CHECK(bench.AcceptAll() == 1 && bench.last.firstTriangle == 5);
    CHECK(bench.last.firstWord == slot.firstWord + 5 * Layout.WordsPerTriangle(level));

    RayOpacityRef mask;
    REQUIRE(bench.Request(mask, CacheBench::KeyOf(0), Triangles));
    CHECK(mask.slot != ref.slot && bench.cache.TableCount() == 2);
}

// 열쇠가 같으면 테이블 하나를 쓰고, 메시·구획·머티리얼 가운데 하나라도 다르면 따로다.
TEST(RayOpacityCache_SharesTablesByKey) {
    CacheBench bench;
    bench.Begin();
    RayOpacityRef refs[5];
    REQUIRE(bench.Request(refs[0], CacheBench::KeyOf(0), 2, 3));
    REQUIRE(bench.Request(refs[1], CacheBench::KeyOf(0), 2, 7));
    REQUIRE(bench.Request(refs[2], CacheBench::KeyOf(1), 2));
    REQUIRE(bench.Request(refs[3], CacheBench::KeyOf(0, 1), 2));
    REQUIRE(bench.Request(refs[4], CacheBench::KeyOf(0, 0, 1), 2));
    CHECK(refs[0].slot == refs[1].slot && bench.cache.TableCount() == 4);
    // 물체의 값은 마지막으로 요청한 인스턴스의 것이다.
    CHECK(bench.cache.Slot(refs[0].slot).gpuRow == 7);
    CHECK(bench.cache.PlaceOf(refs[0]) == 0 && bench.cache.WaitingCount() == 4);
    CHECK(bench.AcceptAll() == 4);
    CHECK(bench.cache.WaitingCount() == 0);
    for (const RayOpacityRef& ref : refs) {
        const RayOpacitySlot& slot = bench.cache.Slot(ref.slot);
        CHECK(slot.firstWord % RayOpacityWordStep == 0 && slot.level == 9);
        CHECK(slot.firstWord >= slot.words.first &&
              slot.firstWord + 2 * RayOpacityWordsPerTriangle(9) <=
                  slot.words.first + slot.words.count);
        CHECK(bench.cache.PlaceOf(ref) == EncodeRayOpacityPlace(slot.firstWord, 9));
    }

    // 구획의 머티리얼이 바뀌면 다른 테이블이다.
    bench.Begin();
    REQUIRE(bench.Request(refs[1], CacheBench::KeyOf(0, 0, 1), 2));
    CHECK(refs[1].slot == refs[4].slot);
}

// 구획은 프레임의 몫만큼 삼각형 구간으로 나뉜다. 다 구할 때까지 자리가 없다.
TEST(RayOpacityCache_SplitsSectionsByTheBudget) {
    constexpr uint32 Triangles = 12;
    constexpr uint32 PerTriangle = RayOpacityMicroTriangles(8);
    CacheBench bench(1u << 24, 5 * PerTriangle + 1);
    RayOpacityRef ref;
    constexpr uint32 Expected[][2] = {{0, 5}, {5, 5}, {10, 2}, {0, 5}, {5, 5}, {10, 2}, {0, 5}};
    for (usize step = 0; step < sizeof(Expected) / sizeof(Expected[0]); ++step) {
        bench.Begin();
        REQUIRE(bench.Request(ref, CacheBench::KeyOf(0), Triangles));
        CHECK(bench.AcceptAll() == 1);
        CHECK(bench.last.firstTriangle == Expected[step][0] &&
              bench.last.triangleCount == Expected[step][1]);
        CHECK(bench.last.firstWord == bench.cache.Slot(ref.slot).firstWord +
                                          bench.last.firstTriangle * RayOpacityWordsPerTriangle(8));
        CHECK((bench.cache.PlaceOf(ref) != 0) == (step >= 2));
    }

    // 몫이 삼각형 하나보다 작아도 하나는 구한다.
    bench.cache.SetLimits(uint64{1} << 26, 1);
    RayOpacityRef other;
    bench.Begin();
    REQUIRE(bench.Request(other, CacheBench::KeyOf(1), 3));
    CHECK(bench.AcceptAll() == 1 && bench.last.triangleCount == 1);
}

// 다 구하지 않은 것이 먼저이고, 구한 것은 차례로 돌아간다. 장면에 없는 것은 돌지 않는다.
TEST(RayOpacityCache_RefreshesInTurn) {
    CacheBench bench(1u << 24, 2 * FineTriangle);
    RayOpacityRef refs[4];
    const auto step = [&](uint32 count) noexcept {
        bench.Begin();
        bool ok = true;
        for (uint32 index = 0; index < count; ++index) {
            ok = ok && bench.Request(refs[index], CacheBench::KeyOf(index), 2);
        }

        return ok && bench.AcceptAll() == 1 ? bench.last.key.mesh.slot.index : 99u;
    };
    constexpr uint32 First[] = {0, 1, 2, 0, 1};
    for (const uint32 mesh : First) {
        CHECK(step(3) == mesh);
    }

    // 새 테이블이 순환보다 먼저다. 그다음은 멈춘 자리에서 잇는다.
    CHECK(step(4) == 3);
    CHECK(step(4) == 2);
    CHECK(step(4) == 3);
    // 넷째를 뺀다.
    CHECK(step(3) == 0 && step(3) == 1 && step(3) == 2 && step(3) == 0);
}

// 받아들이지 않은 일은 다음 프레임에 다시 나온다. 버퍼에 아직 없는 자리는 주지 않는다.
TEST(RayOpacityCache_KeepsRejectedJobs) {
    CacheBench bench;
    RayOpacityRef refs[2];
    RayOpacityJob job;
    bench.Begin();
    REQUIRE(bench.Request(refs[0], CacheBench::KeyOf(0), 2));
    REQUIRE(bench.Request(refs[1], CacheBench::KeyOf(1), 2));
    const RayOpacitySlot& first = bench.cache.Slot(refs[0].slot);
    CHECK(!bench.cache.NextJob(first.words.first + first.words.count - 1, job));

    for (uint32 pass = 0; pass < 2; ++pass) {
        bench.Begin();
        REQUIRE(bench.Request(refs[0], CacheBench::KeyOf(0), 2));
        REQUIRE(bench.Request(refs[1], CacheBench::KeyOf(1), 2));
        // 첫째는 거절하고 둘째만 받아들인다.
        REQUIRE(bench.cache.NextJob(AnyWords, job));
        CHECK(job.key.mesh == BoxMeshId(0));
        if (pass == 0) {
            REQUIRE(bench.cache.NextJob(AnyWords, job));
            CHECK(job.key.mesh == BoxMeshId(1));
            bench.cache.Accept(job);
            CHECK(!bench.cache.NextJob(AnyWords, job));
        }
    }

    CHECK(bench.cache.PlaceOf(refs[0]) == 0 && bench.cache.PlaceOf(refs[1]) != 0);
}

// 상한이 모자라면 level을 낮추고, 그래도 없으면 테이블이 없다. 자리가 나면 다시 잡는다.
TEST(RayOpacityCache_LowersTheLevelWithinTheLimit) {
    constexpr uint64 Fine = 4 * RayOpacityWordsPerTriangle(9) + 1;
    constexpr uint64 Coarse = 4 * RayOpacityWordsPerTriangle(8) + 1;
    CacheBench bench(Fine + Coarse);
    RayOpacityRef refs[3];
    const auto request = [&]() noexcept {
        bench.Begin();
        bool ok = true;
        for (uint32 index = 0; index < 3; ++index) {
            ok = ok && bench.Request(refs[index], CacheBench::KeyOf(index), 4);
        }

        return ok;
    };
    REQUIRE(request());
    CHECK(bench.cache.Slot(refs[0].slot).level == 9 && bench.cache.Slot(refs[1].slot).level == 8);
    CHECK(bench.cache.Slot(refs[2].slot).level == 0 && bench.cache.TableCount() == 2);
    CHECK(bench.cache.Bytes() == (Fine + Coarse) * sizeof(uint32));
    CHECK(bench.AcceptAll() == 2);
    CHECK(bench.cache.PlaceOf(refs[2]) == 0);

    bench.cache.RemoveMesh(BoxMeshId(0));
    CHECK(bench.cache.PlaceOf(refs[0]) == 0);
    bench.Begin();
    REQUIRE(bench.Request(refs[2], CacheBench::KeyOf(2), 4));
    CHECK(bench.cache.Slot(refs[2].slot).level == 9);

    // 끄면 모두 놓고 삼각형 테이블의 자리도 돌려준다.
    bench.cache.SetLimits(0, 1);
    CHECK(bench.cache.TableCount() == 0 && bench.cache.Bytes() == 0);
    CHECK(bench.geometries.TriangleCapacity() == 0);
}

TEST(RayOpacityCache_ReleasesUnusedTables) {
    CacheBench bench;
    RayOpacityRef ref;
    bench.Begin();
    REQUIRE(bench.Request(ref, CacheBench::KeyOf(0), 2));
    CHECK(bench.AcceptAll() == 1);
    bench.frame += RayOpacityKeepFrames - 1;
    bench.Begin();
    CHECK(bench.cache.PlaceOf(ref) != 0);
    // 요청이 없으면 다시 구하지 않는다.
    CHECK(bench.AcceptAll() == 0);
    bench.Begin();
    CHECK(bench.cache.PlaceOf(ref) == 0 && bench.cache.TableCount() == 0);

    // 옛 ref는 다른 열쇠가 다시 쓴 칸을 가리키지 않는다.
    RayOpacityRef other;
    REQUIRE(bench.Request(other, CacheBench::KeyOf(1), 2));
    CHECK(bench.AcceptAll() == 1);
    CHECK(other.slot == ref.slot && bench.cache.PlaceOf(ref) == 0);
}

// 지형은 view와 행마다 따로다. 삼각형 수가 바뀌면 옛 자리를 바로 놓고 새로 잡는다.
TEST(RayOpacityCache_TerrainOwnsItsTables) {
    CacheBench bench;
    RayOpacityRef refs[3];
    bench.Begin();
    REQUIRE(bench.Request(refs[0], CacheBench::TerrainKeyOf(0, 0), 2));
    REQUIRE(bench.Request(refs[1], CacheBench::TerrainKeyOf(0, 1), 2));
    REQUIRE(bench.Request(refs[2], CacheBench::TerrainKeyOf(1, 0), 2));
    CHECK(bench.cache.TableCount() == 3 && bench.AcceptAll() == 3);

    bench.Begin();
    REQUIRE(bench.RequestShape(refs[0], 0, 32, 1));
    const RayOpacitySlot& slot = bench.cache.Slot(refs[0].slot);
    CHECK(bench.cache.PlaceOf(refs[0]) == 0 && bench.cache.TableCount() == 3);
    CHECK(slot.level == RayOpacityLevelFor(32));
    CHECK(slot.words.count == 32 * RayOpacityWordsPerTriangle(slot.level) + 1);
    REQUIRE(bench.AcceptAll() >= 1);
    CHECK(bench.cache.PlaceOf(refs[0]) != 0 && bench.cache.WaitingCount() == 0);
}

// 모양이 바뀐 테이블은 자리를 지키면서 순환보다 먼저 다시 구한다.
TEST(RayOpacityCache_RefreshesStaleTablesFirst) {
    CacheBench bench(1u << 24, 2 * FineTriangle);
    RayOpacityRef refs[4];
    uint64 stamps[4] = {1, 1, 1, 1};
    const auto step = [&]() noexcept {
        bench.Begin();
        bool ok = true;
        for (uint32 row = 0; row < 4; ++row) {
            ok = ok && bench.RequestShape(refs[row], row, 2, stamps[row]);
        }

        return ok && bench.AcceptAll() == 1 ? bench.last.key.row : 99u;
    };
    constexpr uint32 First[] = {0, 1, 2, 3, 0};
    for (const uint32 row : First) {
        CHECK(step() == row);
    }

    stamps[3] = 2;
    CHECK(step() == 3);
    CHECK(bench.cache.PlaceOf(refs[3]) != 0 && !bench.cache.Slot(refs[3].slot).IsStale());
    CHECK(bench.last.terrain.sideVertices == 8);
    // 순환은 멈춘 자리에서 잇는다.
    CHECK(step() == 1);
}

// 프레임마다 모양이 바뀌고 한 프레임에 다 구하지 못해도 테이블이 끝나고, 여럿이 차례로 돈다.
TEST(RayOpacityCache_FinishesWhileTheShapeKeepsChanging) {
    CacheBench bench(1u << 24, FineTriangle);
    RayOpacityRef refs[2];
    for (uint64 frame = 1; frame <= 16; ++frame) {
        bench.Begin();
        REQUIRE(bench.RequestShape(refs[0], 0, 2, frame));
        REQUIRE(bench.RequestShape(refs[1], 1, 2, frame));
        REQUIRE(bench.AcceptAll() == 1);
        // 시작한 테이블을 끝낸 뒤에 다음 것으로 간다.
        CHECK(bench.last.key.row == (frame - 1) / 2 % 2);
        CHECK(bench.last.firstTriangle == (frame - 1) % 2);
        if (frame >= 4) {
            CHECK(bench.cache.PlaceOf(refs[0]) != 0 && bench.cache.PlaceOf(refs[1]) != 0);
        }
    }
}

// 텍스처 스트리밍이 큰 mip을 올리면 그 테이블을 순환보다 먼저 다시 구하고 번호를 올린다. 같은
// 텍스처로 다시 구한 것은 번호가 그대로다.
TEST(RayOpacityCache_RefreshesTablesWhoseTexturesChanged) {
    CacheBench bench(1u << 24, 2 * FineTriangle);
    RayOpacityRef refs[4];
    uint64 textures[4] = {7, 7, 7, 7};
    const auto step = [&]() noexcept {
        bench.Begin();
        bool ok = true;
        for (uint32 index = 0; index < 4; ++index) {
            ok = ok && bench.Request(refs[index], CacheBench::KeyOf(index, 0, index), 2);
        }

        bench.cache.RefreshTextures([&](RenderMaterialId material) noexcept {
            return textures[material.slot.index - MaterialId(0).slot.index];
        });
        return ok && bench.AcceptAll() == 1 ? bench.last.key.mesh.slot.index : 99u;
    };
    const auto serialOf = [&](uint32 index) noexcept {
        const RayOpacitySlot* table = bench.cache.FindReady(refs[index]);
        return table != nullptr ? table->texturesSerial : 0;
    };
    constexpr uint32 First[] = {0, 1, 2, 3, 0};
    for (const uint32 mesh : First) {
        CHECK(step() == mesh);
    }

    // 다 구한 차례대로 받았고, 넷째 뒤에 첫째를 같은 텍스처로 다시 구한 것은 세지 않았다.
    CHECK(serialOf(0) == 1 && serialOf(3) == 4);
    textures[3] = 8;
    CHECK(step() == 3 && serialOf(3) == 5);
    CHECK(!bench.cache.Slot(refs[3].slot).IsStale());
    // 순환은 멈춘 자리에서 잇는다.
    CHECK(step() == 1 && serialOf(1) == 2);
}

// 구하는 도중에 텍스처가 바뀌면 옛 mip과 새 mip이 섞인다. 낡은 것으로 남아 한 번 더 구한다.
TEST(RayOpacityCache_TexturesChangeInTheMiddleOfATable) {
    CacheBench bench(1u << 24, FineTriangle);
    RayOpacityRef ref;
    uint64 textures = 1;
    const auto step = [&]() noexcept {
        bench.Begin();
        const bool ok = bench.Request(ref, CacheBench::KeyOf(0), 2);
        bench.cache.RefreshTextures([&](RenderMaterialId) noexcept { return textures; });
        return ok && bench.AcceptAll() == 1 ? bench.last.firstTriangle : 99u;
    };
    CHECK(step() == 0);
    textures = 2;
    CHECK(step() == 1);
    const RayOpacitySlot& table = bench.cache.Slot(ref.slot);
    CHECK(table.ready && table.IsStale() && table.texturesSerial == 1);
    CHECK(step() == 0 && step() == 1);
    CHECK(!table.IsStale() && table.texturesSerial == 2);

    // 순환하며 다시 구하던 중이면 처음부터 구한다.
    CHECK(step() == 0);
    textures = 3;
    CHECK(step() == 0 && step() == 1);
    CHECK(!table.IsStale() && table.texturesSerial == 3);
}

// 버퍼를 잃으면 같은 적용 안에서 모두 다시 구한다.
TEST(RayOpacityCache_EvaluatesLostTablesAgain) {
    CacheBench bench;
    RayOpacityRef refs[2];
    for (uint32 pass = 0; pass < 2; ++pass) {
        bench.Begin();
        REQUIRE(bench.Request(refs[0], CacheBench::KeyOf(0), 2));
        REQUIRE(bench.Request(refs[1], CacheBench::KeyOf(1), 2));
        if (pass == 1) {
            bench.cache.ResetBuilds();
            CHECK(bench.cache.PlaceOf(refs[0]) == 0 && bench.cache.WaitingCount() == 2);
        }

        CHECK(bench.AcceptAll() == 2);
        CHECK(bench.cache.PlaceOf(refs[0]) != 0 && bench.cache.PlaceOf(refs[1]) != 0);
    }
}

// 인스턴스들의 마스크 구획이 테이블 하나를 쓰고, 다 구한 뒤 구획 기록에 자리가 적힌다.
TEST(RaySceneInstances_RecordsPointToTheOpacityTable) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId masked = MaterialId(MaskedMaterial);
    RenderInstanceAdd adds[3] = {InstanceAddOf(0, TranslationOf(0.0)),
                                 InstanceAddOf(1, TranslationOf(200.0)),
                                 InstanceAddOf(2, TranslationOf(400.0))};
    adds[0].desc.sectionMaterials = Span<const RenderMaterialId>(&masked, 1);
    adds[1].desc.sectionMaterials = Span<const RenderMaterialId>(&masked, 1);
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.instances.Candidates().Size() == 3);
    CHECK(bench.opacity.TableCount() == 1);
    const auto placeOf = [&bench](usize candidate) noexcept {
        return bench.instances.Records()[bench.FirstRecordOf(candidate)].w;
    };
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(0) == 0 && placeOf(1) == 0);
    bench.instances.MarkUploaded();

    RayOpacityJob job;
    REQUIRE(bench.opacity.NextJob(AnyWords, job));
    const RayOpacityKey expected{BoxMeshId(0), 0, masked};
    CHECK(job.key == expected && job.triangleCount == 12);
    bench.opacity.Accept(job);
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(0) != 0 && placeOf(0) == placeOf(1) && placeOf(2) == 0);
    CHECK(!bench.instances.DirtyRecords().IsEmpty());
    bench.instances.MarkUploaded();

    // 바뀐 것이 없으면 다시 올리지 않는다.
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(bench.instances.DirtyRecords().IsEmpty());

    // 불투명 머티리얼로 바꾸면 자리가 없다.
    RenderMaterialAssignment assignment;
    assignment.instance = InstanceId(0);
    assignment.section = 0;
    assignment.material = MaterialId(OpaqueMaterial);
    SceneChangeList assigned;
    assigned.materialAssignments = Span<const RenderMaterialAssignment>(&assignment, 1);
    REQUIRE(bench.Apply(assigned));
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(0) == 0 && placeOf(1) != 0);

    // 끄면 남은 자리도 지운다.
    bench.settings.opacity = false;
    bench.opacity.SetLimits(0, 1);
    REQUIRE(bench.Apply());
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    CHECK(placeOf(1) == 0 && bench.opacity.TableCount() == 0);
}

// 테이블을 다른 mip으로 다시 구하면 자리는 그대로여도 view의 지문이 바뀐다. 경로 추적이 흐린
// 구멍으로 찍은 표본을 버린다.
TEST(RaySceneInstances_OpacityContentsFollowTheTextures) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId masked = MaterialId(MaskedMaterial);
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&masked, 1);
    REQUIRE(bench.Add(add));
    uint64 textures = 1;
    const auto evaluate = [&]() noexcept {
        bench.opacity.RefreshTextures([&](RenderMaterialId) noexcept { return textures; });
        RayOpacityJob job;
        while (bench.opacity.NextJob(AnyWords, job)) {
            bench.opacity.Accept(job);
        }

        return bench.instances.ApplyOpacity(bench.opacity)
                   ? bench.instances.Views()[0].opacityContents
                   : 0;
    };
    const uint64 first = evaluate();
    bench.instances.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(evaluate() == first);
    textures = 2;
    REQUIRE(bench.Apply());
    CHECK(evaluate() != first);
    // 구획 기록만으로는 알 수 없다.
    CHECK(bench.instances.DirtyRecords().IsEmpty());
}

// 테이블이 여럿이면 어느 것을 다시 구해도 지문이 바뀐다. 뒤의 테이블만 보면 앞의 것을 놓친다.
TEST(RaySceneInstances_OpacityContentsSeeEveryTable) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId masked = MaterialId(MaskedMaterial);
    const RenderMaterialId sections[] = {masked, masked, masked};
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    // 가운데 구획은 비어 있어 테이블이 둘이다.
    add.desc.mesh = BoxMeshId(1);
    add.desc.sectionMaterials = sections;
    REQUIRE(bench.Add(add));
    REQUIRE(bench.opacity.TableCount() == 2);
    uint64 textures = 1;
    const auto evaluateOne = [&]() noexcept {
        bench.opacity.RefreshTextures([&](RenderMaterialId) noexcept { return textures; });
        RayOpacityJob job;
        const bool found = bench.opacity.NextJob(AnyWords, job);
        CHECK(found);
        if (found) {
            bench.opacity.Accept(job);
        }

        return bench.instances.ApplyOpacity(bench.opacity)
                   ? bench.instances.Views()[0].opacityContents
                   : 0;
    };
    (void)evaluateOne();
    uint64 contents = evaluateOne();
    textures = 2;
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(bench.Apply());
        const uint64 next = evaluateOne();
        CHECK(next != contents);
        contents = next;
    }
}

// 반투명 구획의 투과 테이블은 경로 추적 view가 있을 때만 요청한다. 빛을 가리지 않는 Additive와
// 광선의 그림자를 끈 머티리얼에는 없다. 반투명한 것이 보이는 view를 표시한다.
TEST(RaySceneInstances_PathTracedViewsRequestTransmission) {
    Bench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId translucent = MaterialId(TranslucentMaterial);
    const RenderMaterialId additive = MaterialId(AdditiveMaterial);
    REQUIRE(bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    REQUIRE(bench.instances.Views().Size() == 1);
    CHECK(!bench.instances.Views()[0].translucents);
    RenderInstanceAdd add = InstanceAddOf(1, TranslationOf(200.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&additive, 1);
    REQUIRE(bench.Add(add));
    CHECK(bench.instances.Views()[0].translucents);
    add = InstanceAddOf(2, TranslationOf(400.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&translucent, 1);
    REQUIRE(bench.Add(add));
    const RenderMaterialId unshadowed = MaterialId(UnshadowedTranslucentMaterial);
    add = InstanceAddOf(3, TranslationOf(600.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&unshadowed, 1);
    REQUIRE(bench.Add(add));
    CHECK(bench.opacity.TableCount() == 0);

    bench.pathTraced = true;
    REQUIRE(bench.Apply());
    CHECK(bench.opacity.TableCount() == 1);
    RayOpacityJob job;
    REQUIRE(bench.opacity.NextJob(AnyWords, job));
    CHECK(job.key.transmission && job.key.material == translucent);
    bench.opacity.Accept(job);
    REQUIRE(bench.instances.ApplyOpacity(bench.opacity));
    REQUIRE(bench.instances.Candidates().Size() == 4);
    const auto placeOf = [&bench](usize candidate) noexcept {
        return bench.instances.Records()[bench.FirstRecordOf(candidate)].w;
    };
    CHECK(placeOf(0) == 0 && placeOf(1) == 0 && placeOf(2) != 0 && placeOf(3) == 0);
}

} // namespace ray_opacity_tests_file
