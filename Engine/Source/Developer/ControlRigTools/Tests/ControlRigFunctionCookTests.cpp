#include "ControlRigAssetTestScene.h"
#include "ControlRigScaleNode.h"

#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigFunctionReferences.h>
#include <ControlRigTools/ControlRigTypeHooks.h>
#include <TestSupport/NFailAllocator.h>

// 다른 rig의 함수를 쓰는 rig의 의존과 쿠킹을 시험한다(Docs/Design/ControlRig 16.7절).
namespace control_rig_function_cook_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

inline constexpr uint64 FirstLibraryId = 0x9220;
inline constexpr uint64 SecondLibraryId = 0x9221;
inline constexpr uint64 MissingId = 0x9299;

Guid RigId(uint64 id) noexcept {
    return asset_test::FixedId(id).value;
}

// 함수를 담은 rig 둘을 더한 장면이다. 패키지를 여는 일도 맡는다.
struct FunctionScene final : AssetScene, CookDependencyOpener, ControlRigFunctionSource {
    FunctionScene() noexcept {
        ready = ready && Create<ControlRig>(FirstLibraryId, first) &&
                Create<ControlRig>(SecondLibraryId, second);
        dependencies = this;
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic*) noexcept override {
        ++opens;
        if (openError != ErrorCode::None) {
            return Result<ObjectHandle>::Failure(openError);
        }

        const TestPackage* const found = FindPackage(id.value);
        return found != nullptr ? Result<ObjectHandle>::Success(found->package)
                                : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    const nodegraph::GraphDocument* Find(Guid id) const noexcept override {
        const TestPackage* const found = FindPackage(id);
        return found != nullptr && found != &skeleton
                   ? &const_cast<FunctionScene*>(this)->RigOf(*found).document
                   : nullptr;
    }

    const TestPackage* FindPackage(Guid id) const noexcept {
        return id == RigId(FirstLibraryId)      ? &first
               : id == RigId(SecondLibraryId)   ? &second
               : id == RigId(RigPackageId)      ? &rig
               : id == RigId(SkeletonPackageId) ? &skeleton
                                                : nullptr;
    }

    // 부르는 노드에 지금 핀을 적고 에셋에 넣는다. 편집기가 저장한 모양이다.
    void Store(uint64 id, CompileScene& content) noexcept {
        RecordCalls(content, RigId(id), this);
        PutInto(*FindPackage(RigId(id)), content);
    }

    // first의 함수 1은 준 수를 second의 함수 1에 넘기고, 그것이 factor를 더해 적는다.
    void PutLibraries(double factor = 10.0) noexcept {
        CompileScene inner(env);
        FunctionGraph add(inner, 1);
        add.Input(1);
        const Guid sum = add.Add("Test.Add");
        add.Connect(add.entry, PinKey(1), sum, "A");
        add.SetNumber(sum, "B", factor);
        const Guid append = add.Step("Test.Append");
        add.Connect(add.Get("log", RigValueType::Float, true), "Value", append, "Values");
        add.Connect(sum, "Result", append, "Value");
        add.Store();
        Store(SecondLibraryId, inner);

        CompileScene outer(env);
        FunctionGraph pass(outer, 1);
        pass.Input(1);
        const VariableLink log{"log", "log"};
        const Guid call =
            pass.Join(pass.Call(1, RigId(SecondLibraryId), Span<const VariableLink>(&log, 1)));
        pass.Connect(pass.entry, PinKey(1), call, PinKey(1));
        pass.Store();
        Store(FirstLibraryId, outer);
    }

    // first의 함수 1을 3으로 부르는 rig다.
    void PutCaller() noexcept {
        CompileScene content(env);
        const VariableLink log{"log", "log"};
        const Guid call = content.Call(1, RigId(FirstLibraryId), Span<const VariableLink>(&log, 1));
        content.SetNumber(call, PinKey(1), 3.0);
        Store(RigPackageId, content);
    }

    double FirstLogOf(const CookedFile& file) noexcept {
        LoadedRig loaded(*this, file.sink.Bytes(), PackageKind::Cooked);
        return loaded.rig != nullptr ? RigPlayer(env, *loaded.rig).FirstLog() : -1.0;
    }

    TestPackage first;
    TestPackage second;
    ErrorCode openError = ErrorCode::None;
    uint32 opens = 0;
};

TEST(ControlRigFunctionCook_OpensTheRigsOfItsFunctions) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    scene.PutLibraries();
    scene.PutCaller();
    CookedFile first(scene.env.allocator);
    REQUIRE(scene.Cook(first));
    // 하나씩 한 번만 연다.
    CHECK(scene.opens == 2);
    CHECK(scene.FirstLogOf(first) == 13.0);

