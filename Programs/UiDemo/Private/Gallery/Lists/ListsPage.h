#pragma once

#include "ListsSample.h"

#include "../GalleryParts.h"

namespace rocks::ui::gallery {

// 견본 상태는 root보다 먼저 선언해 나중에 부서진다(원본·델리게이트가 견본을 가리킨다).
struct ListsPage {
    SharedPtr<ListsSample> sample;
    SharedPtr<Element> root;
};

Result<ListsPage> BuildListsPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
