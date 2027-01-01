#include "ShaderManagerTestSupport.h"

#include <ShaderCompiler/ShaderDiagnostics.h>

using namespace rocks;
namespace shader_source_layout_compile_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_manager_test;

// 컴파일할 글의 꼴(Docs/Design/ShaderSystem 16.10절 SSD123–SSD125)을 실제 워커와 도구로 보는
// 시험이다: 주석만 바꾼 원문의 키, 꼴마다의 결과 byte, 진단의 위치, 글을 버린 job.

constexpr char HeaderPath[] = "Project/Shaders/Layout/Part.rsh";
constexpr char MaterialBroken[] =
    "// generated\n\nfloat4 MaterialColor() {\n    return missingMaterial;\n"
    "}\n";

// 오류 종류마다의 원문이다. 진단의 위치를 두 꼴로 견준다.
struct BrokenSource {
    const char* name;
    const char* text;
    // 진단에 있어야 하는 파일이다.
    const char* path;
};

constexpr BrokenSource BrokenSources[] = {
    // 헤더 안의 모르는 이름이다.
    {"Header",
     "// comment\n#include \"Layout/Part.rsh\"\nfloat4 PSMain() : SV_Target { return "
     "PartColor(); }\n",
     "/Project/Layout/Part.rsh"},
    // 여러 줄에 걸친 매크로 호출과 줄 이음이다.
    {"Macro",
     "#define SUM(a, b) ((a) + (b))\n\n\n\nfloat4 PSMain() : SV_Target\n{\n"
     "    /* note */ float x = SUM(1.0,\n          missingInCall); \\\n  float y = "
     "missingAfterSplice;\n    return x + y;\n}\n",
     "/Project/Macro.rsf"},
    // 빠진 ';'(앞 토큰의 끝)이다.
    {"Semicolon",
     "float4 PSMain() : SV_Target\n{\n    float   value = 1.0   // no semicolon\n\n\n"
     "    return value;\n}\n",
     "/Project/Semicolon.rsf"},
    // 뜻밖의 파일 끝이다.
    {"End", "float4 PSMain() : SV_Target\n{\n    return 1.0;\n\n// the brace is missing\n",
     "/Project/End.rsf"},
    // 메모리 원문 안의 모르는 이름이다.
    {"Memory",
     "#include \"/Engine/Generated/Material.rsh\"\nfloat4 PSMain() : SV_Target { return "
     "MaterialColor(); }\n",
     "/Engine/Generated/Material.rsh"},
};
constexpr usize BrokenSourceCount = sizeof(BrokenSources) / sizeof(BrokenSources[0]);

// 준비하지 못하면 이유를 찍고 false다.
bool MakeCase(ManagerCase& test, const char* tag, const char* name) noexcept {
    const char* skip = nullptr;
    if (test.Make(tag, skip)) {
        return true;
    }

    if (skip != nullptr) {
        printf("[SKIP] %s: %s\n", name, skip);
    }

    return false;
}

Result<void> CompileWith(ManagerCase& test, const char* work, ShaderSourceLayout layout,
                         usize retained, Span<const ShaderCompileJob> jobs,
                         Array<ShaderCompileJobResult>& out) noexcept {
    ShaderCompileManagerConfig config = test.Config(work);
    config.workerCount = 2;
    config.sourceLayout = layout;
    config.maxRetainedSourceBytes = retained;
    ShaderCompileManager manager(config);
    if (auto started = manager.Start(); !started) {
        return started;
    }

    return manager.Compile(jobs, out);
}

bool SameValues(const ShaderCompileJobResult& left, const ShaderCompileJobResult& right) noexcept {
    for (uint32 id = 0; id < ShaderNuggetValueCount; ++id) {
        const auto value = static_cast<ShaderNuggetValue>(id);
        if (left.values.Has(value) != right.values.Has(value)) {
            return false;
        }

        if (!left.values.Has(value)) {
            continue;
        }

        const Array<uint8>& a = left.values.Part(value);
        const Array<uint8>& b = right.values.Part(value);
        if (a.Size() != b.Size() || (!a.IsEmpty() && memcmp(a.Data(), b.Data(), a.Size()) != 0)) {
            return false;
        }
    }

    return true;
}

