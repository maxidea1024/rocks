#include <GameObject.generated.h>
#include <FoundationTemplate/FoundationTemplate.module.generated.h>
#include <Launch/EntryPoint.h>

namespace {

// Server body. Launch (the common entry layer) calls it after installing crash reporting and
// capturing the command line; the return value is the process exit code. The game code lives in the
// FoundationTemplate module, which the Game target links too; only the entry point is separate.
int Run(rocks::launch::ApplicationContext& context) noexcept {
    rocks::Allocator& allocator = context.DefaultAllocator();
    rocks::TypeRegistry types(allocator);
    rocks::ModuleRegistration registration(types, allocator);
    if (!rocks::generated::FoundationTemplate::RegisterModuleTypes(registration)) {
        return 1;
    }
    // The game types are known to the server. World setup and the server frame loop go here.
    return types.Acquire(rocks::GeneratedType<foundationtemplate::GameObject>::Id()) ? 0 : 2;
}

// The name names crash report folders (Saved/Crashes/FoundationTemplateServer-<start UTC>-<pid>/).
const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription Description{
        .name = "FoundationTemplateServer",
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .run = &Run};
    return Description;
}

} // namespace

// Defines the platform entry point (wmain on Windows, main elsewhere).
ROCKS_IMPLEMENT_APPLICATION(Describe)
