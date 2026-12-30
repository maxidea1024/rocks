#include <AbilityCues/CueElement.h>

namespace rocks {

CueElement::CueElement(Allocator& allocator) noexcept : condition(allocator) {
}

CueElement::~CueElement() noexcept = default;

} // namespace rocks
