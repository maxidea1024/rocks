#include "TexturePreviewTestBench.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RendererSettings.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <TestSupport/Test.h>

// 셸 장면 렌더가 새 셰이더를 렌더 lane에 알리는 시험이다(Docs/Design/RocksStrata 37.16절 STD391).
namespace rocks::editor {

namespace shell_scene_shader_tests_file {

constexpr StringView ShaderTestFormat = "D3D12_SM6";

// 시험이 순번을 올리는 공급자다. 라이브러리는 만들지 않는다.
class RevisionProvider final : public render::ShaderProvider {
public:
    Result<void> RequestLibrary(const render::ShaderProvisionRequest& request,
                                render::ShaderSet& set) noexcept override {
        (void)request;
        (void)set;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    uint64 LibraryRevision(StringView formatId,
                           shader::ShaderLibraryKind library) const noexcept override {
        if (formatId != ShaderTestFormat) {
            return 0;
        }

        return library == shader::ShaderLibraryKind::Engine ? engine : project;
    }

    uint64 engine = 1;
    uint64 project = 1;
};

} // namespace shell_scene_shader_tests_file

using namespace shell_scene_shader_tests_file;

// 그릴 World가 없어도 새 라이브러리마다 프레임이 하나 나간다. 렌더 lane은 그 프레임에서 채택한다.
TEST(ShellSceneRenderingSendsNewShaders) {
    // 프레임을 보낼 때 렌더러 설정 CVar를 읽는다(제품에서는 셸 스레드에 늘 묶여 있다).
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    REQUIRE(render::RegisterRendererSettings(settings.Context()));
    REQUIRE(settings.Context().Sync() && settings.Context().CompleteStartup());
    SystemAllocator allocator;
    render::EngineShaderHost host(allocator);
    RevisionProvider provider;
    texture_preview_test::TexturePreviewTestBench bench;
    REQUIRE(bench.Start());
    ShellSceneRendering& scenes = *bench.scenes;

    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 0);

    REQUIRE(host.AttachProvider(provider));
    bench.connection->AttachShaderHost(&host);
    // lane이 아직 집합을 열지 않았으면 채택할 것도 없다.
    CHECK(bench.connection->ShaderLibraryRevision() == 0);
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 0);

    REQUIRE(host.ProjectBundles().Publish(render::ProjectBundleSource::Provider, ShaderTestFormat,
                                          Span<const uint64>()));
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 1);
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 1);

    ++provider.project;
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 2);
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 2);

    ++provider.engine;
    scenes.Frame();
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 3);

    bench.connection->AttachShaderHost(nullptr);
    host.DetachProvider(provider);
}

} // namespace rocks::editor