    // 안쪽의 함수를 고치면 결과가 바뀐다.
    scene.PutLibraries(20.0);
    CookedFile second(scene.env.allocator);
    REQUIRE(scene.Cook(second));
    CHECK(!asset_test::SameBytes(first.sink.Bytes(), second.sink.Bytes()));

    // 미리 볼 때는 부르는 쪽이 문서를 찾아 준다.
    REQUIRE(UpdateControlRigProgram(scene.Registry(), scene.Registry().OwnerAccess(),
                                    scene.rig.object, scene.env.documentNodes, scene.env.allocator,
                                    scene.diagnostics, nullptr, &scene));
    CHECK(RigPlayer(scene.env, scene.Rig()).FirstLog() == 23.0);
}

// 함수의 핀을 바꾼 뒤 부르는 rig를 다시 저장했는지는 쿠킹한 결과와 상관없다.
TEST(ControlRigFunctionCook_DoesNotDependOnResavingTheCaller) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    scene.PutLibraries();
    scene.PutCaller();
    CompileScene content(scene.env);
    FunctionGraph changed(content, 1);
    changed.name = "Changed";
    changed.pinName = "Renamed";
    const double seven = 7.0;
    changed.Input(2, RigValueType::Float, false, Span<const double>(&seven, 1));
    changed.Input(1);
    changed.Log(changed.entry, PinKey(2));
    changed.Log(changed.entry, PinKey(1));
    changed.Store();
    scene.Store(FirstLibraryId, content);
    CookedFile stale(scene.env.allocator);
    REQUIRE(scene.Cook(stale));
    CHECK(scene.FirstLogOf(stale) == 7.0);
    scene.PutCaller();
    CookedFile fresh(scene.env.allocator);
    REQUIRE(scene.Cook(fresh));
    CHECK(asset_test::SameBytes(stale.sink.Bytes(), fresh.sink.Bytes()));
}

// 두 에셋이 서로의 함수를 불러도 된다. 막는 것은 함수가 자기를 다시 부르는 것이다.
TEST(ControlRigFunctionCook_RigsCanUseEachOther) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    const VariableLink log{"log", "log"};
    const Span<const VariableLink> links(&log, 1);
    for (const bool isCycle : {false, true}) {
        CompileScene library(scene.env);
        FunctionGraph middle(library, 1);
        middle.Join(middle.Call(2, RigId(RigPackageId), links));
        middle.Store();
        scene.Store(FirstLibraryId, library);

        CompileScene content(scene.env);
        FunctionGraph last(content, 2);
        if (isCycle) {
            last.Join(last.Call(1, RigId(FirstLibraryId), links));
        } else {
            last.SetNumber(last.LogNode(), "Value", 5.0);
        }

        last.Store();
        (void)content.Call(1, RigId(FirstLibraryId), links);
        scene.Store(RigPackageId, content);
        if (isCycle) {
            CHECK(scene.CookFails(Code::FunctionCycle));
            continue;
        }

        CookedFile out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        CHECK(scene.FirstLogOf(out) == 5.0);
        // 함수만 있는 rig도 쿠킹한다.
        CookedFile functions(scene.env.allocator);
        CHECK(scene.Cook(scene.first, FirstLibraryId, functions));
    }
}

TEST(ControlRigFunctionCook_ReportsRigsItCannotOpen) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    scene.PutLibraries();
    // 없는 에셋과 rig가 아닌 에셋이다.
    for (const uint64 id : {MissingId, SkeletonPackageId}) {
        CompileScene content(scene.env);
        (void)content.Call(1, RigId(id));
        scene.Store(RigPackageId, content);
        CHECK(scene.CookFails(Code::FunctionMissing));
    }

    scene.PutCaller();
    scene.openError = ErrorCode::CorruptData;
    CHECK(scene.CookFails(Code::FunctionMissing));
    scene.openError = ErrorCode::OutOfMemory;
    CookedFile out(scene.env.allocator);
    CHECK(scene.Cook(out).Error() == ErrorCode::OutOfMemory);
    CHECK(out.failure.error == ErrorCode::OutOfMemory && out.sink.Bytes().IsEmpty());
    scene.openError = ErrorCode::None;
    scene.dependencies = nullptr;
    CHECK(scene.CookFails(Code::FunctionMissing));
}

