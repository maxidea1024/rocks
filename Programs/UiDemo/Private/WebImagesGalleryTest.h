#pragma once

#include "Gallery/WebImages/WebImageCatalog.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks::ui {

class DockManager;
}

namespace rocks::ui::gallery {

class GalleryWindow;

// 갤러리 검증이 끝날 때까지 루프백 URL의 문자열을 소유한다.
class WebImagesGalleryTestCatalog {
public:
    static constexpr usize SampleCount = WebImageSampleCount;
    explicit WebImagesGalleryTestCatalog(Allocator& allocator) noexcept
        : allocator_(allocator), urls_(allocator) {
    }

    Result<void> Initialize(StringView baseUrl) noexcept;

    Span<const WebImageSample> Samples() const noexcept {
        return urls_.IsEmpty() ? Span<const WebImageSample>{}
                               : Span<const WebImageSample>{samples_};
    }

private:
    Allocator& allocator_;
    Array<String> urls_;
    WebImageSample samples_[SampleCount]{};
};

// --web-images-gallery-test=<URL>: 로컬 시험 서버(Rocks.ToolTests)의 견본으로 Web Images 탭을 채워
// 일괄 로드·멈춤·캐시 삭제·다시 로드를 실제 버튼으로 확인한다(서버가 단계별 요청 수를 검사한다).
// 실패하면 그 단계를 Error로 남기고 거짓이다(Main이 종료 코드 13).
bool VerifyWebImagesGallery(GalleryWindow& gallery, StringView baseUrl) noexcept;
// --web-images-priority-test: 화면 안 칸이 화면 밖 느린 요청보다 먼저 오는지 본다(종료 코드 14).
bool VerifyWebImagesPriority(GalleryWindow& gallery, const SharedPtr<DockManager>& area,
                             StringView baseUrl) noexcept;

} // namespace rocks::ui::gallery
