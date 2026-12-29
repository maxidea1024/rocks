#include "UiRenderTestBench.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiRender/LaneUiRenderer.h>

// UI 머티리얼이 쓰는 Project 셰이더 집합을 실행 중에 바꾸는 시험이다(Docs/Design/UiToolkit 41.11절
// — 에디터는 편집하는 동안 묶음을 다시 만든다): 묶음이 없어 기다리던 머티리얼이 새 집합에서
// 그려지고, 코드가 그대로인 파이프라인은 남고, 바뀐 것만 다시 만들며, lease는 지금 집합에만 있다.
namespace rocks::ui {

namespace {

constexpr StringView ProjectFormatId = "D3D12_SM6";
constexpr uint8 ProjectShaderSetByte = 0x5A;

// 상수도 텍스처도 없는 UI 머티리얼이다.
struct ProjectMaterial {
    explicit ProjectMaterial(Allocator& allocator) noexcept
        : artifacts(allocator), formats(allocator) {
        material::MaterialShaderTraits traits(allocator);
        traits.domain = MaterialDomain::UserInterface;
        traits.minimumTier = material::MaterialCapabilityTier::Mobile;
        traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
        ready = artifacts.TryEmplaceBack(allocator).IsOk() &&
                material::WriteMaterialShaderTraits(traits, artifacts.Last().traits).IsOk() &&
                formats.TryEmplaceBack(allocator).IsOk() &&
                formats.Last().formatId.TryAppend(ProjectFormatId).IsOk();
        if (ready) {
            artifacts.Last().shaderSetId.bytes[0] = ProjectShaderSetByte;
        }
    }

    uint64 Bundle() const noexcept {
        return shader::MaterialShaderBundleId(artifacts[0].shaderSetId);
    }

    UiMaterialDesc Desc() const noexcept {
        UiMaterialDesc desc;
        desc.artifacts = artifacts.View();
        desc.formatArtifacts = formats.View();
        return desc;
    }

    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formats;
    bool ready = false;
};

// material의 묶음(material이 null이면 빈 집합)을 담은 Project 셰이더 집합이다. codeSalt가 다르면
// 셰이더 코드가 다르다.
struct ProjectShaders {
    ProjectShaders(Allocator& allocator, graphics::Device& device,
                   const shader::ShaderTypeRegistry& registry, const ProjectMaterial* material,
                   uint32 codeSalt) noexcept
        : set(Desc(allocator, device, registry)) {
        Array<uint8> library(allocator);
        ready = Build(allocator, registry, material, codeSalt, library) &&
                set.OpenCooked(Move(library)).IsOk();
    }

    static render::ShaderSetDesc Desc(Allocator& allocator, graphics::Device& device,
                                      const shader::ShaderTypeRegistry& registry) noexcept {
        render::ShaderSetDesc desc =
            render::testing::RegistryShaderSet::Desc(allocator, device, registry);
        desc.library = shader::ShaderLibraryKind::Project;
        return desc;
    }

