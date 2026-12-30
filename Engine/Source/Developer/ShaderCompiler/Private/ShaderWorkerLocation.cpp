#include <ShaderCompiler/ShaderWorkerLocation.h>

#include <Core/CompanionProgram.h>

namespace rocks::shader {

namespace ShaderWorkerLocation_cpp {

constexpr StringView WorkerName = "ShaderCompileWorker";

} // namespace ShaderWorkerLocation_cpp

bool FindShaderCompileWorker(char* out, usize capacity) noexcept {
    return FindCompanionProgram(ShaderWorkerLocation_cpp::WorkerName, out, capacity);
}

bool FindShaderCompileWorkerFrom(const char* executableDirectory, char* out,
                                 usize capacity) noexcept {
    return executableDirectory != nullptr &&
           FindCompanionProgramFrom(ShaderWorkerLocation_cpp::WorkerName, executableDirectory, out,
                                    capacity);
}

} // namespace rocks::shader
