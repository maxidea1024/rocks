#include "MaterialCookProcessorTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>
#include <AssetCooker/CookArtifacts.h>
#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookProject.h>
#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRootLock.h>
#include <AssetRuntime/CookedManifest.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCook/MaterialFunctionCookProcessor.h>
#include <TestSupport/Test.h>

// 함수만 저장한 뒤의 전체 쿠킹이다(Docs/Design/MaterialSystem 12.8절 "참조 표를 다시 만드는 쿠킹"):
// 머티리얼 → 바깥 함수 → 안쪽 함수 → 텍스처. 저장된 머티리얼의 참조 표는 그 텍스처를 모르지만,
// 쿠킹은 텍스처를 대상에 넣고 쿠킹한 머티리얼이 그것을 Hard로 가리킨다.

#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
using namespace rocks::material_cook_test;

namespace {

constexpr uint64 FlowMaterialId = 0xa80;
constexpr uint64 OuterFunctionId = 0xa81;
constexpr uint64 InnerFunctionId = 0xa82;
constexpr uint64 FirstTextureId = 0xa83;
constexpr uint64 SecondTextureId = 0xa84;
constexpr Guid OuterCallNodeId{0x14, 1};
constexpr Guid OuterOutputNodeId{0x14, 2};
constexpr Guid InnerSampleNodeId{0x14, 3};
constexpr Guid InnerOutputNodeId{0x14, 4};
constexpr Guid OuterOutputId{0x68, 0x11};
constexpr Guid InnerOutputId{0x68, 0x12};

ContentHash HashOf(uint8 mark) noexcept {
    return ContentHasher::Hash(Span<const uint8>(&mark, 1));
}

// 아무것도 만들지 않는 셰이더 라이브러리 단계다(그래픽 backend가 있는 프로필은 단계가 있어야
// 게시한다).
class FunctionCookShaderStage final : public CookArtifactStage {
public:
    CookArtifactKind Kind() const noexcept override {
        return CookArtifactKind::ShaderLibrary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xFC00, 1}, Guid{0xFC00, 2}};
    }

    Result<void> Run(const CookArtifactRequest&, CookArtifactSink&) noexcept override {
        return Result<void>::Success();
    }
};

struct FunctionCookProject {
    FunctionCookProject(ProcessorScene& processorScene, const char* tag) noexcept
        : scene(processorScene), allocator(scene.env.allocator), root(tag),
          project(allocator, root.Root()), hooks(allocator, scene.env.types), tokens(allocator),
          set(allocator, editor_set_test::SaveConfig(scene.env, project, hooks)) {
        // 쿠킹 보고서를 쓰려면 AssetCooker의 타입이 있어야 한다.
        ready = root.made && project.ready &&
                generated::AssetCooker::RegisterModuleTypes(scene.env.modules).IsOk() &&
                stages.Register(shaders).IsOk() && project.files.Ready() && project.Rebuild() &&
                RegisterMaterialAssetHooks(hooks, tokens).IsOk() && set.Initialize().IsOk() &&
                lock.Acquire(project.layout, 0).IsOk() && MakeAssets();
    }

    ~FunctionCookProject() {
        scene.editing = nullptr;
    }

    template <typename T>
    bool Create(StringView path, uint64 id) noexcept {
        auto parsed = ParseLogicalPath(allocator, path);
        return parsed &&
               set.Create(parsed.Value(), GeneratedType<T>::Id(), asset_test::FixedId(id)).IsOk();
    }