    static bool Build(Allocator& allocator, const shader::ShaderTypeRegistry& registry,
                      const ProjectMaterial* material, uint32 codeSalt,
                      Array<uint8>& out) noexcept {
        shader::ShaderLibraryBuildDesc build;
        build.kind = shader::ShaderLibraryKind::Project;
        if (!shader::SetShaderFormatFactsId(build.facts, ProjectFormatId)) {
            return false;
        }

        build.facts.backend = shader::ShaderBackend::D3D12;
        Array<shader::ShaderLibraryCombination> combinations(allocator);
        if (material != nullptr &&
            !shader::EnumerateMaterialShaderCombinations(registry.Types(), {}, build.facts,
                                                         material->artifacts[0].traits.View(),
                                                         material->Bundle(), false, combinations)) {
            return false;
        }

        Array<Array<uint8>> layouts(allocator);
        Array<uint32> codes(allocator);
        Array<shader::ShaderLibraryBuildEntry> entries(allocator);
        Array<shader::ShaderLibraryValue> values(allocator);
        if (!layouts.TryReserve(combinations.Size()) || !codes.TryReserve(combinations.Size()) ||
            !entries.TryReserve(combinations.Size()) ||
            !values.TryReserve(combinations.Size() * 2)) {
            return false;
        }

        for (const shader::ShaderLibraryCombination& combination : combinations) {
            shader::ShaderBindingLayout binding(allocator);
            binding.stage = combination.type->stage;
            if (!layouts.TryPushBack(Array<uint8>(allocator)) ||
                !shader::EncodeShaderBindingLayout(binding, layouts.Last()) ||
                !codes.TryPushBack(static_cast<uint32>(combination.type->nameHash) ^
                                   (combination.permutationId * 0x9E37'79B9u) ^ codeSalt)) {
                return false;
            }

            const usize first = values.Size();
            (void)values.TryPushBack(shader::ShaderLibraryValue{
                shader::ShaderLibraryValueCode,
                Span<const uint8>(reinterpret_cast<const uint8*>(&codes.Last()), sizeof(uint32))});
            (void)values.TryPushBack(shader::ShaderLibraryValue{
                shader::ShaderLibraryValueBindingLayout, layouts.Last().View()});
            shader::ShaderLibraryBuildEntry entry;
            entry.key = shader::ShaderLibraryCombinationKey(combination);
            entry.typeName = combination.type->name;
            entry.stage = combination.type->stage;
            entry.layoutSignature =
                shader::ShaderParameterLayoutSignature(combination.type->parameterLayouts);
            entry.values = Span<const shader::ShaderLibraryValue>(values.Data() + first, 2);
            (void)entries.TryPushBack(entry);
        }

        build.typeSetHash = registry.TypeSetDigest();
        build.entries = entries.View();
        return shader::BuildShaderLibrary(build, allocator, out).IsOk();
    }

    render::ShaderSet set;
    bool ready = false;
};

// 32x16 대상에 material을 쓰는 상자 하나를 그린다.
bool DrawMaterialBox(testing::LaneBench& bench, LaneUiRenderer& renderer, UiTextureId target,
                     UiMaterialId material) noexcept {
    PaintList list(bench.allocator);
    PaintBox box{Geometry::Root({16, 8}, {}), {1, 1, 1, 1}, 0};
    box.material = material;
    DrawBatch batch(bench.allocator);
    UiDrawBuffer buffer(bench.allocator);
    return list.TryAddBox(box).IsOk() && batch.Build(list).IsOk() &&
           buffer.AddOffscreen(target, 32, 16, {0, 0, 0, 1}, batch).IsOk() &&
           renderer.DrawWindows(buffer).IsOk() && bench.Settle();
}

} // namespace

TEST(UiRender_LaneRendererFollowsProjectShaders) {
    constexpr uint32 OtherCode = 0x1234u;
    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready);
    const ProjectMaterial source(bench.allocator);
    REQUIRE(source.ready);
    ProjectShaders empty(bench.allocator, bench.device, types.registry, nullptr, 0);
    ProjectShaders first(bench.allocator, bench.device, types.registry, &source, 0);
    ProjectShaders same(bench.allocator, bench.device, types.registry, &source, 0);
    ProjectShaders other(bench.allocator, bench.device, types.registry, &source, OtherCode);
    REQUIRE(empty.ready && first.ready && same.ready && other.ready);
    REQUIRE(bench.Start());
    CHECK(bench.laneRenderer.ReplaceProjectShaders(bench.device, &first.set).Error() ==
          ErrorCode::NotReady);
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::SurfaceFormat, &empty.set));
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        auto material = renderer.CreateMaterial(source.Desc());
        REQUIRE(target && material);
        const auto draw = [&]() noexcept {
            return DrawMaterialBox(bench, renderer, target.Value(), material.Value());
        };
        const auto verdict = [&]() noexcept {
            const UiMaterialRow* row = bench.laneRenderer.Materials().Find(material.Value());
            return row != nullptr ? row->verdict : UiMaterialVerdict::Skip;
        };

        // 묶음이 없는 집합이면 그리지 않는다.
        REQUIRE(draw());
        CHECK(verdict() != UiMaterialVerdict::Draw);
        CHECK(bench.laneRenderer.MaterialDiagnostics().pipelines == 0);

