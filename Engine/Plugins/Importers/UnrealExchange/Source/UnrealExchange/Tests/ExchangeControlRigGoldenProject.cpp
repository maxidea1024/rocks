#include "ExchangeControlRigGoldenProject.h"

#include "../Private/UnrealRigFunctions.h"
#include "../Private/UnrealRigOpener.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <stdio.h>

namespace rocks::exchange_control_rig_test {

namespace exchange_control_rig_golden_project {

constexpr StringView CommandName = "control-rig-golden-test";

class RigOpener final : public exchange_detail::UnrealRigOpener {
public:
    explicit RigOpener(EditorPackageSet& packages) noexcept : packages_(packages) {
    }

    ObjectRegistry& Registry() noexcept override {
        return packages_.Registry();
    }

    ObjectAccessContext Access() const noexcept override {
        return packages_.Access();
    }

    Result<ObjectHandle> Open(AssetId id) noexcept override {
        const auto package = packages_.Open(id);
        return package ? packages_.Registry().FindChild(packages_.Access(), package.Value(), "")
                       : Result<ObjectHandle>::Failure(package.Error());
    }

private:
    EditorPackageSet& packages_;
};

} // namespace exchange_control_rig_golden_project

ExchangeControlRigGoldenProject::ExchangeControlRigGoldenProject(Allocator& allocator,
                                                                 const exchange_test::Scene& scene,
                                                                 exchange_test::Tool& tool) noexcept
    : allocator_(allocator), root_(scene.root.Root()),
      output_{&exchange_test::Captured::Write, &tool.captured}, session_(tool.assets) {
}

bool ExchangeControlRigGoldenProject::Open() noexcept {
    using namespace exchange_control_rig_golden_project;
    auto failure = Result<int32>::Success(0);
    if (!commandlet_host::OpenSession(output_, allocator_, CommandName, root_, {}, {}, false,
                                      session_, failure)) {
        return false;
    }

    auto made = UniquePtr<ControlRigDocumentNodeRegistry>::TryMake(allocator_, allocator_, Names(),
                                                                   EngineRigNodes());
    if (!made || !made.Value()->Update()) {
        return false;
    }

    nodes_ = Move(made.Value());
    return true;
}

ObjectHandle ExchangeControlRigGoldenProject::OpenRig(StringView name) noexcept {
    EditorPackageSet& packages = session_.service->Packages();
    StringBuilder<256> path(allocator_);
    if (!path.TryAppendFormat("{}{}", Folder, name)) {
        return {};
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        return {};
    }

    auto package = packages.Open(parsed.Value());
    if (!package) {
        return {};
    }

    auto asset = packages.Registry().FindChild(packages.Access(), package.Value(), "");
    return asset ? asset.Value() : ObjectHandle{};
}

bool ExchangeControlRigGoldenProject::Compile(StringView name) noexcept {
    using namespace exchange_control_rig_golden_project;
    EditorPackageSet& packages = session_.service->Packages();
    const ObjectHandle rig = OpenRig(name);
    RigOpener opener(packages);
    exchange_detail::UnrealRigFunctions functions(allocator_, nodes_.Get());
    nodegraph::GraphDiagnosticList diagnostics(allocator_);
    const bool isCompiled =
        functions.GatherCalls(opener, rig).IsOk() &&
        UpdateControlRigProgram(packages.Registry(), packages.Access(), rig, *nodes_, allocator_,
                                diagnostics, nullptr, &functions)
            .IsOk();
    for (const nodegraph::GraphDiagnostic& each : diagnostics.items) {
        const StringView message = each.message.View();
        printf("  %.*s: %u %.*s\n", static_cast<int>(name.ByteCount()), name.Data(), each.code,
               static_cast<int>(message.ByteCount()), message.Data());
    }

    return isCompiled && diagnostics.items.IsEmpty();
}

SharedPtr<const ControlRigData> ExchangeControlRigGoldenProject::Load(StringView name) noexcept {
    using Loaded = SharedPtr<const ControlRigData>;
    if (!Compile(name)) {
        return Loaded();
    }

    ObjectRegistry& registry = session_.service->Packages().Registry();
    const ObjectAccessContext access = session_.service->Packages().Access();
    auto borrowed = registry.Resolve<ControlRig>(access, OpenRig(name));
    if (!borrowed) {
        return Loaded();
    }

    const auto rig = borrowed.Value().Get();
    ControlRigModuleRigs modules(allocator_);
    auto data = SharedPtr<ControlRigData>::TryMake(allocator_, allocator_);
    if (!rig || !data || !modules.Open(registry, access, *rig.Value()) ||
        !ReadControlRigData(*rig.Value(), Names(), *data.Value(), EngineRigNodes(), &modules)) {
        return Loaded();
    }

    return Loaded(Move(data.Value()));
}

} // namespace rocks::exchange_control_rig_test
