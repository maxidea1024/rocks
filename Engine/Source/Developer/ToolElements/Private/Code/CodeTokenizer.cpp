#include <ToolElements/Code/CodeTokenizer.h>

namespace rocks::ui {

CodeTokenizer::~CodeTokenizer() noexcept = default;

StringView CodeTokenizer::LineComment() const noexcept {
    return {};
}

} // namespace rocks::ui
