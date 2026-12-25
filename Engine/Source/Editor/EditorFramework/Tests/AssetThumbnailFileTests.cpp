#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Thumbnails/AssetThumbnailFile.h"
#include "../Private/Thumbnails/AssetThumbnailStore.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 썸네일 파일의 시험이다(Docs/Design/RocksStrata 52.4절 8·9, 52.6절): 쓰고 읽으면 같은 픽셀, 없는
// 그림, 깨진·규격 밖 파일은 지움, 오래된 것부터 정리.
namespace asset_thumbnail_file_tests_file {

using namespace rocks;
using asset_database_test::TempProject;
using editor::AssetThumbnailMaxSize;
using editor::ReadAssetThumbnail;
using editor::TrimAssetThumbnails;
using editor::WriteAssetThumbnail;

constexpr int64 TicksPerDay = 24 * 60 * 60 * platform::FileTicksPerSecond;

// 첫 byte로 구별하는 열쇠다(파일은 그 두 글자 폴더에 든다).
ContentHash KeyOf(uint8 value) noexcept {
    ContentHash key;
    key.bytes[0] = value;
    return key;
}

struct ThumbnailFolder {
    explicit ThumbnailFolder(const char* tag) noexcept
        : project(tag), files(platform::PhysicalFileSystem()) {
    }

    // 픽셀마다 다른 색의 그림이다.
    bool MakeImage(raster::RasterImage& image, uint32 width, uint32 height) noexcept {
        image.format = raster::PixelFormat::RGBA8;
        image.width = width;
        image.height = height;
        const usize bytes = static_cast<usize>(width) * height * 4;
        if (!image.pixels.TryResize(bytes)) {
            return false;
        }

        for (usize at = 0; at < bytes; ++at) {
            image.pixels[at] = static_cast<uint8>(at * 31 + 7);
        }

        return true;
    }

    String PathOf(const ContentHash& key) noexcept {
        char hex[ContentHash::HexBytes + 1];
        key.ToHex(hex);
        const StringView pieces[] = {project.Root(),  "/",   StringView(hex).SliceBytes(0, 2), "/",
                                     StringView(hex), ".png"};
        String path(allocator);
        for (const StringView piece : pieces) {
            CHECK(path.TryAppend(piece));
        }

        return path;
    }

    bool Exists(const ContentHash& key) noexcept {
        const String path = PathOf(key);
        platform::FileInfo info;
        return static_cast<bool>(files.Stat(path.View().Data(), path.View().ByteCount(), info));
    }

    bool SetAge(const ContentHash& key, int64 days) noexcept {
        const String path = PathOf(key);
        return static_cast<bool>(
            files.SetModifiedTime(path.View().Data(), path.View().ByteCount(),
                                  DateTime::UtcNow().Ticks() - days * TicksPerDay));
    }

    int64 ModifiedTicks(const ContentHash& key) noexcept {
        const String path = PathOf(key);
        platform::FileInfo info;
        CHECK(files.Stat(path.View().Data(), path.View().ByteCount(), info));
        return info.modifiedTicks;
    }

    bool Read(const ContentHash& key, raster::RasterImage& out) noexcept {
        auto read = ReadAssetThumbnail(files, allocator, project.Root(), key, out);
        CHECK(read);
        return read && read.Value();
    }

