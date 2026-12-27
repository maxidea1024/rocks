// 칠 layer마다의 weight 파일을 작업 스레드에서 읽는 것의 시험이다(Docs/Design/Terrain 8.10.6절
// TN8e2 — 에디터 데이터 빌드). 느린 읽기는 gate로 멈춰 두고 순서를 정한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Platform/Thread.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

#include "../Private/Import/TerrainWeightReader.h"
#include "TerrainGatedWeightFormat.h"
#include "TerrainImportTestFolder.h"

namespace rocks::test::terrain_editor::weight_reader_tests_file {

using namespace import_support;

namespace {

constexpr TerrainFileSize WeightReaderSize{.width = 3, .height = 2};
constexpr uint8 WeightReaderValue = 200;

struct WeightReaderScene {
    WeightReaderScene() noexcept : names(allocator) {
        auto made = SharedPtr<GatedWeightFormat>::TryMake(allocator, arrived, proceed,
                                                          WeightReaderSize, WeightReaderValue);
        if (made) {
            format = made.Value();
        }

        ready = names.Initialize().IsOk() && folder.created && format &&
                formats.AddWeight(format).IsOk() && Intern("Grass", grass) &&
                Intern("Rock", rock) && slow.TryAssign(folder.Path("Slow.hold")).IsOk() &&
                fast.TryAssign(folder.Path("Fast.hold")).IsOk();
    }

    bool Intern(StringView text, Name& out) noexcept {
        auto made = names.TryIntern(text);
        out = made ? made.Value() : Name{};
        return made.IsOk();
    }

    static void Finish(TerrainWeightReader& reader) noexcept {
        while (reader.IsBusy()) {
            (void)reader.Update();
            platform::YieldThread();
        }
    }

