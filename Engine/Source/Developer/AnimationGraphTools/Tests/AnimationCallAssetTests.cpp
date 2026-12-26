#include "AnimationCallAssetTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationGraphTypeHooks.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// 그래프 에셋이 다른 그래프를 부를 때의 서명, 참조, 쿠킹과 재생 자료다(Docs/Design/AnimationGraph
// 19.3절).
namespace animation_call_asset_tests {

using namespace animation_graph_tools_test;

bool FailsWith(CallAssetScene& scene, Code code) noexcept {
    const auto updated = scene.Update();
    return !updated && scene.diagnostics.items.Size() == 1 &&
           scene.diagnostics.items[0].code == static_cast<uint32>(code) &&
           scene.Graph().program.IsEmpty();
}

// --- 서명 ---

TEST(AnimationCallSignature_PinsOfTheDocument) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    ToolsEnv& env = scene.env;
    const usize called = scene.AddGraph();
    GraphScene content(env);
    content.AddParameter("Speed", AnimationValueType::Float, 2.0f);
    content.AddParameter("Crouch", AnimationValueType::Bool);
    // 문서의 순서와 다르게 이름순이다. 이어지지 않은 것도, 겹친 것도 하나씩 있다.
    for (const StringView name : {StringView("Turn"), StringView("Aim"), StringView("Turn"),
                                  StringView("Base"), StringView("")}) {
        (void)content.Add(AnimationInputPoseNodeKey, InputPoseName(env, name));
    }

    // 읽을 수 없는 노드는 그 그래프의 컴파일이 알린다.
    Array<uint8> broken(env.Memory());
    REQUIRE(broken.TryPushBack(uint8{0xFF}));
    (void)content.Add(AnimationInputPoseNodeKey, broken);
    (void)content.Add("Game.Missing");
    content.AddReferenceOutput();
    scene.PutInto(scene.graphs[called], content);

    AnimationGraphSignature signature(env.Memory());
    signature.recursive = true;
    REQUIRE(signature.inputs.TryPushBack(env.N("Old")));
    REQUIRE(scene.Signature(called, signature));
    REQUIRE(signature.inputs.Size() == 3 && signature.parameters.Size() == 2);
    CHECK(signature.inputs[0] == env.N("Aim") && signature.inputs[1] == env.N("Base") &&
          signature.inputs[2] == env.N("Turn"));
    CHECK(signature.parameters[0].name == env.N("Speed") &&
          signature.parameters[0].type == AnimationValueType::Float);
    CHECK(signature.parameters[1].name == env.N("Crouch") &&
          signature.parameters[1].type == AnimationValueType::Bool);
    CHECK(signature.callDepth == 0 && signature.unitCount == 1 && !signature.recursive);
}

TEST(AnimationCallSignature_DepthAndUnits) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize top = scene.AddGraph();
    const usize middle = scene.AddGraph();
    const usize leaf = scene.AddGraph();
    const Guid toMiddle[] = {CallAssetScene::GuidOf(middle), CallAssetScene::GuidOf(leaf)};
    // 같은 그래프를 두 번 불러도 배열에는 하나다.
    const Guid toLeaf[] = {CallAssetScene::GuidOf(leaf), CallAssetScene::GuidOf(leaf)};
    scene.PutCalls(scene.graphs[top], toMiddle);
    scene.PutCalls(scene.graphs[middle], toLeaf);
    scene.PutCalls(scene.graphs[leaf], {});
    REQUIRE(scene.SyncAll());
    CHECK(scene.GraphOf(scene.graphs[middle]).graphs.Size() == 1);
    AnimationGraphSignature signature(scene.env.Memory());
    REQUIRE(scene.Signature(top, signature));
    // top 1 + middle 1 + leaf 2 + leaf 1이다.
    CHECK(signature.callDepth == 2 && signature.unitCount == 5 && !signature.recursive);
    REQUIRE(scene.Signature(leaf, signature));
    CHECK(signature.callDepth == 0 && signature.unitCount == 1);

    // 배열을 맞추지 않은 그래프는 그 컴파일이 알린다. 서명은 아는 만큼만 센다.
    REQUIRE(asset_test::WithBorrow<AnimationGraph>(
        scene.Registry(), scene.graphs[top].object, [&](AnimationGraph& graph) noexcept {
            return scene.Registry()
                .SetReferenceAt(scene.Access(), scene.graphs[top].object, graph.graphs, 0,
                                ObjectHandle())
                .IsOk();
        }));
    REQUIRE(scene.Signature(top, signature));
    CHECK(signature.callDepth == 1 && signature.unitCount == 2);
}

