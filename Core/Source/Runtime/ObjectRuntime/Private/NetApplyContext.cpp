#include <Object/NetApplyContext.h>

namespace rocks {

namespace {

constinit const NetApplyContext NoContext{};
constinit thread_local const NetApplyContext* currentContext = &NoContext;

} // namespace

const NetApplyContext& NetApplyContext::Current() noexcept {
    return *currentContext;
}

NetApplyScope::NetApplyScope(const NetApplyContext& context) noexcept : outer_(currentContext) {
    currentContext = &context;
}

NetApplyScope::~NetApplyScope() {
    currentContext = outer_;
}

} // namespace rocks
