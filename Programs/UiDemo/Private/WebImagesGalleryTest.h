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

Result<void> VerifyWebImagesGallery(GalleryWindow& gallery, StringView baseUrl) noexcept;
Result<void> VerifyWebImagesPriority(GalleryWindow& gallery, const SharedPtr<DockManager>& area,
                                     StringView baseUrl) noexcept;

} // namespace rocks::ui::gallery