// 넷씩 네 번 부르면 341개다. 모두 펴지 않고 멈춘다.
TEST(AnimationCallSignature_StopsCounting) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    constexpr usize Levels = 5;
    for (usize level = 0; level < Levels; ++level) {
        CHECK(scene.AddGraph() == level);
    }

    for (usize level = 0; level + 1 < Levels; ++level) {
        const Guid next = CallAssetScene::GuidOf(level + 1);
        const Guid four[] = {next, next, next, next};
        scene.PutCalls(scene.graphs[level], four);
    }

    scene.PutCalls(scene.graphs[Levels - 1], {});
    const Guid first[] = {CallAssetScene::GuidOf(0)};
    scene.PutCalls(scene.asset, first);
    REQUIRE(scene.SyncAll());
    AnimationGraphSignature signature(scene.env.Memory());
    REQUIRE(scene.Signature(0, signature));
    CHECK(signature.unitCount == AnimationMaxGraphUnits + 1);
    CHECK(FailsWith(scene, Code::TooManyCalls));
}

TEST(AnimationCallSignature_DepthLimit) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    constexpr usize Count = AnimationMaxCallDepth + 1;
    static_assert(Count <= CallAssetScene::MaxGraphs);
    for (usize index = 0; index < Count; ++index) {
        CHECK(scene.AddGraph() == index);
    }

    for (usize index = 0; index < Count; ++index) {
        const Guid next[] = {CallAssetScene::GuidOf(index + 1)};
        scene.PutCalls(scene.graphs[index],
                       index + 1 < Count ? Span<const Guid>(next) : Span<const Guid>());
    }

    // 1번부터 부르면 여덟 겹이고, 0번부터 부르면 아홉 겹이다.
    const Guid allowed[] = {CallAssetScene::GuidOf(1)};
    scene.PutCalls(scene.asset, allowed);
    REQUIRE(scene.SyncAll());
    CHECK(scene.Update());
    const Guid tooDeep[] = {CallAssetScene::GuidOf(0)};
    scene.PutCalls(scene.asset, tooDeep);
    REQUIRE(scene.SyncChanges());
    CHECK(FailsWith(scene, Code::CallTooDeep));
}

// 수가 상한을 넘어도 깊이를 끝까지 잰다. 이어지지 않은 노드는 수로 막지 않으므로 깊이가 정한다.
TEST(AnimationCallSignature_DepthBehindManyUnits) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    // 1번부터 8번까지 한 줄이고, 4번부터는 넷씩 부른다. 0번은 4번을 먼저, 1번을 나중에 부른다.
    constexpr usize Count = AnimationMaxCallDepth + 1;
    constexpr usize Wide = 4;
    for (usize index = 0; index < Count; ++index) {
        CHECK(scene.AddGraph() == index);
    }

    const Guid both[] = {CallAssetScene::GuidOf(Wide), CallAssetScene::GuidOf(1)};
    scene.PutCalls(scene.graphs[0], both);
    for (usize index = 1; index < Count; ++index) {
        const Guid next = CallAssetScene::GuidOf(index + 1);
        const Guid four[] = {next, next, next, next};
        const usize calls = index + 1 == Count ? 0 : index < Wide ? 1 : 4;
        scene.PutCalls(scene.graphs[index], Span<const Guid>(four, calls));
    }

    GraphScene content(scene.env);
    (void)content.Add(AnimationCallGraphNodeKey, CallOf(scene.env, CallAssetScene::GuidOf(0)));
    content.AddReferenceOutput();
    scene.Put(content);
    REQUIRE(scene.SyncAll());
    AnimationGraphSignature signature(scene.env.Memory());
    REQUIRE(scene.Signature(0, signature));
    CHECK(signature.callDepth == AnimationMaxCallDepth &&
          signature.unitCount == AnimationMaxGraphUnits + 1);
    CHECK(FailsWith(scene, Code::CallTooDeep));
}

