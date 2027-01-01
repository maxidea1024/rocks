#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/Path.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCompiler/ShaderPreprocessDefines.h>
#include <ShaderCompiler/ShaderPreprocessor.h>
#include <ShaderCompiler/ShaderSourceTree.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderToolLoader/ShaderToolCalls.h>
#include <ShaderToolLoader/ShaderToolLoader.h>
#include <TestSupport/RepositoryFile.h>
#include <TestSupport/Test.h>
#include <stdio.h>

using namespace rocks;
namespace plume_hlsl_compile_tests_file {

using namespace rocks::shader;

// Plume HLSL 백엔드 원문을 실제 셰이더 도구로 컴파일한다(Docs/Design/Plume/08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md 8.26.5절). 원문은 golden 셋(PlumeCompiler/Tests/Golden/Hlsl — 모듈
// 시험이 백엔드 출력과 byte 대조함)과 PlumeVmOps.rsh의 모든 연산을 부르는 kernel이다. 원문은 고정
// 엔트리 PlumeSimulationKernel.rsf에 메모리 include로 주고 PreprocessShader로 펼친 뒤(형식 정의의
// 정의 포함) 경고 없이 컴파일되어야 한다:
// - D3D12_SM6: DXC cs_6_0 -Gis(DXIL).
// - D3D11_SM5: FXC cs_5_0(직접 경로 — 이 원문은 대체 경로를 타지 않음).
// - VULKAN_SM5: DXC SPIR-V(Vulkan 1.1) → SPIRV-Tools 검증.
// - GLES31_ANDROID: DXC SPIR-V → SPIRV-Cross ESSL 320, 저장 버퍼 수·texel 버퍼(typed SRV) 수 ≤
//   형식 한도(PUD478 — 포트 golden Ports.hlsl은 포트 include 둘과 PlumePortData를 쓴다, 08.28-
//   Pu9g1PortGpuFunctions.ko.md 8.28.7절 — InfoPorts.hlsl은 렌더러 정보와 플러그인 MousePosition
//   include, 08.29.4절, ArrayPorts.hlsl은 배열 Get 다섯 꼴과 읽기 셋, 08.30.5절,
//   EmitterPropertiesPort.hlsl은 이미터 속성 읽기 셋, 08.31.7절).
// 도구 저장소가 없거나(bootstrap 전, CI) 호스트에 도구 구현이 없으면 SKIP이며 실패가 아니다.
namespace {

constexpr usize WorkingPathBytes = 1024;
constexpr char MousePluginShaderDirectory[] =
    "Engine/Plugins/Samples/PlumeMousePositionSample/Shaders";
constexpr uint64 MaxSourceBytes = 1024u * 1024u;
constexpr char KernelEntry[] = "/Engine/Private/Plume/PlumeSimulationKernel.rsf";
constexpr StringView KernelInclude = "/Engine/Generated/Plume/PlumeSimulationKernel.rsh";
constexpr StringView SimulationEntryPoint = "PlumeSimulateMain";
constexpr StringView OpsEntryPoint = "PlumeOpsMain";
constexpr StringView GoldenFolder = "/Engine/Source/Developer/PlumeCompiler/Tests/Golden/Hlsl/";
constexpr StringView OpsPath = "/Engine/Shaders/Private/Plume/PlumeVmOps.rsh";
constexpr StringView OpPrefix = "\nuint PlumeOp_";
// PlumeVmOps.rsh 연산 수(PlumeHlslBackendTests.cpp PlumeCompiler_HlslOpCoverage와 같은 수 — VM
// compute 연산 전부)다.
constexpr usize ExpectedOpCount = 81;

SystemAllocator& CompileTestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 저장소 파일 relative('/'로 시작)를 text에 읽는다.
bool ReadSource(StringView relative, String& text) noexcept {
    Array<uint8> bytes(CompileTestAllocator());
    return test::LoadRepositoryFile(relative, MaxSourceBytes, bytes) &&
           text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()))
               .IsOk();
}

bool ReadGolden(StringView name, String& text) noexcept {
    String path(CompileTestAllocator());
    return path.TryAppend(GoldenFolder).IsOk() && path.TryAppend(name).IsOk() &&
           ReadSource(path.View(), text);
}

