#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

namespace rocks::ui::gallery {

// Web Images 탭 견본 이미지 하나다(Docs/Design/UiToolkit 16장). credit은 툴팁에 보이는 출처다.
struct WebImageSample {
    StringView title;
    StringView url;
    StringView credit{};
};

// Web Images 탭 견본 목록이다(Programs/UiDemo/Content/WebImages.json5 — 주소가 코드에 박히지 않게
// 데이터 파일로 둔다). Load 뒤 Samples()의 문자열은 이 객체가 살아 있는 동안 유효하다.
//
// 파일 형식(JSON5): { version: 1, images: [ { title: "...", url: "https://...", credit: "..." } ]
// }. title·url은 비지 않은 문자열이고 url은 모두 달라야 한다(같은 주소는 캐시에서 한 이미지가
// 된다).
//
// 사용 예:
//   WebImageCatalog catalog(allocator);
//   if (auto loaded = catalog.Load(); !loaded) { return Fail(loaded); }
//   (void)gallery.Create(catalog.Samples());
class WebImageCatalog {
public:
    // 이 파일 형식 판이다(다르면 Load가 CorruptData).
    static constexpr int64 FormatVersion = 1;

    explicit WebImageCatalog(Allocator& allocator) noexcept;

    // 파일을 읽어 목록을 만든다. 파일이 없으면 NotFound(읽기 오류는 그 오류), 문법·형식이 틀리거나
    // 주소가 겹치면 CorruptData, 할당 실패는 OutOfMemory다. 실패는 모두 Error 로그로 원인을 남기고
    // 목록을 비운다.
    Result<void> Load() noexcept;
    Span<const WebImageSample> Samples() const noexcept;

private:
    Result<void> Fail(ErrorCode code) noexcept;

    Array<uint8> bytes_;
    JsonDocument document_;
    Array<WebImageSample> samples_;
};

} // namespace rocks::ui::gallery