// 모르는 노드가 있으면 배열에 남긴 그래프도 재생할 때 함께 읽는다.
TEST(AnimationCallSignature_CountsWhatTheArrayKeeps) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize called = scene.AddGraph();
    const usize leaf = scene.AddGraph();
    const Guid toLeaf[] = {CallAssetScene::GuidOf(leaf)};
    scene.PutCalls(scene.graphs[leaf], {});
    scene.PutCalls(scene.graphs[called], toLeaf);
    REQUIRE(scene.SyncAll());
    GraphScene content(scene.env);
    (void)content.Add("Game.Missing");
    content.AddReferenceOutput();
    scene.PutInto(scene.graphs[called], content);
    REQUIRE(scene.SyncAll());
    REQUIRE(scene.GraphOf(scene.graphs[called]).graphs.Size() == 1);
    AnimationGraphSignature signature(scene.env.Memory());
    REQUIRE(scene.Signature(called, signature));
    CHECK(signature.callDepth == 1 && signature.unitCount == 1);
}

TEST(AnimationCallSignature_Recursion) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize first = scene.AddGraph();
    const usize second = scene.AddGraph();
    const Guid self[] = {AssetGuid(GraphPackageId)};
    const Guid toFirst[] = {CallAssetScene::GuidOf(first)};
    const Guid toSecond[] = {CallAssetScene::GuidOf(second)};
    scene.PutCalls(scene.graphs[second], {});
    AnimationGraphSignature signature(scene.env.Memory());

    // 자기를 바로 부른다.
    scene.PutCalls(scene.graphs[first], {});
    scene.PutCalls(scene.asset, self);
    REQUIRE(scene.SyncAll());
    CHECK(FailsWith(scene, Code::RecursiveGraph));

    // 다른 그래프를 거쳐 자기를 부른다.
    scene.PutCalls(scene.asset, toFirst);
    scene.PutCalls(scene.graphs[first], toSecond);
    scene.PutCalls(scene.graphs[second], self);
    REQUIRE(scene.SyncAll());
    REQUIRE(scene.Signature(first, signature));
    CHECK(signature.recursive);
    CHECK(FailsWith(scene, Code::RecursiveGraph));

    // 부르는 쪽을 거치지 않고 저희끼리 부른다.
    scene.PutCalls(scene.graphs[second], toFirst);
    REQUIRE(scene.SyncAll());
    REQUIRE(scene.Signature(first, signature));
    CHECK(signature.recursive);
    CHECK(FailsWith(scene, Code::RecursiveGraph));

    // 끊으면 다시 컴파일된다.
    scene.PutCalls(scene.graphs[second], {});
    REQUIRE(scene.SyncAll());
    CHECK(scene.Update());
}

// --- 부르는 노드의 핀 맞추기 ---

TEST(AnimationCallPins_FollowTheSignature) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    const AnimationGraphCatalog& catalog = env.documentNodes.Catalog();
    constexpr StringView Inputs[] = {"Turn", "Gone", "Aim"};
    constexpr CallPin Pins[] = {{"Speed", AnimationValueType::Int},
                                {"Removed", AnimationValueType::Bool},
                                {"Crouch", AnimationValueType::Bool}};
    const Guid call =
        scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, Inputs, Pins, "Upper"));
    scene.Takes("Aim");
    scene.Takes("Base");
    scene.Takes("Turn");
    scene.TakesValue("Crouch", AnimationValueType::Bool);
    scene.TakesValue("Extra", AnimationValueType::Vec2);
    scene.TakesValue("Speed", AnimationValueType::Float);
    Array<uint8> properties(env.Memory());
    auto changed = SyncAnimationCallPins(scene.Node(call), catalog, scene.signature,
                                         env.assets.names, env.Memory(), properties);
    REQUIRE(changed);
    CHECK(changed.Value());
    // 있던 순서를 지키고 빠진 입력은 뒤에 붙인다. 고르지 않은 파라미터는 더하지 않는다.
    constexpr StringView Expected[] = {"Turn", "Aim", "Base"};
    constexpr CallPin ExpectedPins[] = {{"Speed", AnimationValueType::Float},
                                        {"Crouch", AnimationValueType::Bool}};
    const Array<uint8> expected = CallOf(env, CalledGraphId, Expected, ExpectedPins, "Upper");
    GraphScene other(env);
    const Guid wanted = other.Add(AnimationCallGraphNodeKey, expected);
    Array<uint8> again(env.Memory());
    auto same = SyncAnimationCallPins(other.Node(wanted), catalog, scene.signature,
                                      env.assets.names, env.Memory(), again);
    REQUIRE(same);
    CHECK(!same.Value());
    CHECK(asset_test::SameBytes(properties.View(), again.View()));

    // 맞춘 노드는 컴파일된다.
    scene.Node(call).properties.bytes = Move(properties);
    for (const StringView input : Expected) {
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", call, input);
    }

    scene.Connect(call, CallOutputPin, scene.Add(AnimationOutputNodeKey), "Result");
    CHECK(scene.IsQuiet());
}

