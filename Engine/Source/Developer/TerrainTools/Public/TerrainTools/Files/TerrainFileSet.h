#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainFileTile.h>

namespace rocks {

class TerrainFileFormat;
struct TerrainEncodedFile;

namespace platform {

class FileSystem;

} // namespace platform

// 함께 한 장이 되는 파일들이다: 파일 하나나 타일들(Docs/Design/Terrain 7.9.5절). 값의 타입과
// 상관없는 일만 한다. 타일을 찾고, 크기를 맞춰 보고, 바뀌었는지 보고, 쓴 파일들을 한꺼번에 바꾼다.
// 값까지 읽으려면 TerrainSampleFile을 쓴다.
//
// 스레드: 한 번에 한 스레드가 쓴다. 작업 스레드에서 열어도 된다.
class ROCKS_TERRAINTOOLS_API TerrainFileSet final {
public:
    TerrainFileSet() noexcept;

    // encoded를 앞에서부터 쓴다. 폴더가 없으면 만든다. 모두 임시 파일에 다 쓴 뒤에 바꾸므로,
    // 쓰다가 실패하면 원래 파일들이 그대로다. onlyIfExists인 파일은 이미 있을 때만 쓴다.
    static TerrainFileReport Write(platform::FileSystem& files,
                                   Span<const TerrainEncodedFile> encoded) noexcept;

    // path의 타일을 찾고 크기를 읽는다. flipY는 타일의 세로 순서를 뒤집는다(파일 하나면 뜻이
    // 없다). 타일마다 크기 목록이 같아야 하고, 붙인 크기가 TerrainFileSize의 상한을 넘으면
    // Error다. Error면 닫힌다. format은 부르는 동안만 쓴다.
    TerrainFileReport Open(platform::FileSystem& files, StringView path,
                           const TerrainFileFormat& format, bool flipY) noexcept;
    void Close() noexcept;

    // 붙인 전체의 크기 후보다. TileSizes와 차례가 같다.
    Span<const TerrainFileSize> Sizes() const noexcept {
        return sizes_.View();
    }
    // 타일 하나의 크기 후보다.
    Span<const TerrainFileSize> TileSizes() const noexcept {
        return tileSizes_.View();
    }
    // 파일 하나면 하나다.
    Span<const TerrainFileTile> Tiles() const noexcept {
        return tiles_.View();
    }

    // 연 뒤에 파일이 바뀌었거나 사라졌는지다. 타일마다, 그리고 형식이 함께 읽는 파일(RAW의
    // .json)마다 크기와 고친 시각을 본다. 열지 않았거나 열지 못했으면 늘 참이다.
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

    TerrainFileReport Watch(platform::FileSystem& files, const TerrainFileFormat& format) noexcept;
    TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path,
                                const TerrainFileFormat& format) noexcept;

    Array<TerrainFileTile> tiles_;
    Array<WatchedFile> watched_;
    IntVec2 tileCount_;
    Array<TerrainFileSize> tileSizes_;
    Array<TerrainFileSize> sizes_;
};

} // namespace rocks
