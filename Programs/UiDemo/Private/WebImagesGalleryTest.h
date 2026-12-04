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
    // 시험 견본 수다(실제 목록과 같은 규모 — 격자 가상화·우선순위가 여러 화면에 걸치게).
    static constexpr usize SampleCount = 384;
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
// allocator는 갤러리 트리보다 오래 살아야 한다(시험 Application이 트리에 붙는다).
bool VerifyWebImagesPriority(Allocator& allocator, GalleryWindow& gallery,
                             const SharedPtr<DockManager>& area, StringView baseUrl) noexcept;

} // namespace rocks::ui::gallery