        // 묶음이 든 집합으로 바꾸면 다음 프레임부터 그린다.
        REQUIRE(bench.laneRenderer.ReplaceProjectShaders(bench.device, &first.set));
        CHECK(empty.set.LeaseCount() == 0 && first.set.LeaseCount() == 1);
        REQUIRE(draw());
        CHECK(verdict() == UiMaterialVerdict::Draw);
        CHECK(bench.laneRenderer.MaterialDiagnostics().pipelines == 1);
        CHECK(bench.laneRenderer.MaterialDiagnostics().failedPipelines == 0);
        const uint64 created = bench.device.PipelineCreateCalls();
        const uint64 live = bench.device.LivePipelines();

        // 코드가 같으면 파이프라인을 다시 만들지 않는다. 같은 집합을 다시 주면 아무 일도 없다.
        REQUIRE(bench.laneRenderer.ReplaceProjectShaders(bench.device, &same.set));
        REQUIRE(bench.laneRenderer.ReplaceProjectShaders(bench.device, &same.set));
        CHECK(first.set.LeaseCount() == 0 && same.set.LeaseCount() == 1);
        REQUIRE(draw());
        CHECK(verdict() == UiMaterialVerdict::Draw);
        CHECK(bench.device.PipelineCreateCalls() == created);

        // 코드가 바뀌면 옛 파이프라인을 놓고 새로 만든다.
        REQUIRE(bench.laneRenderer.ReplaceProjectShaders(bench.device, &other.set));
        CHECK(bench.laneRenderer.MaterialDiagnostics().pipelines == 0);
        REQUIRE(draw());
        CHECK(bench.device.PipelineCreateCalls() == created + 1);
        CHECK(bench.device.LivePipelines() == live);

        // 열지 않은 집합은 거부하고 앞 집합으로 계속 그린다.
        render::ShaderSet closed(render::testing::RegistryShaderSet::Desc(
            bench.allocator, bench.device, types.registry));
        CHECK(bench.laneRenderer.ReplaceProjectShaders(bench.device, &closed).Error() ==
              ErrorCode::NotReady);
        CHECK(other.set.LeaseCount() == 1);
        REQUIRE(draw());
        CHECK(verdict() == UiMaterialVerdict::Draw);

        // 집합을 없애면 그리지 않는다.
        REQUIRE(bench.laneRenderer.ReplaceProjectShaders(bench.device, nullptr));
        CHECK(other.set.LeaseCount() == 0);
        CHECK(!bench.laneRenderer.MaterialDiagnostics().projectSet);
        REQUIRE(draw());
        CHECK(verdict() != UiMaterialVerdict::Draw);
        CHECK(bench.device.ValidationErrorCount() == 0);

        renderer.ReleaseMaterial(material.Value());
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    REQUIRE(bench.lane.Shutdown());
}