// 입력 pose와 파라미터의 이름이 겹친 그래프를 부른다. 고장은 불린 그래프의 것이다.
TEST(AnimationCallPins_NamesDoNotRepeat) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    constexpr CallPin Pins[] = {{"Base", AnimationValueType::Float},
                                {"Speed", AnimationValueType::Float}};
    const Guid call = scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, {}, Pins));
    scene.Takes("Base");
    scene.TakesValue("Base", AnimationValueType::Float);
    scene.TakesValue("Speed", AnimationValueType::Float);
    Array<uint8> properties(env.Memory());
    REQUIRE(SyncAnimationCallPins(scene.Node(call), env.documentNodes.Catalog(), scene.signature,
                                  env.assets.names, env.Memory(), properties));
    constexpr StringView Inputs[] = {"Base"};
    constexpr CallPin Kept[] = {{"Speed", AnimationValueType::Float}};
    GraphScene other(env);
    const Guid wanted =
        other.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, Inputs, Kept));
    Array<uint8> expected(env.Memory());
    REQUIRE(SyncAnimationCallPins(other.Node(wanted), env.documentNodes.Catalog(), scene.signature,
                                  env.assets.names, env.Memory(), expected));
    CHECK(asset_test::SameBytes(properties.View(), expected.View()));
}

TEST(AnimationCallPins_Errors) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    const auto error = [&](Guid node) noexcept {
        Array<uint8> properties(env.Memory());
        const auto synced =
            SyncAnimationCallPins(scene.Node(node), env.documentNodes.Catalog(), scene.signature,
                                  env.assets.names, env.Memory(), properties);
        CHECK(properties.IsEmpty());
        return synced ? ErrorCode::None : synced.Error();
    };
    CHECK(error(scene.Add(AnimationReferencePoseNodeKey)) == ErrorCode::InvalidArgument);
    CHECK(error(scene.Add("Game.Missing")) == ErrorCode::InvalidArgument);
    Array<uint8> broken(env.Memory());
    REQUIRE(broken.TryPushBack(uint8{0xFF}));
    CHECK(error(scene.Add(AnimationCallGraphNodeKey, broken)) != ErrorCode::None);

    // 입력은 64개까지다.
    constexpr uint32 TooMany = 65;
    for (uint32 input = 0; input < TooMany; ++input) {
        StringBuilder<> name(env.Memory());
        REQUIRE(name.TryAppendFormat("Input{}", input));
        scene.Takes(name.View());
    }

    CHECK(error(scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId))) ==
          ErrorCode::CapacityExceeded);
}

// --- 참조와 쿠킹 ---

TEST(AnimationCallAssets_References) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize second = scene.AddGraph() + 1;
    CHECK(scene.AddGraph() == second);
    const usize first = 0;
    const Guid both[] = {CallAssetScene::GuidOf(second), CallAssetScene::GuidOf(first)};
    scene.PutCalls(scene.graphs[first], {});
    scene.PutCalls(scene.graphs[second], {});
    scene.PutCalls(scene.asset, both);
    CHECK(scene.SyncChanges());
    // 배열은 id 순이다.
    REQUIRE(scene.Graph().graphs.Size() == 2);
    CHECK(scene.Graph().graphs[0] == scene.graphs[first].object &&
          scene.Graph().graphs[1] == scene.graphs[second].object);
    CHECK(scene.Graph().clips.IsEmpty() && !scene.SyncChanges());

    // 그래프 자리에 클립을 골랐다.
    const Guid wrong[] = {AssetGuid(SwingPackageId)};
    scene.PutCalls(scene.asset, wrong);
    CHECK(scene.SyncChanges());
    CHECK(scene.Graph().graphs.IsEmpty());
    CHECK(FailsWith(scene, Code::UnresolvedAsset));
}

