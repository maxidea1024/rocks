// 높이 파일을 작업 스레드에서 읽는 것의 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드).
// 느린 읽기는 gate로 멈춰 두고 순서를 정한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

#include "../Private/Import/TerrainHeightReader.h"
#include "TerrainImportTestFolder.h"

namespace rocks::test::terrain_editor::height_reader_tests_file {

using import_support::ImportTestFolder;

namespace {

constexpr usize GatedFileBytes = 4;
// 이 형식의 파일은 두 크기로 읽을 수 있다.
constexpr TerrainFileSize GatedWide{.width = 2, .height = 1};
constexpr TerrainFileSize GatedTall{.width = 1, .height = 2};
constexpr uint16 GatedHeight = 1234;

// 이름이 "Slow"로 끝나는 파일은 proceed가 열릴 때까지 읽지 않는다.
class GatedHeightFormat final : public TerrainHeightFileFormat {
public:
    GatedHeightFormat(TestGate& arrived, TestGate& proceed) noexcept
        : arrived_(arrived), proceed_(proceed) {
    }

    Text Description() const noexcept override {
        return Text::FromValue("Gated");
    }

    Span<const StringView> Extensions() const noexcept override {
        static constexpr StringView Names[] = {"gate"};
        return Names;
    }

    TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path,
                                Array<TerrainFileSize>& sizes) const noexcept override {
        if (path.EndsWith("Slow.gate")) {
            arrived_.Open();
            proceed_.Wait();
        }

        sizes.Clear();
        platform::FileInfo info;
        if (!files.Stat(path.Data(), path.ByteCount(), info)) {
            return TerrainFileReport::Error(ErrorCode::NotFound, Text::FromValue("missing"));
        }

        CHECK(sizes.TryPushBack(GatedWide) && sizes.TryPushBack(GatedTall));
        return {};
    }

    TerrainFileReport Read(platform::FileSystem&, StringView, const TerrainFileSize& size,
                           Array<uint16>& heights) const noexcept override {
        heights.Clear();
        CHECK(heights.TryResize(size.Count()));
        for (uint16& height : heights) {
            height = GatedHeight;
        }

        return {};
    }

private:
    TestGate& arrived_;
    TestGate& proceed_;
};

// 시험이 중간에 끝나도 멈춘 읽기를 보내 준다. 읽는 쪽보다 뒤에 만들어 먼저 부서지게 한다.
struct OpenGateOnExit {
    ~OpenGateOnExit() {
        gate.Open();
    }

    TestGate& gate;
};

struct ReaderScene {
    ReaderScene() noexcept {
        auto made = SharedPtr<GatedHeightFormat>::TryMake(allocator, arrived, proceed);
        if (made) {
            format = made.Value();
        }

        ready = folder.created && format && folder.Write("Slow.gate", GatedFileBytes) &&
                folder.Write("Fast.gate", GatedFileBytes);
    }

    bool Start(TerrainHeightReader& reader, StringView name, bool flipY = false) noexcept {
        return reader.Start(folder.Path(name), flipY, format).IsOk();
    }

    // 읽기가 끝날 때까지 프레임을 돌린다.
    static void Finish(TerrainHeightReader& reader) noexcept {
        while (!reader.Update()) {
            platform::YieldThread();
        }
    }

    SystemAllocator allocator;
    ImportTestFolder folder;
    TestGate arrived;
    TestGate proceed;
    SharedPtr<const TerrainHeightFileFormat> format;
    bool ready = false;
};

} // namespace

TEST(TerrainHeightReader_ReadsInBackground) {
    ReaderScene scene;
    REQUIRE(scene.ready);
    TerrainHeightReader reader(ImportTestFolder::Files());
    const OpenGateOnExit guard{scene.proceed};
    CHECK(!reader.IsReading() && !reader.Update() && reader.Reading() == nullptr);

    REQUIRE(scene.Start(reader, "Slow.gate", true));
    scene.arrived.Wait();
    CHECK(reader.IsReading() && !reader.Update() && reader.Reading() == nullptr);
    CHECK(reader.IsFor(scene.folder.Path("Slow.gate"), true));
    CHECK(!reader.IsFor(scene.folder.Path("Slow.gate"), false));
    CHECK(!reader.IsFor(scene.folder.Path("Fast.gate"), true));

    scene.proceed.Open();
    ReaderScene::Finish(reader);
    CHECK(!reader.IsReading() && !reader.Update());
    const TerrainHeightReading* reading = reader.Reading();
    REQUIRE(reading != nullptr);
    CHECK(!reading->report.IsError() && reading->flipY);
    CHECK(reading->image.size == GatedWide);
    REQUIRE(reading->image.values.Size() == 2);
    CHECK(reading->image.values[0] == GatedHeight && reading->image.values[1] == GatedHeight);
    CHECK(reader.IsFor(scene.folder.Path("Slow.gate"), true));

    // 남은 결과는 형식을 쥐지 않는다. 자기 경로로 다시 읽을 수 있다.
    CHECK(scene.format.UseCount() == 1);
    REQUIRE(reader.Start(reading->path.View(), true, scene.format));
    ReaderScene::Finish(reader);
    REQUIRE(reader.Reading() != nullptr);
    CHECK(reader.IsFor(scene.folder.Path("Slow.gate"), true));
    CHECK(!reader.Reading()->report.IsError());
}

