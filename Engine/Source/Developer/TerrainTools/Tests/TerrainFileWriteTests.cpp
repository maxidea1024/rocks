// 지형 높이 파일 쓰기(Docs/Design/Terrain 8.9.8절 TN7g2): 형식마다의 왕복, RAW의 크기 파일, 실패한
// 때의 원래 파일, 쓸 수 없는 형식.
#include <TestSupport/Test.h>

#include "TerrainFileTestFolder.h"

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainHeightFile.h>
#include <TerrainTools/Files/TerrainHeightImage.h>

using namespace rocks;
namespace terrain_file_write_tests_file {

using terrain_file_test::FileTestFolder;

constexpr uint64 WrittenMaxBytes = 1u << 20;
// 위아래 byte가 모두 바뀌는 값이다.
constexpr uint32 WrittenHeightStep = 4099;

bool MakeImage(int32 width, int32 height, TerrainHeightImage& image) noexcept {
    image.size = {.width = width, .height = height};
    if (!image.heights.TryResize(image.size.Count())) {
        return false;
    }

    for (usize index = 0; index < image.heights.Size(); ++index) {
        image.heights[index] = static_cast<uint16>(index * WrittenHeightStep);
    }

    return true;
}

struct WriteFolder : FileTestFolder {
    WriteFolder() noexcept {
        created = created && static_cast<bool>(formats.AddDefaults());
    }

    TerrainFileReport WriteImage(StringView name, const TerrainHeightImage& image) noexcept {
        const StringView target = Path(name);
        return TerrainHeightFile::Write(Files(), target, formats.FindHeight(target), image);
    }

    // name을 열어 읽은 값이 image와 같은지다.
    bool ReadsBack(StringView name, const TerrainHeightImage& image) noexcept {
        const StringView target = Path(name);
        TerrainHeightFile file;
        TerrainFileReport report = file.Open(Files(), target, formats.FindHeight(target), false);
        if (report.outcome != TerrainFileOutcome::Success || file.Sizes().Size() != 1 ||
            !(file.Sizes()[0] == image.size)) {
            return false;
        }

        Array<uint16> heights(allocator);
        report = file.Read(Files(), 0, heights);
        if (report.outcome != TerrainFileOutcome::Success ||
            heights.Size() != image.heights.Size()) {
            return false;
        }

        for (usize index = 0; index < heights.Size(); ++index) {
            if (heights[index] != image.heights[index]) {
                return false;
            }
        }

        return true;
    }

    bool Exists(StringView name) noexcept {
        const StringView target = Path(name);
        platform::FileInfo info;
        return static_cast<bool>(Files().Stat(target.Data(), target.ByteCount(), info));
    }

    bool HoldsText(StringView name, StringView text) noexcept {
        Array<uint8> bytes(allocator);
        bool existed = false;
        return ReadWholeFile(Files(), Path(name), WrittenMaxBytes, bytes, existed) && existed &&
               StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) == text;
    }

    TerrainFileFormatRegistry formats;
};

TEST(TerrainFiles_WritesPng) {
    WriteFolder folder;
    REQUIRE(folder.created);
    TerrainHeightImage image;
    REQUIRE(MakeImage(5, 3, image));
    CHECK(folder.WriteImage("Peak.png", image).outcome == TerrainFileOutcome::Success);
    CHECK(folder.ReadsBack("Peak.png", image));

    // 있던 파일은 새것으로 바뀐다.
    REQUIRE(MakeImage(2, 7, image));
    CHECK(folder.WriteImage("Peak.png", image).outcome == TerrainFileOutcome::Success);
    CHECK(folder.ReadsBack("Peak.png", image));
    // 없는 폴더는 만든다.
    CHECK(folder.WriteImage("New/Folder/Peak.PNG", image).outcome == TerrainFileOutcome::Success);
    CHECK(folder.ReadsBack("New/Folder/Peak.PNG", image));
}

// .raw와 정사각형이 아닌 .r16은 크기 파일 없이 다시 읽을 수 없다.
TEST(TerrainFiles_WritesRawWithSize) {
    WriteFolder folder;
    REQUIRE(folder.created);
    TerrainHeightImage image;
    for (const StringView name : {StringView("Wide.raw"), StringView("Wide.r16")}) {
        REQUIRE(MakeImage(6, 2, image));
        CHECK(folder.WriteImage(name, image).outcome == TerrainFileOutcome::Success);
        CHECK(folder.Exists("Wide.json") && folder.ReadsBack(name, image));
    }

    REQUIRE(MakeImage(3, 3, image));
    CHECK(folder.WriteImage("Square.raw", image).outcome == TerrainFileOutcome::Success);
    CHECK(folder.HoldsText("Square.json",
                           "{\n  \"width\": 3,\n  \"height\": 3,\n  \"bpp\": 16\n}\n"));
    CHECK(folder.ReadsBack("Square.raw", image));
}