// 진단의 위치와 문구가 모두 같은가(이어지는 원문 줄은 꼴마다 달라 보지 않는다).
bool SameLocations(const ShaderCompileJobResult& compact, const ShaderCompileJobResult& lines,
                   StringView path) noexcept {
    Array<ShaderDiagnostic> left(TestAllocator());
    Array<ShaderDiagnostic> right(TestAllocator());
    bool same = ParseShaderDiagnostics(compact.diagnostics.View(), left) &&
                ParseShaderDiagnostics(lines.diagnostics.View(), right) &&
                left.Size() == right.Size() && !left.IsEmpty();
    bool found = false;
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index].virtualPath.View() == right[index].virtualPath.View() &&
               left[index].line == right[index].line && left[index].column == right[index].column &&
               left[index].severity == right[index].severity &&
               left[index].message.View() == right[index].message.View();
        found = found || (left[index].virtualPath.View() == path && left[index].line != 0);
    }

    if (!same || !found) {
        fprintf(stderr, "--- compact ---\n%s\n--- lines ---\n%s\n", compact.diagnostics.Data(),
                lines.diagnostics.Data());
    }

    return same && found;
}

TEST(ShaderSourceLayout_DiagnosticsKeepTheirOriginalLocations) {
    ManagerCase test;
    if (!MakeCase(test, "layoutdiag", "ShaderSourceLayout_DiagnosticsKeepTheirOriginalLocations")) {
        return;
    }

    REQUIRE(test.fixture.Write(HeaderPath, "#pragma once\n\n/* a\n b */\n\n\n\n\n\n\n\n\n\n"
                                           "float4 PartColor()\n{\n\treturn   1.0 *  "
                                           "missingInHeader;\n}\n"));
    ShaderFormatSnapshot d3d11(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "D3D11_SM5", d3d11));
    const ShaderFormatSnapshot* const formats[] = {&test.d3d12, &test.vulkan, &d3d11};
    char entries[BrokenSourceCount][64];
    Array<ShaderCompileJob> jobs(TestAllocator());
    for (usize index = 0; index < BrokenSourceCount; ++index) {
        char file[128];
        snprintf(file, sizeof(file), "Project/Shaders/%s.rsf", BrokenSources[index].name);
        snprintf(entries[index], sizeof(entries[index]), "/Project/%s.rsf",
                 BrokenSources[index].name);
        REQUIRE(test.fixture.Write(file, BrokenSources[index].text));
        for (const ShaderFormatSnapshot* format : formats) {
            ShaderCompileJob job;
            job.format = format;
            job.entryPath = entries[index];
            job.entryPoint = "PSMain";
            job.stage = ShaderStagePixel;
            job.materialSource = MaterialBroken;
            job.options = DefaultShaderCompileOptions(format->definition);
            REQUIRE(jobs.TryPushBack(job));
        }
    }

    Array<ShaderCompileJobResult> compact(TestAllocator());
    Array<ShaderCompileJobResult> lines(TestAllocator());
    REQUIRE(CompileWith(test, "Compact", ShaderSourceLayout::Compact, MaxRetainedShaderSourceBytes,
                        jobs.View(), compact));
    REQUIRE(CompileWith(test, "Lines", ShaderSourceLayout::SourceLines,
                        MaxRetainedShaderSourceBytes, jobs.View(), lines));
    REQUIRE(compact.Size() == jobs.Size() && lines.Size() == jobs.Size());
    constexpr usize FormatCount = sizeof(formats) / sizeof(formats[0]);
    for (usize index = 0; index < jobs.Size(); ++index) {
        if (lines[index].status == ShaderCompileStatus::UnsupportedCapability) {
            continue;
        }

        CHECK(compact[index].status == ShaderCompileStatus::CompileError &&
              lines[index].status == ShaderCompileStatus::CompileError);
        // 되돌리지 못한 위치가 없다.
        CHECK(!compact[index].diagnostics.View().Contains(CompactShaderSourcePath,
                                                          StringComparison::CaseSensitive));
        const BrokenSource& source = BrokenSources[index / FormatCount];
        const bool same = SameLocations(compact[index], lines[index], source.path);
        CHECK(same);
        if (!same) {
            fprintf(stderr, "%s, format %zu\n", source.name,
                    static_cast<size_t>(index % FormatCount));
        }
    }
}