    SystemAllocator allocator;
    TempProject project;
    platform::FileSystem& files;
};

TEST(AssetThumbnailFile_RoundTrip) {
    ThumbnailFolder folder("thumbnail-file-round-trip");
    REQUIRE(folder.project.made);
    raster::RasterImage read(folder.allocator);
    CHECK(!folder.Read(KeyOf(1), read));

    raster::RasterImage image(folder.allocator);
    REQUIRE(folder.MakeImage(image, AssetThumbnailMaxSize, 3));
    REQUIRE(WriteAssetThumbnail(folder.files, folder.allocator, folder.project.Root(), KeyOf(1),
                                image));
    REQUIRE(folder.Read(KeyOf(1), read));
    CHECK(read.format == raster::PixelFormat::RGBA8);
    CHECK(read.width == image.width);
    CHECK(read.height == image.height);
    REQUIRE(read.pixels.Size() == image.pixels.Size());
    bool isSame = true;
    for (usize at = 0; at < read.pixels.Size(); ++at) {
        isSame = isSame && read.pixels[at] == image.pixels[at];
    }

    CHECK(isSame);
    // 다른 열쇠는 다른 그림이다.
    CHECK(!folder.Read(KeyOf(2), read));
}

TEST(AssetThumbnailFile_RejectsWrongImages) {
    ThumbnailFolder folder("thumbnail-file-wrong-image");
    REQUIRE(folder.project.made);
    raster::RasterImage large(folder.allocator);
    REQUIRE(folder.MakeImage(large, AssetThumbnailMaxSize + 1, 1));
    CHECK(
        WriteAssetThumbnail(folder.files, folder.allocator, folder.project.Root(), KeyOf(1), large)
            .Error() == ErrorCode::InvalidArgument);
    CHECK(!folder.Exists(KeyOf(1)));
}

// 깨진 파일은 지운다. 다음에는 없는 그림이다.
TEST(AssetThumbnailFile_DeletesBrokenFiles) {
    ThumbnailFolder folder("thumbnail-file-broken");
    REQUIRE(folder.project.made);
    raster::RasterImage image(folder.allocator);
    REQUIRE(folder.MakeImage(image, 8, 8));
    REQUIRE(WriteAssetThumbnail(folder.files, folder.allocator, folder.project.Root(), KeyOf(1),
                                image));
    const String path = folder.PathOf(KeyOf(1));
    platform::File file;
    REQUIRE(file.Open(folder.files, path.View().Data(), path.View().ByteCount(),
                      platform::FileOpenMode::CreateAlways));
    const uint8 junk[] = {0x89, 'P', 'N', 'G', 1, 2, 3};
    REQUIRE(file.WriteAll(junk, sizeof(junk)).bytes == sizeof(junk));
    REQUIRE(file.Close());

    raster::RasterImage read(folder.allocator);
    CHECK(!folder.Read(KeyOf(1), read));
    CHECK(!folder.Exists(KeyOf(1)));
}

TEST(AssetThumbnailFile_TrimsOldestFirst) {
    ThumbnailFolder folder("thumbnail-file-trim");
    REQUIRE(folder.project.made);
    raster::RasterImage image(folder.allocator);
    REQUIRE(folder.MakeImage(image, 16, 16));
    for (uint8 key = 1; key <= 4; ++key) {
        REQUIRE(WriteAssetThumbnail(folder.files, folder.allocator, folder.project.Root(),
                                    KeyOf(key), image));
    }

    REQUIRE(folder.SetAge(KeyOf(1), 2));
    REQUIRE(folder.SetAge(KeyOf(2), 9));
    REQUIRE(folder.SetAge(KeyOf(3), 5));
    REQUIRE(folder.SetAge(KeyOf(4), 7));
    // 9일 전 것을 읽으면 가장 새 것이 된다.
    raster::RasterImage read(folder.allocator);
    REQUIRE(folder.Read(KeyOf(2), read));
    CHECK(DateTime::UtcNow().Ticks() - folder.ModifiedTicks(KeyOf(2)) < TicksPerDay);

    const String path = folder.PathOf(KeyOf(1));
    platform::FileInfo info;
    REQUIRE(folder.files.Stat(path.View().Data(), path.View().ByteCount(), info));
    auto kept =
        TrimAssetThumbnails(folder.files, folder.allocator, folder.project.Root(), info.size * 4);
    REQUIRE(kept);
    CHECK(kept.Value() == 0);

    auto trimmed =
        TrimAssetThumbnails(folder.files, folder.allocator, folder.project.Root(), info.size * 2);
    REQUIRE(trimmed);
    CHECK(trimmed.Value() == 2);
    CHECK(folder.Exists(KeyOf(1)));
    CHECK(folder.Exists(KeyOf(2)));
    CHECK(!folder.Exists(KeyOf(3)));
    CHECK(!folder.Exists(KeyOf(4)));
}

TEST(AssetThumbnailFile_TrimWithoutFolder) {
    SystemAllocator allocator;
    auto trimmed = TrimAssetThumbnails(platform::PhysicalFileSystem(), allocator,
                                       "thumbnail-file-no-such-folder", 0);
    REQUIRE(trimmed);
    CHECK(trimmed.Value() == 0);
}

} // namespace asset_thumbnail_file_tests_file