// 옛 버전의 노드가 든 함수도 옮겨 컴파일한다. 그 에셋은 바꾸지 않는다.
TEST(ControlRigFunctionCook_MigratesTheFunctions) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.env.nodes.Register(ScaleNode(), ModuleLease()));
    REQUIRE(scene.env.documentNodes.Update());
    CompileScene library(scene.env);
    FunctionGraph old(library, 1);
    // 버전 1의 핀은 Amount다.
    const Guid scale = old.Add("Test.Scale");
    GraphScene::NodeIn(old.graph, scale).typeSchemaVersion = 1;
    old.SetNumber(scale, "Value", 2.0);
    old.SetNumber(scale, "Amount", 3.0);
    old.Log(scale, "Result");
    old.Store();
    scene.Store(FirstLibraryId, library);
    CompileScene content(scene.env);
    const VariableLink log{"log", "log"};
    (void)content.Call(1, RigId(FirstLibraryId), Span<const VariableLink>(&log, 1));
    scene.Store(RigPackageId, content);
    CookedFile out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(scene.FirstLogOf(out) == 6.0);
    const nodegraph::GraphDocument& kept = scene.RigOf(scene.first).document;
    bool isOld = false;
    for (const nodegraph::Graph& graph : kept.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            isOld = isOld || node.typeSchemaVersion == 1;
        }
    }

    CHECK(isOld);
}

TEST(ControlRigFunctionCook_AllocationFailuresAreReported) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    scene.PutLibraries();
    scene.PutCaller();
    CookedFile expected(scene.env.allocator);
    REQUIRE(scene.Cook(expected));
    test::NFailAllocator failing(scene.env.allocator);
    failing.DisableFailure();
    scene.cookAllocator = &failing;
    {
        CookedFile out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
    }

    const uint64 attempts = failing.Attempts();
    uint32 failed = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        CookedFile out(scene.env.allocator);
        const auto cooked = scene.Cook(out);
        const bool isExpected = cooked
                                    ? asset_test::SameBytes(out.sink.Bytes(), expected.sink.Bytes())
                                    : cooked.Error() == ErrorCode::OutOfMemory;
        REQUIRE(isExpected);
        failed += cooked ? 0 : 1;
    }

    CHECK(failed > attempts / 2);
}

TEST(ControlRigFunctionCook_CollectsBuildDependencies) {
    FunctionScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    CompileScene content(scene.env);
    // 주 그래프, 부르지 않는 함수, 실행 줄에 없는 노드의 것을 모두 모은다.
    (void)content.AddCall(1, RigId(SecondLibraryId));
    (void)content.AddCall(2, RigId(SecondLibraryId));
    (void)content.AddCall(3);
    (void)content.AddCall(3, RigId(RigPackageId));
    FunctionGraph spare(content, 3);
    (void)spare.Call(1, RigId(FirstLibraryId));
    spare.Store();
    scene.Put(content);

    AssetTypeHookTable table(allocator, scene.assets.types);
    Array<AssetTypeHookRegistration> tokens(allocator);
    REQUIRE(RegisterControlRigTypeHooks(nullptr, table, tokens));
    CHECK(tokens.Size() == 1);
    const auto collect = [&](const TestPackage& target, uint64 id,
                             AssetDependencySink& sink) noexcept {
        return table
            .CollectBuildDependencies(scene.Registry(), scene.Registry().OwnerAccess(),
                                      target.object, GeneratedType<ControlRig>::Id(),
                                      asset_test::FixedId(id), sink)
            .IsOk();
    };
    AssetDependencySink full(allocator);
    REQUIRE(collect(scene.rig, RigPackageId, full));
    REQUIRE(full.Dependencies().Size() == 2);
    CHECK(full.Dependencies()[0].asset == asset_test::FixedId(FirstLibraryId));
    CHECK(full.Dependencies()[1].asset == asset_test::FixedId(SecondLibraryId));
    AssetDependencySink none(allocator);
    CHECK(collect(scene.first, FirstLibraryId, none) && none.Dependencies().IsEmpty());

    Array<Guid> rigs(allocator);
    REQUIRE(rigs.TryPushBack(RigId(MissingId)));
    REQUIRE(CollectControlRigFunctionRigs(scene.Rig().document, RigId(FirstLibraryId),
                                          scene.env.names, rigs));
    CHECK(rigs.Size() == 2 && !rigs.View().IsEmpty() && rigs[0] == RigId(RigPackageId) &&
          rigs[1] == RigId(SecondLibraryId));
}

} // namespace control_rig_function_cook_tests