// 불린 그래프의 서명이 바뀌면 부르는 그래프도 다시 쿠킹한다.
TEST(AnimationCallAssets_BuildDependencies) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize called = scene.AddGraph();
    scene.PutCalls(scene.graphs[called], {});
    const Guid calls[] = {CallAssetScene::GuidOf(called)};
    scene.PutCalls(scene.asset, calls);
    REQUIRE(scene.SyncAll());
    Allocator& allocator = scene.env.Memory();
    AssetTypeHookTable table(allocator, scene.env.assets.types);
    Array<AssetTypeHookRegistration> tokens(allocator);
    REQUIRE(RegisterAnimationGraphTypeHooks(nullptr, table, tokens));
    AssetDependencySink sink(allocator);
    REQUIRE(table.CollectBuildDependencies(scene.Registry(), scene.Access(), scene.asset.object,
                                           GeneratedType<AnimationGraph>::Id(),
                                           asset_test::FixedId(GraphPackageId), sink));
    REQUIRE(sink.Dependencies().Size() == 1);
    CHECK(sink.Dependencies()[0].asset == CallAssetScene::IdOf(called));

    // 자기를 부르는 그래프도 저장은 할 수 있다. 자기에게 의존하지는 않는다.
    const Guid self[] = {AssetGuid(GraphPackageId)};
    scene.PutCalls(scene.asset, self);
    REQUIRE(scene.SyncChanges());
    CHECK(scene.Graph().graphs.Size() == 1);
    AssetDependencySink none(allocator);
    REQUIRE(table.CollectBuildDependencies(scene.Registry(), scene.Access(), scene.asset.object,
                                           GeneratedType<AnimationGraph>::Id(),
                                           asset_test::FixedId(GraphPackageId), none));
    CHECK(none.Dependencies().IsEmpty());
}

TEST(AnimationCallAssets_SkeletonMismatch) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize called = scene.AddGraph();
    scene.PutCalls(scene.graphs[called], {});
    const Guid calls[] = {CallAssetScene::GuidOf(called)};
    scene.PutCalls(scene.asset, calls);
    REQUIRE(scene.SyncAll());
    REQUIRE(scene.SetSkeletonOf(scene.graphs[called], ObjectHandle()));
    CHECK(FailsWith(scene, Code::CallSkeletonMismatch));
}

TEST(AnimationCallAssets_Cook) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    ToolsEnv& env = scene.env;
    const usize called = scene.AddGraph();
    {
        GraphScene content(env);
        content.AddParameter("Speed", AnimationValueType::Float);
        const Guid input = content.Add(AnimationInputPoseNodeKey, InputPoseName(env, "Base"));
        content.Connect(input, "Pose", content.Add(AnimationOutputNodeKey), "Result");
        scene.PutInto(scene.graphs[called], content);
    }

    constexpr StringView Inputs[] = {"Base"};
    constexpr CallPin Pins[] = {{"Speed", AnimationValueType::Float}};
    GraphScene content(env);
    const Guid call = content.Add(AnimationCallGraphNodeKey,
                                  CallOf(env, CallAssetScene::GuidOf(called), Inputs, Pins));
    content.Connect(content.Add(AnimationReferencePoseNodeKey), "Pose", call, "Base");
    content.Connect(call, CallOutputPin, content.Add(AnimationOutputNodeKey), "Result");
    scene.Put(content);
    REQUIRE(scene.SyncAll());

    // 불린 그래프의 프로그램이 없어도 된다. 서명은 문서에서 읽는다.
    CHECK(scene.GraphOf(scene.graphs[called]).program.IsEmpty());
    const DefaultCookProcessor fallback;
    constexpr usize Count = 3;
    Array<uint8> files[Count] = {Array<uint8>(env.Memory()), Array<uint8>(env.Memory()),
                                 Array<uint8>(env.Memory())};
    const auto cook = [&](const CookProcessor& processor, const blend_test::SceneAsset& target,
                          uint64 id, Array<uint8>& out) noexcept {
        CookedFile file(env.Memory());
        CHECK(scene.Cook(processor, target, id, file));
        out = asset_test::Copy(env.Memory(), file.sink.Bytes());
    };
    cook(fallback, scene.scene.skeleton, SkeletonPackageId, files[0]);
    cook(scene.processor, scene.graphs[called], FirstCalledPackageId + called, files[1]);
    cook(scene.processor, scene.asset, GraphPackageId, files[2]);

    ObjectRegistry& target = *env.assets.target;
    RootRef<Object> roots[Count];
    ObjectHandle handles[Count];
    REQUIRE(asset_test::LoadAll(env.assets, target, files, PackageKind::Cooked, nullptr, roots,
                                handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[Count - 1], StringView());
    REQUIRE(found);
    const AnimationGraph* graph = asset_test::Pointer<AnimationGraph>(target, found.Value());
    REQUIRE(graph != nullptr);
    AnimationGraphData data(env.Memory());
    REQUIRE(ReadAnimationGraphData(target, target.OwnerAccess(), *graph, data, env.nodes));
    REQUIRE(data.graphs.Size() == 1 && data.graphs[0]->program);
    CHECK(data.graphs[0]->asset == CallAssetScene::IdOf(called));
    CHECK(data.graphs[0]->program->InputPoses().Size() == 1);
    CHECK(data.graphs[0]->skeleton == data.skeleton);
}

