#include <EditorBackend/Transactions/ObjectReplaceScope.h>

namespace rocks::editor {

ObjectReplaceScope::ObjectReplaceScope(TransactionHistory& history) noexcept : history_(history) {
    if (auto opened = history_.BeginObjectReplace(); !opened) {
        error_ = opened.Error();
    }
}

ObjectReplaceScope::~ObjectReplaceScope() noexcept {
    if (IsOpen()) {
        history_.EndObjectReplace();
    }
}

} // namespace rocks::editor