bool AppendNumber(String& text, usize value) noexcept {
    char digits[24];
    const int count = snprintf(digits, sizeof(digits), "%zu", static_cast<size_t>(value));
    return count > 0 && text.TryAppend(StringView(digits, static_cast<usize>(count))).IsOk();
}

// PlumeVmOps.rsh의 `uint PlumeOp_<이름>(uint …)` 정의를 모두 부르는 kernel을 text에 둔다. 인자는
// 입력 버퍼의 서로 다른 word이고 결과는 xor로 모아 하나를 쓴다(죽은 코드로 빠지지 않게).
bool BuildOpsKernel(StringView ops, String& text, usize& opCount) noexcept {
    opCount = 0;
    if (!text.TryAppend("// Plume VM op compile kernel (FoundationTests).\n"
                        "#include \"/Engine/Private/Plume/PlumeVmOps.rsh\"\n"
                        "\n"
                        "Buffer<uint> PlumeOpsInput;\n"
                        "RWByteAddressBuffer PlumeOpsOutput;\n"
                        "\n"
                        "[numthreads(64, 1, 1)]\n"
                        "void PlumeOpsMain(uint i : SV_DispatchThreadID) {\n"
                        "    uint value = i;\n")
             .IsOk()) {
        return false;
    }

    usize cursor = 0;
    for (;;) {
        const StringView rest(ops.Data() + cursor, ops.ByteCount() - cursor);
        const usize found = rest.Find(OpPrefix, StringComparison::CaseSensitive);
        if (found == StringView::NotFound) {
            break;
        }

        const char* name = rest.Data() + found + 6;
        const char* end = ops.Data() + ops.ByteCount();
        const char* open = name;
        while (open < end && *open != '(') {
            ++open;
        }

        const char* close = open;
        usize commas = 0;
        bool empty = true;
        while (close < end && *close != ')') {
            commas += *close == ',' ? 1u : 0u;
            empty = empty && (*close == '(' || *close == ' ');
            ++close;
        }

        if (close >= end) {
            return false;
        }

        const usize arguments = empty ? 0u : commas + 1u;
        if (!text.TryAppend("    value ^= ").IsOk() ||
            !text.TryAppend(StringView(name, static_cast<usize>(open - name))).IsOk() ||
            !text.TryAppend("(").IsOk()) {
            return false;
        }

        for (usize argument = 0; argument < arguments; ++argument) {
            if ((argument != 0 && !text.TryAppend(", ").IsOk()) ||
                !text.TryAppend("PlumeOpsInput[i * 4u + ").IsOk() ||
                !AppendNumber(text, argument) || !text.TryAppend("u]").IsOk()) {
                return false;
            }
        }

        if (!text.TryAppend(");\n").IsOk()) {
            return false;
        }

        ++opCount;
        cursor = static_cast<usize>(close - ops.Data());
    }

    return text.TryAppend("    PlumeOpsOutput.Store(i * 4u, value);\n}\n").IsOk();
}

// 저장소 상대 디렉터리 relative를 가상 디렉터리 virtualRoot에 mount한다.
bool MountRepositoryDirectory(ShaderSourceTree& tree, StringView virtualRoot,
                              const char* relative) noexcept {
    char working[WorkingPathBytes];
    char directory[WorkingPathBytes];
    usize bytes = 0;
    if (!platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                        sizeof(working), bytes)) {
        return false;
    }

    const int count = snprintf(directory, sizeof(directory), "%s/%s", working, relative);
    return count > 0 && static_cast<usize>(count) < sizeof(directory) &&
           static_cast<bool>(tree.Mount(virtualRoot, directory));
}

// 소스 트리(저장소 Engine/Shaders를 /Engine에, MousePosition 샘플 플러그인 Shaders를
// /Plugin/PlumeMousePositionSample에 — 08.29-Pu9g2InfoPortsGpu.ko.md 8.29.3절)다.
bool MountEngine(ShaderSourceTree& tree) noexcept {
    return MountRepositoryDirectory(tree, "/Engine", EngineShaderSourceDirectory) &&
           MountRepositoryDirectory(tree, "/Plugin/PlumeMousePositionSample",
                                    MousePluginShaderDirectory);
}