// --- 재생 자료 ---

// 두 길로 부른 같은 그래프는 자료도 하나다.
TEST(AnimationCallData_SharesCalledGraphs) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize middle = scene.AddGraph();
    const usize leaf = scene.AddGraph();
    const Guid calls[] = {CallAssetScene::GuidOf(middle), CallAssetScene::GuidOf(leaf)};
    const Guid toLeaf[] = {CallAssetScene::GuidOf(leaf)};
    scene.PutCalls(scene.asset, calls);
    scene.PutCalls(scene.graphs[middle], toLeaf);
    scene.PutCalls(scene.graphs[leaf], {});
    REQUIRE(scene.SyncAll() && scene.Update());
    AnimationGraphData data(scene.env.Memory());
    // 불린 그래프를 아직 컴파일하지 않았다.
    const auto early = scene.ReadData(data);
    CHECK(!early && early.Error() == ErrorCode::NotReady && !data.program);
    REQUIRE(scene.UpdateOf(scene.graphs[middle]) && scene.UpdateOf(scene.graphs[leaf]));
    REQUIRE(scene.ReadData(data));
    REQUIRE(data.graphs.Size() == 2 && data.graphs[0]->graphs.Size() == 1);
    CHECK(data.graphs[0]->graphs[0].Get() == data.graphs[1].Get());
}

// 저장한 프로그램이 서로 부르면 끝없이 읽지 않고 실패한다.
TEST(AnimationCallData_Recursion) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize first = scene.AddGraph();
    const usize second = scene.AddGraph();
    const Guid toFirst[] = {CallAssetScene::GuidOf(first)};
    const Guid toSecond[] = {CallAssetScene::GuidOf(second)};
    scene.PutCalls(scene.asset, toFirst);
    scene.PutCalls(scene.graphs[first], toSecond);
    scene.PutCalls(scene.graphs[second], toFirst);
    REQUIRE(scene.SyncAll());
    scene.ForceProgram(scene.asset, toFirst[0]);
    scene.ForceProgram(scene.graphs[first], toSecond[0]);
    scene.ForceProgram(scene.graphs[second], toFirst[0]);
    AnimationGraphData data(scene.env.Memory());
    const auto read = scene.ReadData(data);
    CHECK(!read && read.Error() == ErrorCode::CorruptData);
    CHECK(!data.program && data.graphs.IsEmpty());

    // 자기를 바로 부르는 것도 같다.
    const Guid self[] = {AssetGuid(GraphPackageId)};
    scene.PutCalls(scene.asset, self);
    REQUIRE(scene.SyncChanges());
    scene.ForceProgram(scene.asset, self[0]);
    const auto again = scene.ReadData(data);
    CHECK(!again && again.Error() == ErrorCode::CorruptData);
}

} // namespace animation_call_asset_tests
