#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::ui::gallery {

struct WebImageSample {
    StringView title;
    StringView url;
    StringView credit{};
};

inline constexpr usize WebImageSampleCount = 384;

Span<const WebImageSample> WebImageCatalog() noexcept;

} // namespace rocks::ui::gallery