// 머티리얼 값 읽기(41.11절 12항): 기다리지 않고 요청과 받기로 나뉜다. 그 머티리얼로 그리지 못하면
// 다른 색을 주지 않고 실패한다.
TEST(UiRender_LaneRendererReadsMaterialValues) {
    // 0x3C3C는 1 + 60/1024다.
    constexpr uint8 HalfByte = 0x3C;
    constexpr float HalfValue = 1.05859375f;
    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    const ProjectMaterial source(bench.allocator);
    REQUIRE(shaders.ready && source.ready);
    ProjectShaders empty(bench.allocator, bench.device, types.registry, nullptr, 0);
    ProjectShaders cooked(bench.allocator, bench.device, types.registry, &source, 0);
    REQUIRE(empty.ready && cooked.ready);
    REQUIRE(bench.Start());
    bench.device.SetReadbackFill(HalfByte);
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::SurfaceFormat, &empty.set));
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto material = renderer.CreateMaterial(source.Desc());
        REQUIRE(material);
        Array<LinearColor> values(bench.allocator);
        CHECK(renderer.RequestMaterialValues(NoUiMaterial, 2, 1).Error() == ErrorCode::NotFound);
        CHECK(renderer.RequestMaterialValues(material.Value(), 0, 1).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(renderer
                  .RequestMaterialValues(material.Value(), UiRenderer::MaxMaterialValueSize + 1, 1)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(renderer.TakeMaterialValues(1, values).Error() == ErrorCode::NotFound);

        // 셰이더가 없으면 그리지 못했다고 하고 요청을 끝낸다.
        auto unready = renderer.RequestMaterialValues(material.Value(), 2, 1);
        REQUIRE(unready);
        REQUIRE(bench.Settle());
        CHECK(renderer.TakeMaterialValues(unready.Value(), values).Error() ==
              ErrorCode::DependencyFailed);
        CHECK(renderer.TakeMaterialValues(unready.Value(), values).Error() == ErrorCode::NotFound);
        CHECK(bench.laneRenderer.Statistics().materialReads == 0);

        // GPU가 끝나기 전에는 NotReady이고 기다리지 않는다.
        REQUIRE(bench.laneRenderer.ReplaceProjectShaders(bench.device, &cooked.set));
        bench.device.HoldCompletions(true);
        auto request = renderer.RequestMaterialValues(material.Value(), 2, 1);
        REQUIRE(request);
        REQUIRE(bench.Settle());
        CHECK(bench.laneRenderer.MaterialDiagnostics().pipelines == 1);
        CHECK(renderer.TakeMaterialValues(request.Value(), values).Error() == ErrorCode::NotReady);
        bench.device.CompleteAll();
        bench.device.HoldCompletions(false);
        REQUIRE(bench.Settle());
        REQUIRE(renderer.TakeMaterialValues(request.Value(), values));
        REQUIRE(values.Size() == 2);
        CHECK((values[1] == LinearColor{HalfValue, HalfValue, HalfValue, HalfValue}));
        CHECK(renderer.TakeMaterialValues(request.Value(), values).Error() == ErrorCode::NotFound);
        CHECK(bench.laneRenderer.Statistics().materialReads == 1);

        // 창에 그리는 파이프라인은 대상 형식이 달라 따로 하나다. 다시 읽을 때는 앞의 것을 쓴다.
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        REQUIRE(target);
        REQUIRE(DrawMaterialBox(bench, renderer, target.Value(), material.Value()));
        CHECK(bench.laneRenderer.MaterialDiagnostics().pipelines == 2);
        auto repeated = renderer.RequestMaterialValues(material.Value(), 2, 1);
        REQUIRE(repeated);
        REQUIRE(bench.Settle());
        CHECK(renderer.TakeMaterialValues(repeated.Value(), values));
        CHECK(bench.laneRenderer.MaterialDiagnostics().pipelines == 2);
        renderer.ReleaseTexture(target.Value());

        // GPU에서 읽지 못한 요청은 기다리지 않고 실패로 끝난다.
        bench.device.SetReadbackWaitError(ErrorCode::OutOfMemory);
        auto failed = renderer.RequestMaterialValues(material.Value(), 4, 4);
        REQUIRE(failed);
        REQUIRE(bench.Settle());
        bench.device.SetReadbackWaitError(ErrorCode::None);
        CHECK(renderer.TakeMaterialValues(failed.Value(), values).Error() ==
              ErrorCode::DependencyFailed);
        CHECK(renderer.TakeMaterialValues(failed.Value(), values).Error() == ErrorCode::NotFound);

        // 거둔 요청은 모르는 번호가 되고, 결과는 다음 호출이 버린다.
        auto cancelled = renderer.RequestMaterialValues(material.Value(), 2, 1);
        REQUIRE(cancelled);
        renderer.CancelMaterialValues(cancelled.Value());
        renderer.CancelMaterialValues(cancelled.Value());
        CHECK(renderer.TakeMaterialValues(cancelled.Value(), values).Error() ==
              ErrorCode::NotFound);
        REQUIRE(bench.Settle());
        auto after = renderer.RequestMaterialValues(material.Value(), 2, 1);
        REQUIRE(after);
        REQUIRE(bench.Settle());
        CHECK(renderer.TakeMaterialValues(after.Value(), values));

        // 해제한 머티리얼의 요청은 받지 않는다. 남은 요청은 소멸자가 거둔다.
        auto pending = renderer.RequestMaterialValues(material.Value(), 2, 1);
        REQUIRE(pending);
        renderer.ReleaseMaterial(material.Value());
        CHECK(renderer.RequestMaterialValues(material.Value(), 2, 1).Error() ==
              ErrorCode::NotFound);
        CHECK(bench.device.ValidationErrorCount() == 0);
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    REQUIRE(bench.lane.Shutdown());
}

} // namespace rocks::ui