// source를 형식 formatId의 compute 정의로 고정 엔트리에 넣어 펼친다.
bool Preprocess(const ShaderSourceTree& tree, const char* formatId, StringView source,
                ShaderFormatDefinition& format, PreprocessedShader& out) noexcept {
    const ShaderFormatStatus loaded =
        LoadShaderFormatDefinition(ShaderFormatDirectory, formatId, format);
    if (!loaded) {
        fprintf(stderr, "Plume HLSL compile: cannot load shader format %s\n", formatId);
        return false;
    }

    ShaderDefineSet defines(CompileTestAllocator());
    const ShaderSourceStatus built =
        BuildShaderPreprocessDefines(format, ShaderStageCompute, format.hlsl2021, {}, defines);
    if (!built) {
        fprintf(stderr, "Plume HLSL compile: %s defines failed: %s\n", formatId, built.message);
        return false;
    }

    const ShaderGeneratedInclude generated[] = {{KernelInclude, StringView(), source}};
    const ShaderSourceStatus preprocessed =
        PreprocessShader(tree, KernelEntry, defines.Defines(), out, {}, generated);
    if (!preprocessed) {
        fprintf(stderr, "Plume HLSL compile: %s preprocess failed: %s at %s:%u: %s\n", formatId,
                ShaderSourceErrorName(preprocessed.code), preprocessed.path, preprocessed.line,
                preprocessed.message);
        return false;
    }

    return true;
}

void PrintDiagnostics(const char* what, StringView name, StringView diagnostics) noexcept {
    if (!diagnostics.IsEmpty()) {
        fprintf(stderr, "Plume HLSL compile %s (%.*s):\n%.*s\n", what,
                static_cast<int>(name.ByteCount()), name.Data(),
                static_cast<int>(diagnostics.ByteCount()), diagnostics.Data());
    }
}

// "std430)"(raw 버퍼 — GLES 저장 버퍼) 수다.
usize CountStorageBuffers(StringView essl) noexcept {
    usize count = 0;
    usize cursor = 0;
    for (;;) {
        const StringView rest(essl.Data() + cursor, essl.ByteCount() - cursor);
        const usize found = rest.Find(StringView("std430)"), StringComparison::CaseSensitive);
        if (found == StringView::NotFound) {
            return count;
        }

        ++count;
        cursor += found + 7;
    }
}

// ESSL 안 texel 버퍼(usamplerBuffer — typed SRV) 수다.
usize CountTexelBuffers(StringView essl) noexcept {
    usize count = 0;
    usize cursor = 0;
    for (;;) {
        const StringView rest(essl.Data() + cursor, essl.ByteCount() - cursor);
        const usize found =
            rest.Find(StringView("samplerBuffer "), StringComparison::CaseSensitive);
        if (found == StringView::NotFound) {
            return count;
        }

        ++count;
        cursor += found + 14;
    }
}

