#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainFileTile.h>
#include <TerrainTools/Files/TerrainHeightFormatRef.h>
#include <TerrainTools/Files/TerrainHeightImage.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 가져올 높이 파일이다(Docs/Design/Terrain 7.9.5절 — UE FLandscapeImportHelper). 파일 하나나
// 타일들을 열어 크기를 알아내고, 고른 크기로 읽어 하나로 붙인다. 쓰기는 Write 하나다(8.9.8절).
//
// 사용 예:
//   TerrainHeightFile file;
//   TerrainFileReport report = file.Open(files, path, formats.FindHeight(path), false);
//   Array<uint16> heights(allocator);
//   if (!report.IsError()) {
//       report.Merge(file.Read(files, 0, heights));   // file.Sizes()[0] 크기
//   }
//
// 스레드: 한 번에 한 스레드가 쓴다. 작업 스레드에서 열고 읽어도 된다.
class ROCKS_TERRAINTOOLS_API TerrainHeightFile final {
public:
    TerrainHeightFile() noexcept;

    // image를 path에 쓴다. 형식이 함께 두는 파일도 쓴다. 폴더가 없으면 만든다. 임시 파일에 다 쓴
    // 뒤 바꾸므로, 실패하면 path에 있던 파일은 그대로다. format이 null이거나 쓸 수 없는 형식이면
    // Unsupported, 크기와 값의 수가 맞지 않는 image면 InvalidArgument Error다. 작업 스레드에서
    // 불러도 된다.
    //
    // 사용 예:
    //   TerrainFileReport report =
    //       TerrainHeightFile::Write(files, path, formats.FindHeight(path), image);
    static TerrainFileReport Write(platform::FileSystem& files, StringView path,
                                   const TerrainHeightFormatRef& format,
                                   const TerrainHeightImage& image) noexcept;

    // path의 타일을 찾고 크기를 읽는다. format이 null이면 모르는 형식 Error다. flipY는 타일의 세로
    // 순서를 뒤집는다(파일 하나면 뜻이 없다). 타일마다 크기 목록이 같아야 하고, 붙인 크기가
    // TerrainFileSize의 상한을 넘으면 Error다. Error면 Sizes()는 비어 있다.
    TerrainFileReport Open(platform::FileSystem& files, StringView path,
                           TerrainHeightFormatRef format, bool flipY) noexcept;

    // 붙인 전체의 크기 후보다.
    Span<const TerrainFileSize> Sizes() const noexcept {
        return sizes_.View();
    }

    bool IsTiled() const noexcept {
        return tileCount_.x * tileCount_.y > 1;
    }

    // Sizes()[index] 크기로 읽어 heights에 담는다(행 우선). index는 Sizes().Size()보다
    // 작고 ReleaseFormat을 부르기 전이다(계약). Error면 heights는 비어 있다.
    TerrainFileReport Read(platform::FileSystem& files, usize index,
                           Array<uint16>& heights) const noexcept;

    // 다 읽었다. 형식을 놓아 그 모듈이 내려갈 수 있게 한다. Sizes와 HasChanged는 그대로 쓴다.
    void ReleaseFormat() noexcept {
        format_ = {};
    }

    // 연 뒤에 파일이 바뀌었거나 사라졌는지다. 타일마다, 그리고 형식이 함께 읽는 파일(RAW의
    // .json)마다 크기와 고친 시각을 본다. 열지 않았거나 열지 못했으면 늘 참이다. 읽은 값을 오래
    // 쥐는 쪽이 쓰기 직전에 부른다.
    bool HasChanged(platform::FileSystem& files) const noexcept;

private:
    // 읽은 파일 하나를 연 때의 모습이다.
    struct WatchedFile {
        static WatchedFile Look(platform::FileSystem& files, StringView path) noexcept;

        String path{TerrainAllocator()};
        // 없는 파일이 생기는 것도 바뀐 것이다.
        bool exists = false;
        uint64 bytes = 0;
        int64 modifiedTicks = 0;
    };

    void Close() noexcept;
    TerrainFileReport Watch(platform::FileSystem& files) noexcept;
    TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path) noexcept;

    TerrainHeightFormatRef format_;
    Array<TerrainFileTile> tiles_;
    Array<WatchedFile> watched_;
    IntVec2 tileCount_;
    // 타일 하나의 크기 후보다. sizes_와 차례가 같다.
    Array<TerrainFileSize> tileSizes_;
    Array<TerrainFileSize> sizes_;
};

} // namespace rocks
