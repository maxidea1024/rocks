#include "ShellDevice.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>

namespace rocks::editor {

Result<UniquePtr<graphics::Device>> CreateShellDevice(Allocator& allocator, ModuleLoader& modules,
                                                      graphics::Backend backend,
                                                      const graphics::DeviceDesc& desc) noexcept {
    using Created = Result<UniquePtr<graphics::Device>>;
    auto* backends = modules.Services().Find<graphics::GraphicsBackendRegistry>();
    const graphics::GraphicsDeviceFactory create =
        backends != nullptr ? backends->Factory(backend) : nullptr;
    if (create == nullptr) {
        Log::Error(LogEditorFramework, "No device factory is registered for the {Backend} backend",
                   StringView(graphics::BackendName(backend)));
        return Created::Failure(ErrorCode::NotFound);
    }

    auto created = create(allocator, desc, nullptr);
    if (!created) {
        Log::Error(LogEditorFramework,
                   "The {Backend} graphics device could not be created ({Error})",
                   StringView(graphics::BackendName(backend)), ErrorCodeName(created.Error()));
    }

    return created;
}

} // namespace rocks::editor