// 크기 후보가 여럿인 파일은 바라는 크기로 읽는다. 후보에 없는 크기면 첫 후보다.
TEST(TerrainHeightReader_ReadsWantedSize) {
    ReaderScene scene;
    REQUIRE(scene.ready);
    TerrainHeightReader reader(ImportTestFolder::Files());
    const StringView path = scene.folder.Path("Fast.gate");
    REQUIRE(reader.Start(path, false, scene.format, GatedTall));
    ReaderScene::Finish(reader);
    REQUIRE(reader.Reading() != nullptr);
    CHECK(reader.Reading()->image.size == GatedTall && reader.Reading()->image.values.Size() == 2);
    CHECK(reader.Reading()->file.Sizes().Size() == 2);
    REQUIRE(reader.Start(scene.folder.Path("Fast.gate"), false, scene.format,
                         TerrainFileSize{.width = 7, .height = 7}));
    ReaderScene::Finish(reader);
    REQUIRE(reader.Reading() != nullptr);
    CHECK(reader.Reading()->image.size == GatedWide);
}

TEST(TerrainHeightReader_NewerReadWins) {
    ReaderScene scene;
    REQUIRE(scene.ready);
    TerrainHeightReader reader(ImportTestFolder::Files());
    const OpenGateOnExit guard{scene.proceed};
    REQUIRE(scene.Start(reader, "Slow.gate"));
    scene.arrived.Wait();
    REQUIRE(scene.Start(reader, "Fast.gate"));
    CHECK(reader.IsReading());
    CHECK(reader.IsFor(scene.folder.Path("Fast.gate"), false));
    CHECK(!reader.IsFor(scene.folder.Path("Slow.gate"), false));

    // 버린 읽기가 끝나도 결과가 되지 않는다.
    scene.proceed.Open();
    ReaderScene::Finish(reader);
    const TerrainHeightReading* reading = reader.Reading();
    REQUIRE(reading != nullptr);
    CHECK(reading->path.View() == scene.folder.Path("Fast.gate"));
    CHECK(!reader.Update());
}

TEST(TerrainHeightReader_ClearDropsReading) {
    ReaderScene scene;
    REQUIRE(scene.ready);
    TerrainHeightReader reader(ImportTestFolder::Files());
    const OpenGateOnExit guard{scene.proceed};
    REQUIRE(scene.Start(reader, "Slow.gate"));
    scene.arrived.Wait();
    reader.Clear();
    CHECK(!reader.IsReading() && !reader.Update() && reader.Reading() == nullptr);
    CHECK(!reader.IsFor(scene.folder.Path("Slow.gate"), false));
    scene.proceed.Open();

    REQUIRE(scene.Start(reader, "Fast.gate"));
    ReaderScene::Finish(reader);
    REQUIRE(reader.Reading() != nullptr);
    CHECK(reader.Reading()->path.View() == scene.folder.Path("Fast.gate"));
    reader.Clear();
    CHECK(reader.Reading() == nullptr);
}

TEST(TerrainHeightReader_DestroysWhileReading) {
    ReaderScene scene;
    REQUIRE(scene.ready);
    {
        TerrainHeightReader reader(ImportTestFolder::Files());
        const OpenGateOnExit guard{scene.proceed};
        REQUIRE(scene.Start(reader, "Slow.gate"));
        scene.arrived.Wait();
        // 뒤에 선 읽기는 시작하지 않아도 된다.
        REQUIRE(scene.Start(reader, "Fast.gate"));
        scene.proceed.Open();
    }

    // 읽기가 모두 끝나 형식을 쥔 곳이 없다.
    CHECK(scene.format.UseCount() == 1);
}

TEST(TerrainHeightReader_ReportsProblems) {
    ReaderScene scene;
    REQUIRE(scene.ready);
    TerrainHeightReader reader(ImportTestFolder::Files());
    REQUIRE(reader.Start(scene.folder.Path("Fast.gate"), false, {}));
    ReaderScene::Finish(reader);
    REQUIRE(reader.Reading() != nullptr);
    CHECK(reader.Reading()->report.error == ErrorCode::Unsupported);
    CHECK(reader.Reading()->image.values.IsEmpty());

    REQUIRE(scene.Start(reader, "Missing.gate"));
    ReaderScene::Finish(reader);
    REQUIRE(reader.Reading() != nullptr);
    CHECK(reader.Reading()->report.IsError());
    CHECK(!reader.Reading()->report.message.IsEmpty());
}

} // namespace rocks::test::terrain_editor::height_reader_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
