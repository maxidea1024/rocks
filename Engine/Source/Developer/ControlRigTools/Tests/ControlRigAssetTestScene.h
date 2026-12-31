#pragma once

#include "ControlRigCompileTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigModule.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>
#include <ControlRigTools/ControlRigCook.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>

// rig 에셋을 만들고 컴파일하고 쿠킹하는 시험의 환경이다(Docs/Design/ControlRig 8.11절).
namespace rocks::rig_tools_test {

inline constexpr uint64 RigPackageId = 0x9210;
inline constexpr uint64 SkeletonPackageId = 0x9211;

struct TestPackage {
    ObjectHandle package;
    ObjectHandle object;
};

// 에셋에 든 프로그램을 에셋의 계층에 대고 돌린다.
struct RigPlayer {
    RigPlayer(ToolsEnv& environment, const ControlRig& rig) noexcept
        : env(environment), hierarchy(env.allocator), runner(env.allocator) {
        auto loaded = LoadRigProgram(rig.program.View(), env.nodes, env.names, env.allocator);
        if (!loaded || !BuildRigHierarchy(rig, hierarchy)) {
            return;
        }

        program = Move(loaded.Value());
        ready = runner.Create(*program, hierarchy).IsOk();
    }

    // Forward를 한 번 돌고 log에 처음 적힌 값을 준다.
    double FirstLog() noexcept {
        if (!ready ||
            !runner.Execute(program->FindEvent(RigEvent::Forward), RigExecuteInput{}).isComplete) {
            return -1.0;
        }

        const Span<const double> values =
            runner.Variable(program->FindVariable(env.N("log"))).Values<double>();
        return values.IsEmpty() ? -1.0 : values[0];
    }

    ToolsEnv& env;
    RigHierarchy hierarchy;
    SharedPtr<const RigProgram> program;
    RigProgramRunner runner;
    bool ready = false;
};

struct CookedFile {
    explicit CookedFile(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 빈 rig 에셋과 스켈레톤이 하나씩 있다.
struct AssetScene {
    AssetScene() noexcept
        : assets(&env.names), diagnostics(env.allocator), bulk(env.allocator),
          profile(env.allocator), entry(env.allocator), processor(env.allocator, env.nodes) {
        ready = env.ready && assets.Ready() && RegisterAnimationTypes(assets.modules).IsOk() &&
                RegisterControlRigTypes(assets.modules).IsOk() &&
                Create<ControlRig>(RigPackageId, rig) &&
                Create<Skeleton>(SkeletonPackageId, skeleton) &&
                profile.id.TryAssign("Windows").IsOk();
    }

    ObjectRegistry& Registry() noexcept {
        return *assets.source;
    }

    template <class T>
    bool Create(uint64 id, TestPackage& out) noexcept {
        ConstructionContext transaction(Registry(), Registry().OwnerAccess());
        auto package = NewPackage(transaction, asset_test::FixedId(id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        auto object = NewRepresentativeAsset(transaction, package.Value(), GeneratedType<T>::Id());
        if (!object || !transaction.Commit()) {
            return false;
        }

        out.package = package.Value();
        out.object = object.Value();
        return true;
    }

    ControlRig& Rig() noexcept {
        return RigOf(rig);
    }

    ControlRig& RigOf(const TestPackage& target) noexcept {
        ControlRig* const found = asset_test::Pointer<ControlRig>(Registry(), target.object);
        if (found == nullptr) {
            platform::Fatal("Control rig test asset is missing");
        }

        return *found;
    }

    void AddBone(StringView name) noexcept {
        ControlRigElement element(env.allocator);
        element.name = env.N(name);
        CHECK(Rig().elements.TryPushBack(Move(element)));
    }

    // content의 문서와 변수를 에셋에 옮긴다.
    void Put(CompileScene& content) noexcept {
        PutInto(rig, content);
    }

    void PutInto(const TestPackage& target, CompileScene& content) noexcept {
        content.Canonicalize();
        RigOf(target).document = Move(content.document);
        RigOf(target).variables = Move(content.variables);
    }

    // hand 본의 자리를 옮기고 그 자리를 읽어 적는 그래프다. 처음 적는 값은 3이다.
    void PutArmGraph() noexcept {
        AddBone("hand");
        CompileScene content(env);
        (void)content.MoveBone("hand", 3.0);
        (void)content.Log(content.ReadBone("hand"), "Place.X");
        Put(content);
    }

    Result<void> Update() noexcept {
        diagnostics.items.Clear();
        return UpdateControlRigProgram(Registry(), Registry().OwnerAccess(), rig.object,
                                       env.documentNodes, env.allocator, diagnostics);
    }

    Result<void> Cook(CookedFile& out) noexcept {
        return Cook(rig, RigPackageId, out);
    }

    Result<void> Cook(const TestPackage& target, uint64 id, CookedFile& out) noexcept {
        entry.id = asset_test::FixedId(id);
        CookContext context;
        context.allocator = cookAllocator != nullptr ? cookAllocator : &env.allocator;
        context.registry = &Registry();
        context.access = Registry().OwnerAccess();
        context.package = target.package;
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        context.dependencies = dependencies;
        return processor.Cook(context);
    }

    // 쿠킹이 첫 진단 code로 실패하고 패키지를 쓰지 않는지다.
    bool CookFails(Code code) noexcept {
        CookedFile out(env.allocator);
        const auto cooked = Cook(out);
        return cooked.Error() == ErrorCode::InvalidArgument && out.sink.Bytes().IsEmpty() &&
               out.failure.code == AssetDiagnosticCode::ControlRigCompileFailed &&
               out.failure.asset == asset_test::FixedId(RigPackageId) &&
               out.failure.detail == static_cast<uint64>(code);
    }

    ToolsEnv env;
    asset_test::AssetEnv assets;
    TestPackage rig;
    TestPackage skeleton;
    nodegraph::GraphDiagnosticList diagnostics;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    ControlRigCookProcessor processor;
    // 쿠킹이 다른 에셋을 여는 곳과 쓰는 할당자다. 비우면 열 수 없고, 장면의 것을 쓴다.
    CookDependencyOpener* dependencies = nullptr;
    Allocator* cookAllocator = nullptr;
    bool ready = false;
};

// file을 다른 Registry에 읽은 rig다.
struct LoadedRig {
    LoadedRig(AssetScene& scene, Span<const uint8> file, PackageKind kind) noexcept
        : registry(*scene.assets.target) {
        Array<uint8> files[1] = {asset_test::Copy(scene.env.allocator, file)};
        if (!asset_test::LoadAll(scene.assets, registry, files, kind, nullptr, roots, handles)) {
            return;
        }

        auto found = registry.FindObject(registry.OwnerAccess(), handles[0], StringView());
        rig = found ? asset_test::Pointer<ControlRig>(registry, found.Value()) : nullptr;
    }

    ObjectRegistry& registry;
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    ControlRig* rig = nullptr;
};

} // namespace rocks::rig_tools_test
