#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainEncodedFile.h>
#include <TerrainTools/Files/TerrainFileMessages.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSet.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 가져올 파일 하나다(Docs/Design/Terrain 7.9.5절 — UE FLandscapeTiledImage). 파일 하나나 타일들을
// 열어 크기를 알아내고, 고른 크기로 읽어 한 장으로 붙인다. 쓰기는 Write 하나다(8.9.8절).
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
template <class TSample>
class TerrainSampleFile final {
public:
    using FormatRef = TerrainSampleFormatRef<TSample>;
    using Image = TerrainSampleImage<TSample>;

    // image를 path에 쓴다. 형식이 함께 두는 파일도 쓴다. 폴더가 없으면 만든다. 임시 파일에 다 쓴
    // 뒤 바꾸므로, 실패하면 path에 있던 파일은 그대로다. format이 null이거나 쓸 수 없는 형식이면
    // Unsupported, 크기와 값의 수가 맞지 않는 image면 InvalidArgument Error다. 작업 스레드에서
    // 불러도 된다.
    //
    // 사용 예:
    //   TerrainFileReport report =
    //       TerrainWeightFile::Write(files, path, formats.FindWeight(path), image);
    static TerrainFileReport Write(platform::FileSystem& files, StringView path,
                                   const FormatRef& format, const Image& image) noexcept {
        if (!format) {
            return TerrainFileMessages::NotWritable(path);
        }

        if (!image.IsValid()) {
            return TerrainFileMessages::WriteFailed(path, ErrorCode::InvalidArgument);
        }

        Array<TerrainEncodedFile> encoded(TerrainAllocator());
        TerrainFileReport report = format->Encode(path, image.size, image.values.View(), encoded);
        if (!report.IsError()) {
            report.Merge(TerrainFileSet::Write(files, encoded.View()));
        }

        return report;
    }

    // path의 타일을 찾고 크기를 읽는다. format이 null이면 모르는 형식 Error다. 나머지는
    // TerrainFileSet::Open과 같다. Error면 Sizes()는 비어 있다.
    TerrainFileReport Open(platform::FileSystem& files, StringView path, FormatRef format,
                           bool flipY) noexcept {
        set_.Close();
        format_ = Move(format);
        if (!format_) {
            return TerrainFileMessages::UnknownFormat(path);
        }

        TerrainFileReport report = set_.Open(files, path, *format_.format, flipY);
        if (report.IsError()) {
            format_ = {};
        }

        return report;
    }

    // 붙인 전체의 크기 후보다.
    Span<const TerrainFileSize> Sizes() const noexcept {
        return set_.Sizes();
    }

    bool IsTiled() const noexcept {
        return set_.Tiles().Size() > 1;
    }

    // Sizes()[index] 크기로 읽어 values에 담는다(행 우선). index는 Sizes().Size()보다 작고
    // ReleaseFormat을 부르기 전이다(계약). Error면 values는 비어 있다.
    TerrainFileReport Read(platform::FileSystem& files, usize index,
                           Array<TSample>& values) const noexcept {
        ROCKS_ASSERT(index < Sizes().Size() && format_);
        values.Clear();
        if (!IsTiled()) {
            return format_->Read(files, set_.Tiles()[0].path.View(), set_.TileSize(0, index),
                                 values);
        }

        const TerrainFileSize& whole = Sizes()[index];
        if (auto resized = values.TryResize(whole.Count()); !resized) {
            return TerrainFileMessages::OutOfMemory();
        }

        TerrainFileReport report;
        Array<TSample> tileValues(TerrainAllocator());
        const usize stride = static_cast<usize>(whole.width);
        const Span<const TerrainFileTile> tiles = set_.Tiles();
        for (usize tile = 0; tile < tiles.Size(); ++tile) {
            const TerrainFileSize& tileSize = set_.TileSize(tile, index);
            report.Merge(format_->Read(files, tiles[tile].path.View(), tileSize, tileValues));
            if (report.IsError()) {
                values.Clear();
                return report;
            }

            const usize rowCount = static_cast<usize>(tileSize.width);
            const usize rows = static_cast<usize>(tileSize.height);
            const usize left = static_cast<usize>(set_.TileStart(tile, index).x);
            const usize top = static_cast<usize>(set_.TileStart(tile, index).y);
            for (usize y = 0; y < rows; ++y) {
                platform::MemoryCopy(values.Data() + (top + y) * stride + left,
                                     tileValues.Data() + y * rowCount, rowCount * sizeof(TSample));
            }
        }

        return report;
    }

    // 다 읽었다. 형식을 놓아 그 모듈이 내려갈 수 있게 한다. Sizes와 HasChanged는 그대로 쓴다.
    void ReleaseFormat() noexcept {
        format_ = {};
    }

    // 연 뒤에 파일이 바뀌었거나 사라졌는지다(TerrainFileSet::HasChanged). 읽은 값을 오래 쥐는 쪽이
    // 쓰기 직전에 부른다.
    bool HasChanged(platform::FileSystem& files) const noexcept {
        return set_.HasChanged(files);
    }

private:
    FormatRef format_;
    TerrainFileSet set_;
};

using TerrainHeightFile = TerrainSampleFile<uint16>;
using TerrainWeightFile = TerrainSampleFile<uint8>;

} // namespace rocks
