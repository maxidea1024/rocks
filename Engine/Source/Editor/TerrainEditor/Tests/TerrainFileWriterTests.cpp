// 높이와 weight 파일을 작업 스레드에서 쓰는 것의 시험이다(Docs/Design/Terrain 8.9.8절 TN7g3,
// 8.10.6절 TN8e2 — 에디터 데이터 빌드). 느린 쓰기는 gate로 멈춰 두고 순서를 정한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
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

// 하나씩 더한다. 쌓인 그림이 상한을 넘으면 앞의 것을 쓴 뒤에 받고, 상한보다 큰 그림도 혼자면
// 받는다.
TEST(TerrainFileWriter_WritesOneByOne) {
    WriterScene scene;
    REQUIRE(scene.ready);
    constexpr usize ImageBytes = WriterTestSize.Count() * sizeof(uint16);
    constexpr usize FileCount = 9;
    const auto name = [&](usize index) noexcept {
        char text[] = "File0.held";
        text[4] = static_cast<char>('0' + index);
        String path(scene.allocator);
        CHECK(path.TryAssign(scene.folder.Path(StringView(text))));
        return path;
    };
    const auto add = [&](TerrainFileWriter& writer, usize index) noexcept {
        TerrainSampleExport<uint16> file;
        const String path = name(index);
        CHECK(file.path.TryAssign(path.View()));
        file.format = TerrainHeightFormatRef(scene.format);
        file.image = WriterScene::Image(static_cast<uint16>(index * 100));
        return writer.Add(Move(file)).IsOk();
    };
    for (const usize limit : {usize{0}, ImageBytes * 2, TerrainFileWriter::DefaultMaxHeldBytes}) {
        TerrainFileWriter writer(ImportTestFolder::Files(), limit);
        const String first = name(0);
        CHECK(writer.Begin(0, "None").Error() == ErrorCode::InvalidArgument);
        REQUIRE(writer.Begin(FileCount, first.View()));
        CHECK(writer.IsWriting() && writer.Count() == FileCount && !writer.Update());
        CHECK(writer.Begin(1, "Other").Error() == ErrorCode::Busy);
        for (usize index = 0; index < FileCount; ++index) {
            REQUIRE(add(writer, index));
            CHECK(writer.HeldBytes() >= ImageBytes);
            CHECK(writer.HeldBytes() <= math::Max(limit, ImageBytes));
        }

        writer.End();
        CHECK(writer.Finish() && !writer.IsWriting() && writer.HeldBytes() == 0);
        CHECK(writer.Report().outcome == TerrainFileOutcome::Success);
        CHECK(writer.Path() == first.View());
        for (usize index = 0; index < FileCount; ++index) {
            char text[] = "File0.held";
            text[4] = static_cast<char>('0' + index);
            CHECK(scene.HasImage(StringView(text), static_cast<uint16>(index * 100)));
        }
    }

    // 끝낼 때 준 주의는 실패가 없을 때 결과가 된다.
    {
        TerrainFileWriter noted(ImportTestFolder::Files());
        REQUIRE(noted.Begin(1, "First") && add(noted, 1));
        noted.End(TerrainFileReport::Warning(Text::FromValue("Old")), "Old.held");
        CHECK(noted.Finish() && noted.Path() == "Old.held" &&
              noted.Report().outcome == TerrainFileOutcome::Warning);
        TerrainSampleExport<uint16> bad;
        REQUIRE(noted.Begin(1, "First") && bad.path.TryAssign("Bad.held"));
        bad.format = TerrainHeightFormatRef(scene.format);
        bad.image = WriterScene::Image(0);
        bad.image.size = {};
        REQUIRE(noted.Add(Move(bad)));
        noted.End(TerrainFileReport::Warning(Text::FromValue("Old")), "Old.held");
        CHECK(noted.Finish() && noted.Path() == "Bad.held" && noted.Report().IsError());
        REQUIRE(noted.Begin(1, "First") && add(noted, 1));
        noted.End();
        CHECK(noted.Finish() && noted.Path() == "First" &&
              noted.Report().outcome == TerrainFileOutcome::Success);
    }

    // 도중에 그만두면 더한 것까지 쓰고 결과는 없다. 다음 묶음을 받는다.
    TerrainFileWriter writer(ImportTestFolder::Files());
    REQUIRE(writer.Begin(3, "None") && add(writer, 7));
    writer.Abandon();
    CHECK(!writer.IsWriting() && !writer.Update() && writer.Count() == 0);
    CHECK(writer.Path().IsEmpty() && writer.Report().outcome == TerrainFileOutcome::Success);
    REQUIRE(scene.Start(writer, "Peak.held"));
    CHECK(writer.Finish() && scene.HasImage("Peak.held"));
    CHECK(scene.format.UseCount() == 1);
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
