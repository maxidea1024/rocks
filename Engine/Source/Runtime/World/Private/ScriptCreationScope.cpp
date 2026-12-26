#include <Core/Result.h>
#include <World/ScriptCreationScope.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>

namespace rocks {

ScriptCreationScope::ScriptCreationScope(World& world) noexcept {
    ScriptObjectHost* const host = world.ScriptObjects();
    if (host == nullptr) {
        return;
    }

    auto begun = host->BeginCreation();
    if (!begun) {
        refusal_ = begun.Error();
        return;
    }

    host_ = host;
    creation_ = begun.Value();
}

ScriptCreationScope::~ScriptCreationScope() {
    if (host_ != nullptr) {
        host_->EndCreation(creation_);
    }
}

} // namespace rocks
