#include "ListsSample.h"

namespace rocks::ui::gallery {

usize ListsSample::ViewCount() const noexcept {
    return ListsViewCount;
}

ListView* ListsSample::ViewAt(usize index) const noexcept {
    ListView* const views[ListsViewCount] = {list.Get(), tiles.Get(), tree.Get()};
    return index < ListsViewCount ? views[index] : nullptr;
}

void ListsSample::RefreshViews() noexcept {
    for (usize i = 0; i < ViewCount(); ++i) {
        if (ListView* view = ViewAt(i)) {
            view->Refresh();
        }
    }
}

} // namespace rocks::ui::gallery
