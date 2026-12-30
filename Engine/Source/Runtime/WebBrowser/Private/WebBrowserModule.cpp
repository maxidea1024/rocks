#include <Core/Module/ModuleEntry.h>
#include <WebBrowser/BrowserEngineRegistry.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::web::BrowserEngineRegistry)

ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, WebBrowser)
