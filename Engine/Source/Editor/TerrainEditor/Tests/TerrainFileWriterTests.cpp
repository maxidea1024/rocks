// 높이와 weight 파일을 작업 스레드에서 쓰는 것의 시험이다(Docs/Design/Terrain 8.9.8절 TN7g3,
// 8.10.6절 TN8e2 — 에디터 데이터 빌드). 느린 쓰기는 gate로 멈춰 두고 순서를 정한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TestSupport/Test.h>

#include "../Private/Import/TerrainExportFiles.h"
#include "../Private/Import/TerrainFileWriter.h"
#include "TerrainGatedWeightFormat.h"
#include "TerrainGatedWriteFormat.h"
#include "TerrainImportTestFolder.h"

namespace rocks::test::terrain_editor::height_writer_tests_file {

using namespace import_support;

namespace {

constexpr TerrainFileSize WriterTestSize{.width = 3, .height = 2};
constexpr uint16 WriterTestHeight = 1234;
constexpr uint64 WriterTestFileBytes = 4096;

struct WriterScene {
    WriterScene() noexcept {
        auto made = SharedPtr<GatedWriteFormat>::TryMake(allocator, arrived, proceed);
        if (made) {
            format = made.Value();
        }

        ready = folder.created && format;
    }

    // 값이 first부터 하나씩 커지는 그림이다.
    static TerrainHeightImage Image(uint16 first = WriterTestHeight) noexcept {
        TerrainHeightImage image;
        image.size = WriterTestSize;
        for (usize index = 0; index < WriterTestSize.Count(); ++index) {
            CHECK(image.values.TryPushBack(static_cast<uint16>(first + index)));
        }

        return image;
    }

    bool Start(TerrainFileWriter& writer, StringView name,
               uint16 first = WriterTestHeight) noexcept {
        return writer.Start(folder.Path(name), format, Image(first)).IsOk();
    }

    // 쓰기가 끝날 때까지 프레임을 돌린다.
    static void Finish(TerrainFileWriter& writer) noexcept {
        while (!writer.Update()) {
            platform::YieldThread();
        }
    }

    // name 파일이 Image(first)의 byte인지다.
    bool HasImage(StringView name, uint16 first = WriterTestHeight) noexcept {
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!ReadWholeFile(ImportTestFolder::Files(), folder.Path(name), WriterTestFileBytes, bytes,
                           existed) ||
            !existed || bytes.Size() != WriterTestSize.Count() * sizeof(uint16)) {
            return false;
        }

