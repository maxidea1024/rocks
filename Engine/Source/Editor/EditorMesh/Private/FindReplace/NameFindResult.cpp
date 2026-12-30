#include "NameFindResult.h"

namespace rocks::editor {

StringView NameFindResult::Name() const noexcept {
    const StringView whole = path.View();
    const usize slash =
        whole.Find("/", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
    return slash == StringView::NotFound
               ? whole
               : whole.SliceBytes(slash + 1, whole.ByteCount() - slash - 1);
}

} // namespace rocks::editor
