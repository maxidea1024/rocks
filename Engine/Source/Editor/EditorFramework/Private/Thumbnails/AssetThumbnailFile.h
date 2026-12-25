#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>

// 썸네일 파일 하나의 읽기·쓰기와 폴더 정리다(Docs/Design/RocksStrata 52.4절 8·9). 파일은
// `<directory>/<열쇠 앞 두 글자>/<열쇠>.png`다. 워커에서 부른다 — files·allocator는 여러 스레드가
// 함께 써도 되는 것이어야 한다.
namespace rocks::editor {

// key 그림을 out에 읽는다. 파일이 없으면 거짓이다. 깨졌거나 규격(RGBA8, 변마다
// AssetThumbnailMaxSize 이하)이 아니면 파일을 지우고 거짓이다. 오래된 파일은 수정 시각을 지금으로
// 바꾼다(정리가 쓴 순서를 안다). 오류: 파일 IO 오류, 할당 실패.
//
// 사용 예:
//   raster::RasterImage image(allocator);
//   auto found = ReadAssetThumbnail(files, allocator, directory, key, image);
//   if (found && found.Value()) { … }
Result<bool> ReadAssetThumbnail(platform::FileSystem& files, Allocator& allocator,
                                StringView directory, const ContentHash& key,
                                raster::RasterImage& out) noexcept;

// image를 key 파일로 쓴다(임시 파일에 쓰고 바꿔치기 — 쓰다 끊겨도 깨진 파일이 남지 않는다). 오류:
// PNG 부호화 오류, 파일 IO 오류, 할당 실패.
Result<void> WriteAssetThumbnail(platform::FileSystem& files, Allocator& allocator,
                                 StringView directory, const ContentHash& key,
                                 const raster::RasterImage& image) noexcept;

// 폴더의 그림이 maxBytes를 넘으면 수정 시각이 오래된 것부터 지워 maxBytes 이하로 만든다. 지운 파일
// 수를 돌려준다. 폴더가 없으면 0이다. 지우지 못한 파일은 건너뛴다. 오류: 폴더 열거 오류, 할당 실패.
Result<usize> TrimAssetThumbnails(platform::FileSystem& files, Allocator& allocator,
                                  StringView directory, uint64 maxBytes) noexcept;

} // namespace rocks::editor