TEST(ShaderSourceLayout_CommentEditsKeepTheKeyAndTokensChangeIt) {
    ManagerCase test;
    if (!MakeCase(test, "layoutkey",
                  "ShaderSourceLayout_CommentEditsKeepTheKeyAndTokensChangeIt")) {
        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/Keyed.rsf",
                               "#include \"Layout/Part.rsh\"\nfloat4 PSMain() : SV_Target { return "
                               "PartColor(); }\n"));
    ShaderCompileJob job;
    job.format = &test.d3d12;
    job.entryPath = "/Project/Keyed.rsf";
    job.entryPoint = "PSMain";
    job.stage = ShaderStagePixel;
    job.options = DefaultShaderCompileOptions(test.d3d12.definition);
    ShaderCompileJob symbols = job;
    symbols.options.debugSymbols = true;
    const ShaderCompileJob jobs[] = {job, symbols};

    const char* const headers[] = {
        "#pragma once\nfloat4 PartColor() { return 0.5; }\n",
        "// a longer\n// comment\n\n#pragma once\n\tfloat4  PartColor()  { return 0.5; } // tail\n",
        "#pragma once\nfloat4 PartColor() { return 0.25; }\n"};
    constexpr usize HeaderCount = sizeof(headers) / sizeof(headers[0]);
    Array<ShaderCompileJobResult> results[HeaderCount] = {
        Array<ShaderCompileJobResult>(TestAllocator()),
        Array<ShaderCompileJobResult>(TestAllocator()),
        Array<ShaderCompileJobResult>(TestAllocator())};
    for (usize index = 0; index < HeaderCount; ++index) {
        REQUIRE(test.fixture.Write(HeaderPath, headers[index]));
        REQUIRE(CompileWith(test, "Keyed", ShaderSourceLayout::Compact,
                            MaxRetainedShaderSourceBytes, jobs, results[index]));
        PrintFailures(results[index], results[index].Size());
        REQUIRE(results[index].Size() == 2 &&
                results[index][0].status == ShaderCompileStatus::Success &&
                results[index][1].status == ShaderCompileStatus::Success);
        // 심볼을 켠 job은 원래 줄과 경로가 남은 글을 컴파일한다.
        CHECK(results[index][1].preprocessed.text.View().Contains("\"/Project/Layout/Part.rsh\"",
                                                                  StringComparison::CaseSensitive));
        CHECK(!results[index][0].preprocessed.text.View().Contains(
            "\"/Project/Layout/Part.rsh\"", StringComparison::CaseSensitive));
    }

    // 주석과 공백만 다르면 키와 결과가 같고, 값 하나가 다르면 다르다.
    CHECK(results[0][0].key == results[1][0].key && SameValues(results[0][0], results[1][0]));
    CHECK(!(results[0][0].key == results[2][0].key));
    CHECK(!(results[0][1].key == results[1][1].key));
}

TEST(ShaderSourceLayout_DroppedTextsAndLayoutsGiveTheSameShaders) {
    ManagerCase test;
    if (!MakeCase(test, "layoutretain",
                  "ShaderSourceLayout_DroppedTextsAndLayoutsGiveTheSameShaders")) {
        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    test.Jobs(jobs);
    Array<ShaderCompileJobResult> kept(TestAllocator());
    Array<ShaderCompileJobResult> dropped(TestAllocator());
    Array<ShaderCompileJobResult> lines(TestAllocator());
    REQUIRE(CompileWith(test, "Kept", ShaderSourceLayout::Compact, MaxRetainedShaderSourceBytes,
                        jobs.View(), kept));
    // 상한 1 byte: 모든 글을 버리고, 요청도 묶음 하나씩 맡긴다.
    REQUIRE(CompileWith(test, "Dropped", ShaderSourceLayout::Compact, 1, jobs.View(), dropped));
    REQUIRE(CompileWith(test, "LinesSame", ShaderSourceLayout::SourceLines,
                        MaxRetainedShaderSourceBytes, jobs.View(), lines));
    PrintFailures(dropped, dropped.Size());
    REQUIRE(kept.Size() == jobs.Size() && dropped.Size() == jobs.Size() &&
            lines.Size() == jobs.Size());
    for (usize index = 0; index < jobs.Size(); ++index) {
        CHECK(kept[index].status == ShaderCompileStatus::Success &&
              dropped[index].status == ShaderCompileStatus::Success &&
              lines[index].status == ShaderCompileStatus::Success);
        CHECK(!kept[index].preprocessed.text.IsEmpty() &&
              dropped[index].preprocessed.text.IsEmpty());
        CHECK(dropped[index].sourceBytes == kept[index].preprocessed.text.ByteCount() &&
              dropped[index].sourceHash == kept[index].sourceHash &&
              dropped[index].key == kept[index].key && SameValues(dropped[index], kept[index]));
        // 꼴이 다르면 키는 다르지만 결과의 byte는 같다.
        CHECK(!(lines[index].key == kept[index].key) && SameValues(lines[index], kept[index]));
    }
}

} // namespace shader_source_layout_compile_tests_file
