#include <PolyteBuild/PolyteAssembly.h>

namespace rocks {

Result<void> BuildPolyteDag(const PolyteDagInput& input, PolyteDag& out,
                            PolyteDagIssue* issue) noexcept {
    PolyteAssemblyInput assembly;
    assembly.mesh = input;
    return BuildPolyteAssembly(assembly, out, issue);
}

} // namespace rocks
