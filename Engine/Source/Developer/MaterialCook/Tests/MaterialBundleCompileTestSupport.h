#pragma once

#include "MaterialCookProcessorTestSupport.h"

// 쿠킹한 머티리얼 하나의 셰이더 묶음을 실제 형식으로 컴파일하는 시험 도우미다
// (MaterialCookProcessorTests.cpp의 텍스처 예산 시험에서 옮겼다).
namespace rocks::material_cook_test {

// table에 있는 asset의 묶음을 RendererShaders 타입으로 Project 라이브러리에 컴파일한다. 실패한
// job은 report에 있다. scene은 UseFormat(snapshot의 형식)으로 쿠킹한 것이고 workRoot는 이 호출만
// 쓰는 폴더다. 오류: 컴파일 전 준비가 실패하면 InvalidArgument(report.failures는 빈다), 실패한
// job이 있으면 CompileShaderLibrary의 오류다. traits를 주면 그 묶음의 머티리얼 특성 byte로 채운다.
inline Result<void> CompileMaterialBundles(ProcessorScene& scene, MaterialShaderBundleTable& table,
                                           AssetId asset, TypeId type,
                                           const shader::ShaderFormatSnapshot& snapshot,
                                           StringView worker, StringView workRoot,
                                           shader::ShaderLibraryCookReport& report,
                                           Array<uint8>* traits = nullptr) noexcept {
    const auto failed = []() noexcept { return Result<void>::Failure(ErrorCode::InvalidArgument); };
    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset;
    entry.type = type;
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    Allocator& allocator = manager_test::TestAllocator();
    shader::ShaderTypeRegistry registry(allocator);
    if (!registry.Register(render::RendererShaderTypes()) ||
        !registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()) ||
        !registry.Freeze()) {
        return failed();
    }

    MaterialShaderBundles source;
    if (!source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats))) {
        return failed();
    }

    KeepBundleSink sink(scene.env.allocator);
    const Result<void> collected = source.Collect(request, registry, sink);
    source.Unbind();
    if (!collected || sink.bundles.Size() != 1) {
        return failed();
    }

    if (traits != nullptr) {
        traits->Clear();
        for (const uint8 byte : sink.bundles[0].traits) {
            if (!traits->TryPushBack(byte)) {
                return failed();
            }
        }
    }

    char engine[manager_test::ManagerPathBytes];
    shader::ShaderSourceTree tree(allocator);
    manager_test::KeyEnv keys;
    if (!shader_source_test::RepositoryShaderDirectory(engine, sizeof(engine)) ||
        !tree.Mount("/Engine", StringView(engine)) || !keys.registered) {
        return failed();
    }

    shader::ShaderCompileManagerConfig config;
    config.allocator = &allocator;
    config.tree = &tree;
    config.reflection = keys.Reflection();
    config.workerExecutable = worker;
    config.workRoot = workRoot;
    shader::ShaderCompileManager manager(config);
    if (!manager.Start()) {
        return failed();
    }

    const shader::ShaderFormatSnapshot* const formats[] = {&snapshot};
    shader::ShaderLibraryCookDesc desc;
    desc.allocator = &allocator;
    desc.registry = &registry;
    desc.formats = Span<const shader::ShaderFormatSnapshot* const>(formats);
    desc.library = shader::ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.materialBundles = sink.bundles.View();
    Array<uint8> library(allocator);
    return shader::CompileShaderLibrary(desc, report, library);
}

// 실패 가운데 이 컴퓨터가 만들지 못하는 형식이 있는가다(시험은 건너뛴다).
inline bool HasUnsupportedFormat(const shader::ShaderLibraryCookReport& report) noexcept {
    for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
        if (failure.status == shader::ShaderCompileStatus::UnsupportedCapability) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::material_cook_test