    SystemAllocator allocator;
    NamePool names;
    ImportTestFolder folder;
    TestGate arrived;
    TestGate proceed;
    TerrainFileFormatRegistry formats;
    SharedPtr<const GatedWeightFormat> format;
    Name grass;
    Name rock;
    String slow{TerrainAllocator()};
    String fast{TerrainAllocator()};
    bool ready = false;
};

} // namespace

// 고른 파일은 크기만 알아 둔다. 그대로인 것은 다시 열지 않는다.
TEST(TerrainWeightReader_OpensSizes) {
    WeightReaderScene scene;
    REQUIRE(scene.ready);
    TerrainWeightReader reader(ImportTestFolder::Files());
    const OpenWeightGateOnExit guard{scene.proceed};
    CHECK(!reader.IsBusy() && !reader.Update() && reader.Find(scene.grass) == nullptr);

    const TerrainWeightReader::Request both[] = {{.layer = scene.grass, .path = scene.slow.View()},
                                                 {.layer = scene.rock, .path = scene.fast.View()}};
    reader.Sync(both, false, scene.formats);
    CHECK(reader.IsBusy() && !reader.IsLoading() && reader.Find(scene.grass) == nullptr);
    WeightReaderScene::Finish(reader);
    const TerrainWeightReading* grass = reader.Find(scene.grass);
    REQUIRE(grass != nullptr && reader.Find(scene.rock) != nullptr);
    CHECK(!grass->report.IsError() && grass->image.values.IsEmpty());
    REQUIRE(grass->file.Sizes().Size() == 1);
    CHECK(grass->file.Sizes()[0] == WeightReaderSize);
    CHECK(reader.Loaded(scene.grass) == nullptr);

    reader.Sync(both, false, scene.formats);
    CHECK(!reader.IsBusy() && reader.Find(scene.grass) == grass);
    // 하나를 빼도 남은 것은 그대로다.
    reader.Sync(Span<const TerrainWeightReader::Request>(both, 1), false, scene.formats);
    CHECK(!reader.IsBusy() && reader.Find(scene.grass) == grass);
    CHECK(reader.Find(scene.rock) == nullptr);

    // 경로나 뒤집기가 바뀌거나 잊은 것은 다시 연다.
    const TerrainWeightReader::Request moved[] = {
        {.layer = scene.grass, .path = scene.fast.View()}};
    reader.Sync(moved, false, scene.formats);
    CHECK(reader.IsBusy() && reader.Find(scene.grass) == nullptr);
    WeightReaderScene::Finish(reader);
    reader.Sync(moved, true, scene.formats);
    CHECK(reader.IsBusy());
    WeightReaderScene::Finish(reader);
    reader.Forget(scene.grass);
    CHECK(reader.Find(scene.grass) == nullptr && !reader.IsBusy());
    reader.Sync(moved, true, scene.formats);
    CHECK(reader.IsBusy());
    WeightReaderScene::Finish(reader);
    REQUIRE(reader.Find(scene.grass) != nullptr);
    reader.Clear();
    CHECK(reader.Find(scene.grass) == nullptr);
    // 남은 결과는 형식을 쥐지 않는다: 장면과 등록부의 것뿐이다.
    CHECK(scene.format.UseCount() == 2);
}

TEST(TerrainWeightReader_LoadsValues) {
    WeightReaderScene scene;
    REQUIRE(scene.ready);
    TerrainWeightReader reader(ImportTestFolder::Files());
    const OpenWeightGateOnExit guard{scene.proceed};
    const TerrainWeightReader::Request both[] = {{.layer = scene.grass, .path = scene.slow.View()},
                                                 {.layer = scene.rock, .path = scene.fast.View()}};
    REQUIRE(reader.Load(both, false, scene.formats, WeightReaderSize));
    scene.arrived.Wait();
    CHECK(reader.IsLoading() && reader.Loaded(scene.grass) == nullptr);
    scene.proceed.Open();
    WeightReaderScene::Finish(reader);
    for (const TerrainWeightReader::Request& request : both) {
        const TerrainWeightReading* reading = reader.Loaded(request.layer);
        REQUIRE(reading != nullptr);
        CHECK(!reading->report.IsError() && reading->image.size == WeightReaderSize);
        REQUIRE(reading->image.values.Size() == WeightReaderSize.Count());
        CHECK(reading->image.values[0] == WeightReaderValue);
        // 연 것과 읽은 것은 따로다.
        CHECK(reader.Find(request.layer) == nullptr);
    }

    // 읽지 못한 파일은 결과로 알린다.
    String bad(TerrainAllocator());
    REQUIRE(bad.TryAssign(scene.folder.Path("Bad.hold")));
    const TerrainWeightReader::Request refused[] = {{.layer = scene.grass, .path = bad.View()}};
    REQUIRE(reader.Load(refused, false, scene.formats, WeightReaderSize));
    WeightReaderScene::Finish(reader);
    REQUIRE(reader.Loaded(scene.grass) != nullptr);
    CHECK(reader.Loaded(scene.grass)->report.IsError() && reader.Loaded(scene.rock) == nullptr);
    reader.Unload();
    CHECK(reader.Loaded(scene.grass) == nullptr);
}

// 읽는 중인 것을 버리거나 부서져도 작업이 자기 결과를 끝까지 쥔다.
TEST(TerrainWeightReader_DropsWhileLoading) {
    WeightReaderScene scene;
    REQUIRE(scene.ready);
    {
        TerrainWeightReader reader(ImportTestFolder::Files());
        const OpenWeightGateOnExit guard{scene.proceed};
        const TerrainWeightReader::Request slow[] = {
            {.layer = scene.grass, .path = scene.slow.View()}};
        REQUIRE(reader.Load(slow, false, scene.formats, WeightReaderSize));
        scene.arrived.Wait();
        reader.Unload();
        CHECK(!reader.IsBusy() && reader.Loaded(scene.grass) == nullptr);
    }

    CHECK(scene.format.UseCount() == 2);
}

} // namespace rocks::test::terrain_editor::weight_reader_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
