#pragma once

#include "FontPageFile.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TextLayout/TextBackend.h>

namespace rocks {

class WorkerTaskContext;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

// 글꼴 썸네일의 그림을 그린다(Docs/Design/Font 17.8절, UE UFontThumbnailRenderer). 상태가 없고 어느
// 스레드에서나 부른다. 그림은 검은 바탕에 흰 글자인 RGBA8이다.
namespace rocks::editor {

// name을 faces마다 한 줄씩 size × size 그림에 그린다. 글자는 그림이 256일 때 28pt이고 그림의 크기를
// 따라 바뀐다. 오른쪽부터 읽는 이름은 오른쪽에 맞춘다. 넘치는 글자와 줄은 잘린다. 열거나 그리지
// 못하는 face의 줄은 건너뛰고 까닭은 로그에 남는다. face에 없는 글자는 그 face의 대체 글리프다.
// context가 있으면 줄마다 취소를 본다. 오류: 빈 이름이나 빈 faces, size가 0 InvalidArgument, 한
// 줄도 그리지 못했으면 마지막 까닭, 취소 Cancelled, InitializeTextLibraries 전 NotReady, 할당 실패.
//
// 사용 예:
//   raster::RasterImage image(allocator);
//   auto done = PaintFontNames(allocator, "Title", descs.View(), 256, &context, image);
Result<void> PaintFontNames(Allocator& allocator, StringView name,
                            Span<const text::FontFaceDesc> faces, uint32 size,
                            const WorkerTaskContext* context, raster::RasterImage& out) noexcept;

// 미리 구운 페이지의 원본 화소 pixels를 그린다. 글자는 알파에 있다. distanceFieldRadius가 0보다
// 크면 거리장 페이지이고 글자의 경계를 구해 그린다(PrebakedFontData::distanceFieldRadius). 긴 변이
// maxSize보다 크면 비율을 지켜 줄이고, 작으면 원래 크기다. 오류: 화소의 수가 shape와 다르거나
// maxSize가 0 InvalidArgument, 실수 형식 Unsupported, 할당 실패.
Result<void> PaintFontPage(Allocator& allocator, const FontPageShape& shape,
                           Span<const uint8> pixels, float distanceFieldRadius, uint32 maxSize,
                           raster::RasterImage& out) noexcept;

} // namespace rocks::editor
