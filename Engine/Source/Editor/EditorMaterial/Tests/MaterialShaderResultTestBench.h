#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCompiler/ShaderDiagnostics.h>
#include <ShaderCore/ShaderLibrary.h>

namespace rocks::material_shader_result_test {

inline constexpr StringView ResultFormat = "D3D12_SM6";
// 컴파일한 묶음의 셰이더 수다.
inline constexpr uint32 ResultShaders = 12;

// text에서 part가 처음 나오는 줄이다(1부터, 없으면 0).
inline uint32 LineOf(StringView text, StringView part) noexcept {
    uint32 line = 1;
    for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return line;
        }

        line += text.Data()[at] == '\n' ? 1u : 0u;
    }

    return 0;
}

// 셰이더 공급자를 대신해 묶음 표에 컴파일 결과를 올린다.
//
// 사용 예:
//   ShaderResultBench shaders;
//   REQUIRE(shaders.Compile(source, "return Missing;"));   // 그 줄에서 실패한다
//   REQUIRE(shaders.Compile(source, {}));                  // 성공한다
struct ShaderResultBench {
    // source 묶음 하나를 다시 만든 결과를 올린다. brokenLine이 든 줄의 오류를 정점 입력마다
    // 되풀이하듯 두 번 넣는다. 비면 성공이다.
    bool Compile(StringView source, StringView brokenLine) noexcept {
        if (brokenLine.IsEmpty()) {
            return Compile(source, shader::ShaderBundleDropReason::JobFailed, StringView(), false);
        }

        const uint32 line = LineOf(source, brokenLine);
        StringBuilder<> text(allocator);
        const bool written =
            line != 0 &&
            text.TryAppendFormat("/Engine/Generated/Material.rsh:{}:8: error: broken\n"
                                 "/Engine/Generated/Material.rsh:{}:9: error: broken\n",
                                 line, line)
                .IsOk();
        return written &&
               Compile(source, shader::ShaderBundleDropReason::JobFailed, text.View(), true);
    }

    bool Compile(StringView source, shader::ShaderBundleDropReason reason, StringView diagnostics,
                 bool failed) noexcept {
        return PublishBundle(source) && PublishResult(reason, diagnostics, failed);
    }

    // 묶음만 올린다(아직 컴파일하지 않았다).
    bool PublishBundle(StringView source) noexcept {
        auto made =
            SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
        shader::MaterialShaderBundle bundle;
        bundle.formatId = ResultFormat;
        // 원문이 바뀌면 묶음 id도 바뀐다.
        bundle.shaderSetId.bytes[0] = ++sets;
        bundle.materialSource = source;
        set = bundle.shaderSetId;
        return made && made.Value()->Add(bundle) && table.Publish(made.Value());
    }

    bool PublishResult(shader::ShaderBundleDropReason reason, StringView diagnostics,
                       bool failed) noexcept {
        auto made = SharedPtr<shader::DevelopmentMaterialResults>::TryMake(allocator, allocator);
        Array<shader::ShaderDiagnostic> parsed(allocator);
        if (!made || !shader::ParseShaderDiagnostics(diagnostics, parsed)) {
            return false;
        }

        if (failed && !made.Value()->AddFailure(ResultFormat, shader::MaterialShaderBundleId(set),
                                                reason, Move(parsed))) {
            return false;
        }

        if (!failed) {
            Array<shader::ShaderBundleShaderCount> counts(allocator);
            if (!counts.TryPushBack(
                    {.bundleId = shader::MaterialShaderBundleId(set), .shaders = ResultShaders}) ||
                !made.Value()->AddCompiled(ResultFormat, Move(counts))) {
                return false;
            }
        }

        return table.PublishResults(made.Value(), table.Generation()).IsOk();
    }

    SystemAllocator allocator;
    shader::DevelopmentMaterialBundleTable table;
    ContentHash set{};
    uint8 sets = 0;
};

} // namespace rocks::material_shader_result_test
