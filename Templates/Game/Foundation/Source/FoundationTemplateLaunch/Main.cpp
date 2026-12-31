#include <GameObject.generated.h>
#include <FoundationTemplate/FoundationTemplate.module.generated.h>
#include <Launch/EntryPoint.h>

namespace {

// Game body. Launch (the common entry layer) calls it after installing crash reporting and
// capturing the command line; the return value is the process exit code.
int Run(rocks::launch::ApplicationContext& context) noexcept {
    // The process-wide general-purpose allocator (BinnedAllocator by default). Everything
    // allocated from it must be returned before this function returns.
    rocks::Allocator& allocator = context.DefaultAllocator();
    rocks::TypeRegistry types(allocator);
    // RegisterModuleTypes (declared in the module generated header, defined in the module generated
    // source that the build compiles into the FoundationTemplate game module) registers the
    // reflection types of the game module and its dependencies, bases first.
    // GeneratedType<foundationtemplate::GameObject> comes from the generated header of that type,
    // <GameObject.generated.h>.
    rocks::ModuleRegistration registration(types, allocator);
    if (!rocks::generated::FoundationTemplate::RegisterModuleTypes(registration)) {
        return 1;
    }
    rocks::ObjectRegistry objects(allocator, types, {100, 1});
    auto created = objects.NewObject<foundationtemplate::GameObject>(
        objects.OwnerAccess(), rocks::GeneratedType<foundationtemplate::GameObject>::Id());
    if (!created) {
        return 2;
    }
    auto borrowed = objects.Resolve<foundationtemplate::GameObject>(objects.OwnerAccess(),
                                                                    created.Value().Handle());
    if (!borrowed) {
        return 3;
    }
    auto object = borrowed.Value().Get();
    return object && object.Value()->health == 100 ? 0 : 4;
}

// The name names crash report folders (Saved/Crashes/FoundationTemplate-<start UTC>-<pid>/).
const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription Description{
        .name = "FoundationTemplate",
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .run = &Run};
    return Description;
}

} // namespace

// Defines the platform entry point (wmain on Windows, main elsewhere).
ROCKS_IMPLEMENT_APPLICATION(Describe)