    bool Save(uint64 id) noexcept {
        return set.Save(asset_test::FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    // 머티리얼의 참조 표는 채우지 않는다(함수가 나중에 바뀐 것과 같은 저장 상태다).
    bool MakeAssets() noexcept {
        scene.editing = &set.Registry();
        if (!Create<Texture2D>("/Game/Parts/First", FirstTextureId) ||
            !Create<Texture2D>("/Game/Parts/Second", SecondTextureId) ||
            !Create<MaterialFunction>("/Game/Parts/Inner", InnerFunctionId) ||
            !Create<MaterialFunction>("/Game/Parts/Outer", OuterFunctionId) ||
            !Create<Material>("/Game/Materials/Flow", FlowMaterialId) ||
            !WriteInner(FirstTextureId) || !WriteOuter() || !WriteMaterial()) {
            return false;
        }

        for (const uint64 id :
             {FirstTextureId, SecondTextureId, InnerFunctionId, OuterFunctionId, FlowMaterialId}) {
            if (!Save(id)) {
                return false;
            }
        }

        return true;
    }

    // 빈 함수 그래프를 연다.
    bool StartFunction(MaterialFunction& value) noexcept {
        NamePool& names = *set.Registry().Names();
        value.graph.graphs.Clear();
        value.graph.domain = names.TryIntern("MaterialFunction").Value();
        value.graph.mainGraph = FunctionGraphId;
        nodegraph::Graph main(set.Registry().ObjectAllocator());
        main.id = FunctionGraphId;
        return value.graph.graphs.TryPushBack(Move(main)).IsOk();
    }

    bool AddOutput(MaterialFunction& value, Guid node, Guid id) noexcept {
        material::FunctionOutputProperties output(set.Registry().ObjectAllocator());
        output.outputName = set.Registry().Names()->TryIntern("Result").Value();
        output.id = id;
        return scene.AddNode(value.graph, node, "Material.FunctionOutput", &output);
    }

    bool AddCall(nodegraph::GraphDocument& graph, Guid node, uint64 function, Guid id) noexcept {
        material::FunctionCallProperties call(set.Registry().ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(function);
        material::FunctionCallOutput output;
        output.id = id;
        output.outputName = set.Registry().Names()->TryIntern("Result").Value();
        return call.outputs.TryPushBack(output).IsOk() &&
               scene.AddNode(graph, node, "Material.FunctionCall", &call);
    }

    // 안쪽 함수: texture 표본의 R → 출력.
    bool WriteInner(uint64 texture) noexcept {
        const ObjectHandle function = editor_set_test::RepresentativeOf(set, InnerFunctionId);
        return !function.IsNull() &&
               asset_test::WithBorrow<MaterialFunction>(
                   set.Registry(), function,
                   [&](MaterialFunction& value) noexcept {
                       material::TextureSampleProperties sample(set.Registry().ObjectAllocator());
                       sample.texture.assetId = asset_test::FixedId(texture);
                       return StartFunction(value) &&
                              scene.AddNode(value.graph, InnerSampleNodeId,
                                            "Material.TextureSample", &sample) &&
                              AddOutput(value, InnerOutputNodeId, InnerOutputId) &&
                              scene.Connect(value.graph, InnerSampleNodeId, "R", InnerOutputNodeId,
                                            "A");
                   }) &&
               set.MarkDirty(asset_test::FixedId(InnerFunctionId)).IsOk();
    }

    // 바깥 함수: 안쪽 함수 호출 → 출력.
    bool WriteOuter() noexcept {
        const ObjectHandle function = editor_set_test::RepresentativeOf(set, OuterFunctionId);
        auto pin = material::MaterialGuidPinKey(*set.Registry().Names(), "P_", InnerOutputId);
        return !function.IsNull() && pin &&
               asset_test::WithBorrow<MaterialFunction>(
                   set.Registry(), function, [&](MaterialFunction& value) noexcept {
                       if (!StartFunction(value) ||
                           !AddCall(value.graph, OuterCallNodeId, InnerFunctionId, InnerOutputId) ||
                           !AddOutput(value, OuterOutputNodeId, OuterOutputId) ||
                           !scene.Connect(value.graph, OuterCallNodeId, "Result", OuterOutputNodeId,
                                          "A")) {
                           return false;
                       }

                       // 호출 출력 핀의 이름은 출력 id로 만든다.
                       value.graph.graphs[0].edges[0].fromPin = pin.Value();
                       return true;
                   });
    }

    // 머티리얼: 바깥 함수 호출 → PixelDepthOffset(첫 간선을 바꾼다).
    bool WriteMaterial() noexcept {
        const ObjectHandle material = editor_set_test::RepresentativeOf(set, FlowMaterialId);
        auto pin = material::MaterialGuidPinKey(*set.Registry().Names(), "P_", OuterOutputId);
        return !material.IsNull() && pin && scene.BuildGraph(material, false) &&
               asset_test::WithBorrow<Material>(
                   set.Registry(), material, [&](Material& value) noexcept {
                       if (!AddCall(value.graph, CallNodeId, OuterFunctionId, OuterOutputId)) {
                           return false;
                       }

                       nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
                       edge.fromNode = CallNodeId;
                       edge.fromPin = pin.Value();
                       return true;
                   });
    }

    // /Game/Materials/만 뿌리로 쿠킹하고 매니페스트를 읽는다.
    Result<CookedManifest> Cook(CookProjectResult& result) noexcept {
        CookRootLock cookLock;
        if (auto acquired = cookLock.Acquire(allocator, project.layout.SavedDirectory(),
                                             CookRootKind::Game, scene.profile.id.View(), 0);
            !acquired) {
            return Result<CookedManifest>::Failure(acquired.Error());
        }

        MaterialCookProcessor materials(
            allocator, Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
        MaterialFunctionCookProcessor functions(materials);
        DefaultCookProcessor fallback;
        CookProcessorTable processors(allocator, scene.env.types, fallback);
        if (auto registered = RegisterMaterialCookProcessor(&materials, processors); !registered) {
            return Result<CookedManifest>::Failure(registered.Error());
        }

        if (auto registered = RegisterMaterialFunctionCookProcessor(&functions, processors);
            !registered) {
            return Result<CookedManifest>::Failure(registered.Error());
        }

        CookSettings settings(allocator);
        String directory(allocator);
        if (!directory.TryAssign("/Game/Materials/") ||
            !settings.alwaysCook.TryPushBack(Move(directory))) {
            return Result<CookedManifest>::Failure(ErrorCode::OutOfMemory);
        }

        EngineContentSettings engineContent(allocator);
        CookProjectRequest request;
        request.files = &project.files;
        request.layout = &project.layout;
        request.lock = &lock;
        request.cookLock = &cookLock;
        request.index = &project.index;
        request.packages = &set;
        request.types = &scene.env.types;
        request.processors = &processors;
        request.profile = &scene.profile;
        request.profileSettings = HashOf('P');
        request.settings = &settings;
        request.cookSettings = HashOf('S');
        request.engineContent = &engineContent;
        request.stages = &stages;
        request.engineContentSettings = HashOf('C');
        request.cookedBy = asset_test::TestEngineVersion;
        if (auto cooked = CookProject(allocator, request, result); !cooked) {
            return Result<CookedManifest>::Failure(cooked.Error());
        }

        // 메모리 파일 시스템은 Content 밖의 파일을 절대 경로로 찾는다.
        StringBuilder<256> path(allocator);
        if (!AppendCookedRoot(path, project.layout.SavedDirectory(), CookRootKind::Game,
                              scene.profile.id.View()) ||
            !path.TryAppend("/") || !path.TryAppend(CookedManifestFileName)) {
            return Result<CookedManifest>::Failure(ErrorCode::OutOfMemory);
        }

        return ReadCookedManifest(allocator, project.files.Bytes(path.View()));
    }

    ProcessorScene& scene;
    Allocator& allocator;
    asset_database_test::TempProject root;
    editor_set_test::Project project;
    AssetTypeHookTable hooks;
    // hook 등록 표다(hooks보다 먼저 사라져야 한다).
    Array<AssetTypeHookRegistration> tokens;
    EditorPackageSet set;
    AssetDatabaseLock lock;
    FunctionCookShaderStage shaders;
    CookArtifactStageTable stages;
    bool ready = false;
};

const CookedManifestEntry* EntryOf(const CookedManifest& manifest, uint64 id) noexcept {
    for (const CookedManifestEntry& entry : manifest.entries) {
        if (entry.asset == asset_test::FixedId(id)) {
            return &entry;
        }
    }

    return nullptr;
}

bool DependsHard(const CookedManifestEntry& entry, uint64 id) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.asset == asset_test::FixedId(id) &&
            dependency.kind == PackageDependencyKind::Hard) {
            return true;
        }
    }

    return false;
}

} // namespace