// 원문 하나를 네 형식으로 컴파일한다. 도구가 이 호스트에 없는 경로는 SKIP 줄을 찍고 넘어간다.
void CompileEverywhere(const ShaderToolSet& tools, const ShaderSourceTree& tree, StringView name,
                       StringView source, StringView entry) noexcept {
    // D3D12_SM6: DXIL.
    {
        ShaderFormatDefinition format;
        PreprocessedShader shader(CompileTestAllocator());
        REQUIRE(Preprocess(tree, "D3D12_SM6", source, format, shader));
        const StringView arguments[] = {"-E", entry, "-T", "cs_6_0", "-HV", "2021", "-WX", "-Gis"};
        // 엔진 DXIL 컴파일(D3DShaderFormat)처럼 주 파일 이름을 주지 않는다. 전처리한 원문이라
        // include가 없고, "/Engine/…" 이름은 DXC가 /E 옵션으로 읽어 엔트리를 덮는다.
        DxcCompileRequest request;
        request.source = shader.text.View();
        request.arguments = arguments;
        DxcCompileResult result(CompileTestAllocator());
        const ShaderToolLoadStatus ran = CompileWithDxc(tools.Dxc(), request, result);
        if (ran.code == ShaderToolLoadCode::UnsupportedHost) {
            printf("[SKIP] Plume HLSL DXIL %.*s: DXC compile is not implemented on this host\n",
                   static_cast<int>(name.ByteCount()), name.Data());
        } else {
            if (!result.compiled || !result.diagnostics.IsEmpty()) {
                PrintDiagnostics("DXIL", name, result.diagnostics.View());
            }

            CHECK(ran && result.compiled && !result.object.IsEmpty());
            CHECK(result.diagnostics.IsEmpty());
        }
    }

    // D3D11_SM5: FXC 직접 경로.
    if (tools.HasFxc()) {
        ShaderFormatDefinition format;
        PreprocessedShader shader(CompileTestAllocator());
        REQUIRE(Preprocess(tree, "D3D11_SM5", source, format, shader));
        CHECK(!format.hlsl2021);
        FxcCompileRequest request;
        request.source = shader.text.View();
        request.entry = entry;
        request.profile = "cs_5_0";
        Array<uint8> object(CompileTestAllocator());
        String diagnostics(CompileTestAllocator());
        const ShaderToolOutcome compiled =
            CompileWithFxc(tools.Fxc(), request, object, diagnostics);
        if (compiled == ShaderToolOutcome::UnsupportedHost) {
            printf("[SKIP] Plume HLSL FXC %.*s: FXC is not implemented on this host\n",
                   static_cast<int>(name.ByteCount()), name.Data());
        } else {
            if (compiled != ShaderToolOutcome::Success || !diagnostics.IsEmpty()) {
                PrintDiagnostics("FXC", name, diagnostics.View());
            }

            CHECK(compiled == ShaderToolOutcome::Success && !object.IsEmpty());
            CHECK(diagnostics.IsEmpty());
        }
    } else {
        printf("[SKIP] Plume HLSL FXC %.*s: FXC is not available on this host\n",
               static_cast<int>(name.ByteCount()), name.Data());
    }

    // VULKAN_SM5·GLES31_ANDROID: DXC SPIR-V(-Gis 없음 — Vulkan 1.1이 SignedZeroInfNanPreserve를
    // 받지 않음, 8.26.4절).
    const char* const spirvFormats[] = {"VULKAN_SM5", "GLES31_ANDROID"};
    for (const char* formatId : spirvFormats) {
        ShaderFormatDefinition format;
        PreprocessedShader shader(CompileTestAllocator());
        REQUIRE(Preprocess(tree, formatId, source, format, shader));
        SpirvCompileRequest request;
        request.source = shader.text.View();
        request.entry = entry;
        request.profile = "cs_6_0";
        request.hlsl2021 = format.hlsl2021;
        Array<uint8> spirv(CompileTestAllocator());
        String diagnostics(CompileTestAllocator());
        const ShaderToolOutcome compiled = CompileHlslToSpirv(tools, request, spirv, diagnostics);
        if (compiled == ShaderToolOutcome::UnsupportedHost) {
            printf("[SKIP] Plume HLSL %s %.*s: DXC SPIR-V is not implemented on this host\n",
                   formatId, static_cast<int>(name.ByteCount()), name.Data());
            continue;
        }

        if (compiled != ShaderToolOutcome::Success || !diagnostics.IsEmpty()) {
            PrintDiagnostics(formatId, name, diagnostics.View());
        }

        REQUIRE(compiled == ShaderToolOutcome::Success && !spirv.IsEmpty());
        CHECK(diagnostics.IsEmpty());
        String validation(CompileTestAllocator());
        const bool valid = ValidateSpirv(tools.SpirvTools(), spirv.View(), validation);
        if (!valid) {
            PrintDiagnostics("SPIR-V validation", name, validation.View());
        }

        CHECK(valid);
        if (format.backend != ShaderBackend::OpenGL) {
            continue;
        }

        // GLES: typed buffer는 sampler 없이 읽으므로 dummy 샘플러와 결합할 수 있다(이름은 그대로).
        const SpirvGlslCombined combined[] = {{"PlumeInputData", "", "PlumeInputData", 0},
                                              {"PlumeUniformWords", "", "PlumeUniformWords", 1},
                                              {"PlumeFreeIds", "", "PlumeFreeIds", 2},
                                              {"PlumePortData", "", "PlumePortData", 3},
                                              {"PlumeOpsInput", "", "PlumeOpsInput", 0}};
        SpirvCrossRequest cross;
        cross.spirv = spirv.View();
        cross.target = SpirvCrossTarget::Essl;
        cross.esslVersion = 320;
        cross.stage = ShaderStageCompute;
        cross.glslDummySampler = true;
        cross.glslCombined = combined;
        String essl(CompileTestAllocator());
        String crossDiagnostics(CompileTestAllocator());
        const ShaderToolOutcome crossed =
            CrossCompileSpirv(tools.SpirvCross(), cross, essl, crossDiagnostics);
        if (crossed != ShaderToolOutcome::Success) {
            PrintDiagnostics("ESSL", name, crossDiagnostics.View());
        }

        REQUIRE(crossed == ShaderToolOutcome::Success);
        CHECK(essl.View().Find(StringView("#version 320 es"), StringComparison::CaseSensitive) !=
              StringView::NotFound);
        const usize storageBuffers = CountStorageBuffers(essl.View());
        printf("[Plume HLSL] %.*s ESSL storage buffers %zu (limit %u)\n",
               static_cast<int>(name.ByteCount()), name.Data(), static_cast<size_t>(storageBuffers),
               format.limits.storageBuffers);
        CHECK(storageBuffers <= format.limits.storageBuffers);
        const usize texelBuffers = CountTexelBuffers(essl.View());
        printf("[Plume HLSL] %.*s ESSL texel buffers %zu (limit %u)\n",
               static_cast<int>(name.ByteCount()), name.Data(), static_cast<size_t>(texelBuffers),
               format.limits.sampledTextures);
        CHECK(texelBuffers <= format.limits.sampledTextures);
    }
}

