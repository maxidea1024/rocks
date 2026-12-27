#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>

// 프로젝트 썸네일 파일이다(Docs/Design/RocksStrata 43.4.5절 — UE GetThumbnailForProject·
// UThumbnailManager::CaptureProjectThumbnail). 사람이 둔 `<프로젝트>/<이름>.png`가 먼저고, 없으면
// 에디터가 끝날 때 찍은 `<프로젝트>/Saved/AutoScreenshot.png`다. descriptor는 `.rocksproject` 파일
// 경로다.
namespace rocks::editor {

// 썸네일 한 변의 상한이다(UE AutoScreenshotSize).
inline constexpr uint32 ProjectPictureSize = 192;
// 읽는 파일의 상한이다(사람이 둔 그림은 크기를 모른다).
inline constexpr uint64 ProjectPictureMaxBytes = uint64{64} * 1024 * 1024;
inline constexpr uint32 ProjectPictureMaxDimension = 8192;

// 찾은 그림 파일이다. path가 비면 그림이 없다. modifiedTicks와 size가 같으면 같은 파일로 본다.
struct ProjectPictureFile {
    explicit ProjectPictureFile(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    int64 modifiedTicks = 0;
    uint64 size = 0;
};

// descriptor의 그림 파일을 out에 찾는다. 없으면 빈 경로로 성공한다. 볼 수 없는 파일은 없는 것으로
// 본다. 오류: 잘못된 경로 InvalidArgument, 할당 실패.
//
// 사용 예:
//   ProjectPictureFile file(allocator);
//   if (FindProjectPicture(files, allocator, descriptor, file) && !file.path.IsEmpty()) { … }
Result<void> FindProjectPicture(platform::FileSystem& files, Allocator& allocator,
                                StringView descriptor, ProjectPictureFile& out) noexcept;

// 사람이 둔 `<프로젝트>/<이름>.png`가 있는가다(있으면 화면을 찍지 않는다). 오류는
// FindProjectPicture와 같다.
Result<bool> HasOwnProjectPicture(platform::FileSystem& files, Allocator& allocator,
                                  StringView descriptor) noexcept;

// image(RGBA8)를 썸네일로 만든다: 가운데 정사각형을 자르고 한 변이 ProjectPictureSize보다 크면
// 줄인다. 오류: RGBA8이 아니거나 빈 그림 InvalidArgument, 할당 실패.
Result<void> MakeProjectPicture(const raster::RasterImage& image, Allocator& allocator,
                                raster::RasterImage& out) noexcept;

// path의 PNG를 읽어 썸네일로 만든다. 회색조·16비트 그림도 받는다. 오류: 파일 IO 오류(없으면
// NotFound), 상한을 넘음 CapacityExceeded, 깨진 파일 CorruptData·Unsupported, 할당 실패.
Result<void> ReadProjectPicture(platform::FileSystem& files, Allocator& allocator, StringView path,
                                raster::RasterImage& out) noexcept;

// viewport 화소(RGBA8, 위에서 아래)를 썸네일로 만들어 `Saved/AutoScreenshot.png`에 쓴다. 알파는
// 모두 불투명으로 한다(viewport의 알파는 뜻이 없다). 폴더가 없으면 만든다. 오류: 화소 수가 크기와
// 다르거나 크기가 0이면 InvalidArgument, 부호화·파일 IO 오류, 할당 실패.
//
// 사용 예(셸이 끝날 때):
//   if (auto wrote = WriteProjectScreenshot(files, allocator, descriptor, rgba.View(), w, h);
//       !wrote) { Log::Warning(…); }
Result<void> WriteProjectScreenshot(platform::FileSystem& files, Allocator& allocator,
                                    StringView descriptor, Span<const uint8> rgba, uint32 width,
                                    uint32 height) noexcept;

} // namespace rocks::editor