// 첫 쿠킹은 머티리얼의 저장된 표에 없는 텍스처를 닫힘에 넣는다. 안쪽 함수의 텍스처를 바꿔 함수만
// 저장하면 머티리얼은 다시 저장하지 않아도 다시 쿠킹되고, 매니페스트는 새 텍스처로 바뀐다. 아무것도
// 바꾸지 않은 쿠킹은 모두 재사용한다. 함수는 쿠킹 대상이 아니고, 편집 중인 머티리얼의 표는
// 그대로다.
TEST(MaterialCook_FunctionOnlySaveRecooksCallers) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    FunctionCookProject flow(scene, "material-function-cook");
    REQUIRE(flow.ready);

    CookProjectResult firstResult(scene.env.allocator);
    auto first = flow.Cook(firstResult);
    REQUIRE(first);
    REQUIRE(!firstResult.HasErrors());
    REQUIRE(firstResult.published);
    const CookedManifestEntry* before = EntryOf(first.Value(), FlowMaterialId);
    REQUIRE(before != nullptr);
    CHECK(first.Value().entries.Size() == 2);
    CHECK(EntryOf(first.Value(), FirstTextureId) != nullptr);
    CHECK(DependsHard(*before, FirstTextureId));

    CookProjectResult sameResult(scene.env.allocator);
    auto same = flow.Cook(sameResult);
    REQUIRE(same);
    CHECK(sameResult.cooked == 0);
    CHECK(sameResult.reused == 2);

    REQUIRE(flow.WriteInner(SecondTextureId));
    REQUIRE(flow.Save(InnerFunctionId));
    CookProjectResult secondResult(scene.env.allocator);
    auto second = flow.Cook(secondResult);
    REQUIRE(second);
    REQUIRE(!secondResult.HasErrors());
    const CookedManifestEntry* after = EntryOf(second.Value(), FlowMaterialId);
    REQUIRE(after != nullptr);
    CHECK(second.Value().entries.Size() == 2);
    CHECK(EntryOf(second.Value(), FirstTextureId) == nullptr);
    CHECK(EntryOf(second.Value(), SecondTextureId) != nullptr);
    CHECK(DependsHard(*after, SecondTextureId));
    CHECK(!DependsHard(*after, FirstTextureId));
    CHECK(!(after->cookKey == before->cookKey));

    const AssetId material = asset_test::FixedId(FlowMaterialId);
    REQUIRE(flow.set.Open(material));
    CHECK(asset_test::WithBorrow<Material>(
        flow.set.Registry(), editor_set_test::RepresentativeOf(flow.set, FlowMaterialId),
        [](Material& value) noexcept { return value.referencedTextures.IsEmpty(); }));
}
#endif