// 도구 저장소를 연다. 없으면 false(SKIP)다.
bool OpenTools(ShaderToolSet& tools, const char* test) noexcept {
    char root[MaxShaderToolPathBytes];
    usize rootBytes = 0;
    if (!GetShaderToolStoreRoot(root, sizeof(root), rootBytes)) {
        printf("[SKIP] %s: no tool store on this platform\n", test);
        return false;
    }

    const ShaderToolLoadStatus opened = tools.Open(root, rootBytes);
    if (opened.code == ShaderToolLoadCode::NotBootstrapped ||
        opened.code == ShaderToolLoadCode::UnsupportedHost) {
        printf("[SKIP] %s: %s %s (%s)\n", test, opened.tool != nullptr ? opened.tool : "?",
               ShaderToolLoadCodeName(opened.code), ShaderToolLoadMessage(opened.code));
        return false;
    }

    if (!opened) {
        fprintf(stderr, "%s: shader tool open failed: %s %s\n", test,
                opened.tool != nullptr ? opened.tool : "?", ShaderToolLoadCodeName(opened.code));
    }

    return static_cast<bool>(opened);
}

} // namespace

TEST(PlumeHlsl_GoldenKernelsCompileOnEveryBackend) {
    ShaderToolSet tools;
    if (!OpenTools(tools, "PlumeHlsl_GoldenKernelsCompileOnEveryBackend")) {
        return;
    }

    ShaderSourceTree tree(CompileTestAllocator());
    REQUIRE(MountEngine(tree));
    const StringView goldens[] = {"Minimal.hlsl",    "Full.hlsl",
                                  "Ports.hlsl",      "InfoPorts.hlsl",
                                  "ArrayPorts.hlsl", "EmitterPropertiesPort.hlsl"};
    for (const StringView name : goldens) {
        String source(CompileTestAllocator());
        REQUIRE(ReadGolden(name, source));
        CompileEverywhere(tools, tree, name, source.View(), SimulationEntryPoint);
    }
}

TEST(PlumeHlsl_EveryVmOpCompilesOnEveryBackend) {
    ShaderToolSet tools;
    if (!OpenTools(tools, "PlumeHlsl_EveryVmOpCompilesOnEveryBackend")) {
        return;
    }

    ShaderSourceTree tree(CompileTestAllocator());
    REQUIRE(MountEngine(tree));
    String ops(CompileTestAllocator());
    REQUIRE(ReadSource(OpsPath, ops));
    String kernel(CompileTestAllocator());
    usize opCount = 0;
    REQUIRE(BuildOpsKernel(ops.View(), kernel, opCount));
    CHECK(opCount == ExpectedOpCount);
    CompileEverywhere(tools, tree, "PlumeVmOps", kernel.View(), OpsEntryPoint);
}

} // namespace plume_hlsl_compile_tests_file