// 정사각형 .r16은 값만 쓴다. 옛 크기 파일이 있으면 새 크기로 고친다.
TEST(TerrainFiles_WritesSquareR16) {
    WriteFolder folder;
    REQUIRE(folder.created);
    TerrainHeightImage image;
    REQUIRE(MakeImage(4, 4, image));
    CHECK(folder.WriteImage("Plain.R16", image).outcome == TerrainFileOutcome::Success);
    CHECK(!folder.Exists("Plain.json") && folder.ReadsBack("Plain.R16", image));

    REQUIRE(folder.WriteText("Old.json", "{\"width\": 8, \"height\": 2, \"bpp\": 16}"));
    CHECK(folder.WriteImage("Old.r16", image).outcome == TerrainFileOutcome::Success);
    CHECK(folder.ReadsBack("Old.r16", image));
    REQUIRE(MakeImage(5, 5, image));
    CHECK(folder.WriteImage("Old.r16", image).outcome == TerrainFileOutcome::Success);
    CHECK(folder.ReadsBack("Old.r16", image));
}

TEST(TerrainFiles_WriteKeepsFileOnFailure) {
    WriteFolder folder;
    REQUIRE(folder.created);
    TerrainHeightImage image;
    REQUIRE(MakeImage(3, 2, image));
    REQUIRE(folder.WriteText("Old.png", "old"));

    // 값의 수가 크기와 맞지 않는다.
    image.size.width = 4;
    const TerrainFileReport broken = folder.WriteImage("Old.png", image);
    CHECK(broken.IsError() && broken.error == ErrorCode::InvalidArgument);
    CHECK(folder.HoldsText("Old.png", "old"));

    // 폴더의 자리에 파일이 있다.
    REQUIRE(MakeImage(3, 2, image));
    const TerrainFileReport blocked = folder.WriteImage("Old.png/Peak.png", image);
    CHECK(blocked.IsError() && !blocked.message.IsEmpty());
    CHECK(folder.HoldsText("Old.png", "old"));
}

// 값 파일을 바꾸지 못하면 크기 파일도 그대로라 옛 파일을 계속 읽을 수 있다.
TEST(TerrainFiles_WriteKeepsPairOnFailure) {
    WriteFolder folder;
    REQUIRE(folder.created);
    TerrainHeightImage image;
    REQUIRE(MakeImage(6, 2, image));
    // 값 파일의 자리에 폴더가 있어 바꿀 수 없다.
    REQUIRE(folder.WriteImage("Taken.raw/Inside.png", image).outcome ==
            TerrainFileOutcome::Success);
    REQUIRE(folder.WriteText("Taken.json", "old"));
    const TerrainFileReport blocked = folder.WriteImage("Taken.raw", image);
    CHECK(blocked.IsError() && !blocked.message.IsEmpty());
    CHECK(folder.HoldsText("Taken.json", "old"));
    CHECK(folder.ReadsBack("Taken.raw/Inside.png", image));
}

// 쓰기를 만들지 않은 형식과 모르는 확장자는 까닭과 함께 거부한다.
TEST(TerrainFiles_RefusesUnwritableFormat) {
    class ReadOnlyFormat final : public TerrainHeightFileFormat {
    public:
        Text Description() const noexcept override {
            return Text::FromValue("Read only");
        }

        Span<const StringView> Extensions() const noexcept override {
            static constexpr StringView Names[] = {"tif"};
            return Names;
        }

        TerrainFileReport ReadSizes(platform::FileSystem&, StringView,
                                    Array<TerrainFileSize>&) const noexcept override {
            return {};
        }

        TerrainFileReport ReadHeights(platform::FileSystem&, StringView, const TerrainFileSize&,
                                      Array<uint16>&) const noexcept override {
            return {};
        }
    };

    WriteFolder folder;
    REQUIRE(folder.created);
    auto format = SharedPtr<ReadOnlyFormat>::TryMake(folder.allocator);
    REQUIRE(format);
    REQUIRE(folder.formats.AddHeight(Move(format.Value())));
    TerrainHeightImage image;
    REQUIRE(MakeImage(2, 2, image));
    for (const StringView name : {StringView("Peak.tif"), StringView("Peak.txt")}) {
        const TerrainFileReport report = folder.WriteImage(name, image);
        CHECK(report.IsError() && report.error == ErrorCode::Unsupported);
        CHECK(!report.message.IsEmpty() && !folder.Exists(name));
    }

    usize writable = 0;
    for (const TerrainHeightFormatRef& one : folder.formats.HeightFormats()) {
        writable += one->CanWrite() ? 1 : 0;
    }

    CHECK(writable == 2 && folder.formats.HeightFormats().Size() == 3);
}

} // namespace terrain_file_write_tests_file