        const uint16* heights = reinterpret_cast<const uint16*>(bytes.Data());
        for (usize index = 0; index < WriterTestSize.Count(); ++index) {
            if (heights[index] != static_cast<uint16>(first + index)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    ImportTestFolder folder;
    TestGate arrived;
    TestGate proceed;
    SharedPtr<const TerrainHeightFileFormat> format;
    bool ready = false;
};

} // namespace

TEST(TerrainFileWriter_WritesInBackground) {
    WriterScene scene;
    REQUIRE(scene.ready);
    TerrainFileWriter writer(ImportTestFolder::Files());
    const OpenWriteGateOnExit guard{scene.proceed};
    CHECK(!writer.IsWriting() && !writer.Update() && !writer.Finish());
    CHECK(writer.Path().IsEmpty() && writer.Report().outcome == TerrainFileOutcome::Success);

    REQUIRE(scene.Start(writer, "Slow.held"));
    scene.arrived.Wait();
    CHECK(writer.IsWriting() && !writer.Update());
    CHECK(writer.Path() == scene.folder.Path("Slow.held"));
    CHECK(!scene.HasImage("Slow.held"));

    // 한 번에 하나다. 거부한 쓰기는 앞의 것에 닿지 않는다.
    CHECK(
        writer.Start(scene.folder.Path("Next.held"), scene.format, WriterScene::Image()).Error() ==
        ErrorCode::Busy);
    CHECK(writer.IsWriting() && writer.Path() == scene.folder.Path("Slow.held"));

    scene.proceed.Open();
    WriterScene::Finish(writer);
    CHECK(!writer.IsWriting() && !writer.Update());
    CHECK(writer.Report().outcome == TerrainFileOutcome::Success);
    CHECK(scene.HasImage("Slow.held") && !scene.HasImage("Next.held"));
    // 남은 결과는 형식을 쥐지 않는다.
    CHECK(scene.format.UseCount() == 1);

    // 앞 결과의 경로로 다시 써도 된다.
    REQUIRE(writer.Start(writer.Path(), scene.format, WriterScene::Image(7)));
    WriterScene::Finish(writer);
    CHECK(writer.Path() == scene.folder.Path("Slow.held") && scene.HasImage("Slow.held", 7));
}

TEST(TerrainFileWriter_ReportsProblems) {
    WriterScene scene;
    REQUIRE(scene.ready);
    TerrainFileWriter writer(ImportTestFolder::Files());
    REQUIRE(scene.Start(writer, "Bad.held"));
    CHECK(writer.Finish() && !writer.Finish() && !writer.IsWriting());
    CHECK(writer.Report().error == ErrorCode::Unsupported && !writer.Report().message.IsEmpty());
    CHECK(!scene.HasImage("Bad.held"));

    // 형식이 없는 파일도 결과로 알린다.
    REQUIRE(writer.Start(scene.folder.Path("Peak.held"), {}, WriterScene::Image()));
    CHECK(writer.Finish() && writer.Report().error == ErrorCode::Unsupported);

    // 다음 쓰기의 결과가 앞의 것을 바꾼다.
    REQUIRE(scene.Start(writer, "Peak.held"));
    CHECK(writer.Finish() && writer.Report().outcome == TerrainFileOutcome::Success);
    CHECK(writer.Report().error == ErrorCode::None && scene.HasImage("Peak.held"));
}

// 한 묶음은 높이, weight의 차례로 쓴다. 하나를 쓰지 못해도 나머지는 쓰고 처음 실패를 알린다.
TEST(TerrainFileWriter_WritesBatch) {
    WriterScene scene;
    REQUIRE(scene.ready);
    TestGate arrived;
    TestGate proceed;
    auto weights = SharedPtr<GatedWeightFormat>::TryMake(scene.allocator, arrived, proceed,
                                                         WriterTestSize, uint8{1});
    REQUIRE(weights);
    const auto batch = [&](StringView height, StringView weight) noexcept {
        TerrainExportFiles files;
        TerrainSampleExport<uint16> first;
        CHECK(first.path.TryAssign(scene.folder.Path(height)));
        first.format = TerrainHeightFormatRef(scene.format);
        first.image = WriterScene::Image();
        CHECK(files.heights.TryPushBack(Move(first)));
        TerrainSampleExport<uint8> second;
        CHECK(second.path.TryAssign(scene.folder.Path(weight)));
        second.format = TerrainWeightFormatRef(weights.Value());
        second.image.size = WriterTestSize;
        CHECK(second.image.values.TryResize(WriterTestSize.Count()));
        CHECK(files.weights.TryPushBack(Move(second)));
        return files;
    };
    const auto exists = [&](StringView name) noexcept {
        Array<uint8> bytes(scene.allocator);
        bool existed = false;
        return ReadWholeFile(ImportTestFolder::Files(), scene.folder.Path(name),
                             WriterTestFileBytes, bytes, existed) &&
               existed;
    };

    TerrainFileWriter writer(ImportTestFolder::Files());
    CHECK(writer.Count() == 0);
    CHECK(writer.Start(TerrainExportFiles{}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(writer.Start(batch("Peak.held", "Grass.hold")));
    CHECK(writer.Count() == 2 && writer.Finish());
    CHECK(writer.Report().outcome == TerrainFileOutcome::Success);
    CHECK(writer.Path() == scene.folder.Path("Peak.held"));
    CHECK(scene.HasImage("Peak.held") && exists("Grass.hold"));

    REQUIRE(writer.Start(batch("Bad.held", "Rock.hold")) && writer.Finish());
    CHECK(writer.Report().IsError() && writer.Path() == scene.folder.Path("Bad.held"));
    CHECK(exists("Rock.hold"));

    // 뒤의 것이 실패하면 그 파일의 경로다.
    REQUIRE(writer.Start(batch("Next.held", "Bad.hold")) && writer.Finish());
    CHECK(writer.Report().IsError() && writer.Path() == scene.folder.Path("Bad.hold"));
    CHECK(scene.HasImage("Next.held") && writer.Count() == 2);
    CHECK(scene.format.UseCount() == 1 && weights.Value().UseCount() == 1);
}

// 시작한 쓰기는 버리지 않는다.
TEST(TerrainFileWriter_DestroysWhileWriting) {
    WriterScene scene;
    REQUIRE(scene.ready);
    {
        TerrainFileWriter writer(ImportTestFolder::Files());
        const OpenWriteGateOnExit guard{scene.proceed};
        REQUIRE(scene.Start(writer, "Slow.held"));
        scene.arrived.Wait();
    }

    CHECK(scene.HasImage("Slow.held"));
    CHECK(scene.format.UseCount() == 1);
}

} // namespace rocks::test::terrain_editor::height_writer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
