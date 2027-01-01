#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

namespace rocks {

class WorkerTaskContext;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

namespace rocks::editor {

// 워커가 처음부터 끝까지 그리는 썸네일이다(Docs/Design/RocksStrata 52.4절 7). 만드는 함수가 UI
// 스레드에서 재료를 채워 StartThumbnailPainting에 넘긴다. 넘긴 뒤에는 워커만 쓴다. 다른 객체를
// 가리키지 않는다: 일감이 먼저 사라질 수 있다.
class ROCKS_EDITORFRAMEWORK_API AssetThumbnailPainting {
public:
    virtual ~AssetThumbnailPainting() noexcept = default;

    // 그림을 out에 그린다. out의 할당자로 화소를 만들고 크기(변마다 1 이상
    // AssetThumbnailArgs::maxSize 이하)를 정한다. RGBA8, sRGB이고 위쪽 행부터다. 오래 걸리면 틈틈이
    // context의 취소를 보고 Cancelled로 끝낸다. 워커에서 한 번 부른다. 오류는 만들지 못한 썸네일이
    // 된다.
    virtual Result<void> Paint(const WorkerTaskContext& context,
                               raster::RasterImage& out) noexcept = 0;
};

// painting을 args.work로 워커에 맡기고 그 일감을 준다. 일감은 워커가 끝나면 그림을 옮긴다. 끝나기
// 전에 일감이 부서지면 취소를 요청하고 기다리지 않는다. 오류: args.work가 없음 NotReady, 빈
// painting InvalidArgument, 워커에 맡기기의 오류, 할당 실패.
//
// 사용 예(AssetThumbnailExtension::make):
//   auto painting = SharedPtr<FontNamePainting>::TryMake(args.allocator, args.allocator);
//   ... 에셋을 읽어 painting을 채운다 ...
//   return StartThumbnailPainting(args, SharedPtr<AssetThumbnailPainting>(painting.Value()));
ROCKS_EDITORFRAMEWORK_API Result<UniquePtr<AssetThumbnailJob>>
StartThumbnailPainting(const AssetThumbnailArgs& args,
                       SharedPtr<AssetThumbnailPainting> painting) noexcept;

} // namespace rocks::editor
