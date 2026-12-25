#pragma once

#include <Base/Compiler.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Move.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeValidationRuleSet.generated.h>
#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

// PlumeTools 시험(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.8절)이 쓰는 자산
// 장면이다: 편집 패키지 하나에 바깥 자산(PlumeValidationRuleSet)과 그 아래 Mesh 렌더러·정적 메시를
// 둔다. 컨테이너 live 변경(원소 더하기·참조 넣기)은 렌더러 Borrow를 쥔 동안 한다.
namespace rocks::plume_tools_test {

using plume_compiler_test::Need;
using plume_compiler_test::TestAllocator;

inline constexpr uint64 ToolsPackageId = 0x9170;
inline constexpr StringView ToolsRendererName = "Renderer";

struct ToolsScene {
    ToolsScene() noexcept {
        ready = env.Ready() && RegisterMeshTypes(env.modules).IsOk() &&
                RegisterPlumeTypes(env.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(ToolsPackageId), PackageKind::Editor);
        if (!made) {
            ready = false;
            return;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        holder = asset_test::Make<Asset>(registry, TypeIdOf<PlumeValidationRuleSet>(), package, "");
        renderer = asset_test::Make<Object>(registry, TypeIdOf<PlumeMeshRendererProperties>(),
                                            holder, ToolsRendererName);
        properties = asset_test::Pointer<PlumeMeshRendererProperties>(registry, renderer);
        ready = properties != nullptr;
    }

    // holder 아래 정적 메시 객체를 name으로 만든다.
    ObjectHandle NewStaticMesh(StringView name) noexcept {
        return asset_test::Make<Object>(*env.source, TypeIdOf<StaticMesh>(), holder, name);
    }

    // 메시 원소를 하나 더하고 mesh(빈 handle이면 null)를 가리킨다. 원소 번호를 돌려준다.
    Result<usize> AddEntry(ObjectHandle mesh) noexcept {
        ObjectRegistry& registry = *env.source;
        auto held = registry.Resolve<PlumeMeshRendererProperties>(registry.OwnerAccess(), renderer);
        if (!held) {
            return Result<usize>::Failure(held.Error());
        }

        auto added = registry.AddElement(registry.OwnerAccess(), renderer, properties->meshes);
        if (!added || mesh.IsNull()) {
            return Move(added);
        }

        PlumeMeshRendererMesh& entry = properties->meshes[added.Value()];
        auto set = registry.SetElementReference(
            registry.OwnerAccess(), renderer, properties->meshes, added.Value(), entry.mesh, mesh);
        if (!set) {
            return Result<usize>::Failure(set.Error());
        }

        return Move(added);
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    ObjectHandle holder{};
    ObjectHandle renderer{};
    PlumeMeshRendererProperties* properties = nullptr;
    bool ready = false;
};

} // namespace rocks::plume_tools_test
