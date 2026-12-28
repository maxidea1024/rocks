#include "ControlRigAssetTestScene.h"

#include <AssetNugget/NuggetKey.h>

// rig 에셋의 컴파일, 저장, 쿠킹, 설정 키의 시험이다(Docs/Design/ControlRig 8.9절).
namespace control_rig_cook_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

// 핀 이름을 바꾼 뒤 버전을 올린 게임 노드다. 버전 1의 핀은 Amount다.
constexpr RigNodePin ScalePins[] = {
    RigInputPin("Value", RigValueType::Float),
    RigInputPin("Factor", RigValueType::Float, 1.0),
    RigOutputPin("Result", RigValueType::Float),
};

void EvaluateScale(RigNodeContext&, const void*, Span<const RigValueView> inputs,
                   Span<const RigValueSlot> outputs) noexcept {
    outputs[0].Get<double>() = inputs[0].Get<double>() * inputs[1].Get<double>();
}

Result<void> MigrateScale(const nodegraph::NodeMigrationInput& input,
                          nodegraph::NodeMigrationResult& out) noexcept {
    auto from = input.names.TryIntern("Amount");
    auto to = input.names.TryIntern("Factor");
    if (!from || !to) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.schemaVersion = 2;
    nodegraph::PinKeyRename rename;
    rename.from = from.Value();
    rename.to = to.Value();
    return out.renames.TryPushBack(rename);
}

Result<void> RefuseToMigrate(const nodegraph::NodeMigrationInput&,
                             nodegraph::NodeMigrationResult&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

RigNodeType ScaleNode(nodegraph::MigrateFn migrate = &MigrateScale) noexcept {
    RigNodeType type = rig_test::PureNode("Test.Scale", ScalePins, &EvaluateScale);
    type.version = 2;
    type.migrate = migrate;
    return type;
}

// 버전 1의 Scale로 2와 3을 곱해 적는 그래프를 넣는다.
void PutOldNode(AssetScene& scene) noexcept {
    CompileScene content(scene.env);
    const Guid scale = content.Add("Test.Scale");
    content.Node(scale).typeSchemaVersion = 1;
    content.SetNumber(scale, "Value", 2.0);
    content.SetNumber(scale, "Amount", 3.0);
    (void)content.Log(scale, "Result");
    scene.Put(content);
}

TEST(ControlRigAssetCompile_UpdatesTheProgram) {
    AssetScene scene;
    REQUIRE(scene.ready);
    scene.PutArmGraph();
    REQUIRE(scene.Update());
    CHECK(scene.diagnostics.items.IsEmpty());
    CHECK(RigPlayer(scene.env, scene.Rig()).FirstLog() == 3.0);

    // 실패하면 옛 프로그램을 남기지 않는다.
    CompileScene broken(scene.env);
    const Guid node = broken.Step("Test.Missing");
    scene.Put(broken);
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Rig().program.IsEmpty());
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].node == node);
    CHECK(scene.diagnostics.items[0].asset == scene.Rig().Id().value);
    CHECK(UpdateControlRigProgram(scene.Registry(), scene.Registry().OwnerAccess(), ObjectHandle(),
                                  scene.env.documentNodes, scene.env.allocator, scene.diagnostics)
              .Error() != ErrorCode::None);
}

// 계층의 잘못을 모두 알리고 그래프도 본다.
TEST(ControlRigAssetCompile_ReportsTheHierarchy) {
    AssetScene scene;
    REQUIRE(scene.ready);
    scene.PutArmGraph();
    scene.AddBone("hand");
    scene.AddBone("");
    ControlRigControl control(scene.env.allocator);
    control.name = scene.env.N("unused");
    CHECK(scene.Rig().controls.TryPushBack(Move(control)));
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Rig().program.IsEmpty());
    const auto& items = scene.diagnostics.items;
    REQUIRE(items.Size() == 3);
    for (const nodegraph::GraphDiagnostic& item : items) {
        CHECK(item.code == static_cast<uint32>(Code::InvalidHierarchy));
        CHECK(item.severity == nodegraph::GraphDiagnosticSeverity::Error);
        CHECK(item.asset == scene.Rig().Id().value && item.node == Guid{});
    }

    CHECK(items[0].pin == scene.env.N("hand") &&
          items[0].message.View().StartsWith("Element 1 'hand': "));
    CHECK(items[1].pin == Name() && items[1].message.View().StartsWith("Element 2 'None': "));
    CHECK(items[2].pin == scene.env.N("unused") &&
          items[2].message.View().StartsWith("Control 0 'unused': "));

    // 계층이 틀렸으므로 없는 본은 알리지 않는다.
    CompileScene lost(scene.env);
    (void)lost.MoveBone("nowhere", 1.0);
    scene.Put(lost);
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    CHECK(items.Size() == 3 && scene.Rig().program.IsEmpty());

    CompileScene broken(scene.env);
    const Guid node = broken.Step("Test.Missing");
    scene.Put(broken);
    CHECK(scene.Update().Error() == ErrorCode::InvalidArgument);
    REQUIRE(items.Size() == 4);
    CHECK(items[3].node == node && items[3].code == static_cast<uint32>(Code::UnknownNodeType));
}

TEST(ControlRigAsset_EditorPackageRoundTrip) {
    AssetScene scene;
    REQUIRE(scene.ready);
    scene.PutArmGraph();
    REQUIRE(scene.Update());
    const Array<uint8> saved = asset_test::Write(scene.env.allocator, scene.Registry(),
                                                 scene.rig.package, asset_test::EditorOptions());
    REQUIRE(!saved.IsEmpty());
    LoadedRig loaded(scene, saved.View(), PackageKind::Editor);
    REQUIRE(loaded.rig != nullptr);
    const ControlRig& source = scene.Rig();
    const ControlRig& rig = *loaded.rig;
    REQUIRE(rig.document.graphs.Size() == 1 && rig.variables.Size() == 1);
    CHECK(rig.document.mainGraph == MainGraphId);
    CHECK(rig.document.graphs[0].nodes.Size() == source.document.graphs[0].nodes.Size());
    CHECK(rig.document.graphs[0].edges.Size() == source.document.graphs[0].edges.Size());
    CHECK(asset_test::SameBytes(rig.program.View(), source.program.View()));
    CHECK(RigPlayer(scene.env, rig).FirstLog() == 3.0);

    // 읽은 것을 다시 저장하면 같은 파일이다.
    const Array<uint8> again = asset_test::Write(scene.env.allocator, loaded.registry,
                                                 loaded.handles[0], asset_test::EditorOptions());
    CHECK(asset_test::SameBytes(saved.View(), again.View()));
}

TEST(ControlRigCook_CookedPackage) {
    AssetScene scene;
    REQUIRE(scene.ready);
    scene.PutArmGraph();
    // 저장된 프로그램은 쓰지 않고 문서를 다시 컴파일한다.
    REQUIRE(scene.Rig().program.TryPushBack(uint8{7}));
    CookedFile first(scene.env.allocator);
    REQUIRE(scene.Cook(first));
    CookedFile second(scene.env.allocator);
    REQUIRE(scene.Cook(second));
    CHECK(asset_test::SameBytes(first.sink.Bytes(), second.sink.Bytes()));
    CHECK(first.warnings.IsEmpty());

    // 편집한 에셋은 쿠킹이 바꾸지 않는다.
    CHECK(scene.Rig().program.Size() == 1 && scene.Rig().program[0] == 7);
    CHECK(scene.Rig().document.graphs.Size() == 1);

    LoadedRig loaded(scene, first.sink.Bytes(), PackageKind::Cooked);
    REQUIRE(loaded.rig != nullptr);
    CHECK(loaded.rig->document.graphs.IsEmpty() && loaded.rig->variables.IsEmpty());
    REQUIRE(loaded.rig->elements.Size() == 1);
    CHECK(RigPlayer(scene.env, *loaded.rig).FirstLog() == 3.0);
}

// 프로필이 디버그 노드를 빼면 처음부터 없던 것과 같은 패키지다.
TEST(ControlRigCook_TheProfileRemovesDebugNodes) {
    AssetScene scene;
    REQUIRE(scene.ready);
    scene.AddBone("hand");
    const auto cook = [&](bool hasDebug, bool keepsDebug, CookedFile& out) noexcept {
        CompileScene content(scene.env);
        (void)content.MoveBone("hand", 3.0);
        if (hasDebug) {
            const Guid debug = content.Step("Test.Debug");
            content.Connect(content.ReadBone("hand"), "Place.X", debug, "Value");
        }

        (void)content.Log(content.ReadBone("hand"), "Place.X");
        scene.Put(content);
        scene.profile.controlRigDebugNodes = keepsDebug;
        return scene.Cook(out).IsOk();
    };
    CookedFile plain(scene.env.allocator);
    CookedFile kept(scene.env.allocator);
    CookedFile removed(scene.env.allocator);
    REQUIRE(cook(false, false, plain) && cook(true, true, kept) && cook(true, false, removed));
    CHECK(asset_test::SameBytes(plain.sink.Bytes(), removed.sink.Bytes()));
    CHECK(!asset_test::SameBytes(plain.sink.Bytes(), kept.sink.Bytes()));

    // 편집기에서 미리 보는 프로그램에는 프로필과 상관없이 남는다.
    REQUIRE(scene.Update());
    auto program = LoadRigProgram(scene.Rig().program.View(), scene.env.nodes, scene.env.names,
                                  scene.env.allocator);
    REQUIRE(program);
    RigProgramFile file(scene.env.allocator);
    REQUIRE(file.Read(scene.Rig().program.View(), scene.env.names));
    bool hasDebug = false;
    for (const RigProgramNode& node : file.Tables().nodes) {
        hasDebug = hasDebug || node.key == StringView("Test.Debug");
    }

    CHECK(hasDebug);
}

TEST(ControlRigCook_Failures) {
    AssetScene scene;
    REQUIRE(scene.ready);
    {
        CompileScene content(scene.env);
        (void)content.MoveBone("hand", 3.0);
        scene.Put(content);
    }

    // 없는 본을 가리키는 것은 경고라 쿠킹을 막지 않는다.
    CHECK(scene.Rig().program.TryPushBack(uint8{7}));
    CookedFile warned(scene.env.allocator);
    CHECK(scene.Cook(warned));
    CHECK(!warned.sink.Bytes().IsEmpty() && warned.failure.code == AssetDiagnosticCode::None);
    {
        // 경고 뒤에 오는 오류를 알린다.
        CompileScene content(scene.env);
        (void)content.MoveBone("hand", 3.0);
        (void)content.Set("missing", RigValueType::Float);
        scene.Put(content);
    }

    CHECK(scene.CookFails(Code::UnknownVariable));
    CHECK(scene.Rig().program.Size() == 1);
    scene.AddBone("hand");
    scene.AddBone("hand");
    CHECK(scene.CookFails(Code::InvalidHierarchy));

    CookedFile other(scene.env.allocator);
    CHECK(scene.Cook(scene.skeleton, SkeletonPackageId, other).Error() == ErrorCode::TypeMismatch);
    CHECK(other.failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(other.failure.asset == asset_test::FixedId(SkeletonPackageId));
    CHECK(other.sink.Bytes().IsEmpty());
}

// 옛 버전의 노드는 사본에서 옮겨 컴파일한다. 처리기를 만든 뒤에 등록한 노드도 찾는다.
TEST(ControlRigCook_MigratesOldNodes) {
    AssetScene scene;
    REQUIRE(scene.ready);
    scene.PutArmGraph();
    CookedFile before(scene.env.allocator);
    REQUIRE(scene.Cook(before));
    REQUIRE(scene.env.nodes.Register(ScaleNode(), ModuleLease()));
    REQUIRE(scene.env.documentNodes.Update());
    PutOldNode(scene);
    REQUIRE(scene.Update());
    CHECK(RigPlayer(scene.env, scene.Rig()).FirstLog() == 6.0);
    CookedFile out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    LoadedRig loaded(scene, out.sink.Bytes(), PackageKind::Cooked);
    REQUIRE(loaded.rig != nullptr);
    CHECK(RigPlayer(scene.env, *loaded.rig).FirstLog() == 6.0);

    // 저장된 문서는 그대로다. 문서를 옮기는 일은 편집기가 한다.
    bool isOld = false;
    for (const nodegraph::GraphNode& node : scene.Rig().document.graphs[0].nodes) {
        isOld = isOld || (node.type == scene.env.N("Test.Scale") && node.typeSchemaVersion == 1);
    }

    CHECK(isOld);
}

TEST(ControlRigCook_NodesThatCannotMigrateFail) {
    AssetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.env.nodes.Register(ScaleNode(&RefuseToMigrate), ModuleLease()));
    REQUIRE(scene.env.documentNodes.Update());
    PutOldNode(scene);
    CHECK(scene.CookFails(Code::NodeVersionMismatch));
}

ContentHash SettingsKey(const RigNodeRegistry& nodes, Allocator& allocator) noexcept {
    const ControlRigCookProcessor processor(allocator, nodes);
    const AssetIndexEntry entry(allocator);
    NuggetKeyWriter writer;
    processor.WriteSettingsKey(writer, entry);
    auto key = writer.Finish();
    CHECK(key);
    return key ? key.Value() : ContentHash{};
}

// 게임이 값 하나를 바꾼 열거형이다. 이름과 id는 그대로다.
const EnumSchema& ChangedOrderSchema() noexcept {
    static EnumeratorSchema values[16];
    static const EnumSchema changed = []() noexcept {
        EnumSchema schema = GeneratedType<RigRotationOrder>::Schema();
        const usize count = schema.values.Size();
        CHECK(count > 0 && count <= 16);
        for (usize index = 0; index < count; ++index) {
            values[index] = schema.values[index];
        }

        values[count - 1].value += 10;
        schema.values = Span<const EnumeratorSchema>(values, count);
        return schema;
    }();
    return changed;
}

TEST(ControlRigCook_SettingsKeyFollowsTheNodes) {
    SystemAllocator allocator;
    RigNodeRegistry empty(allocator);
    const ContentHash none = SettingsKey(empty, allocator);
    CHECK(SettingsKey(empty, allocator) == none);

    RigNodePin pins[] = {RigEnumPin("Order", RigRotationOrder::XYZ),
                         RigOutputPin("Result", RigValueType::Float)};
    const RigNodeType order = rig_test::PureNode("Test.Order", pins, &EvaluateNothing);
    RigNodeRegistry first(allocator);
    REQUIRE(first.Register(ScaleNode(), ModuleLease()));
    REQUIRE(first.Register(order, ModuleLease()));
    const ContentHash key = SettingsKey(first, allocator);
    CHECK(!(key == none));

    // 모듈을 올린 순서는 상관없다.
    RigNodeRegistry second(allocator);
    REQUIRE(second.Register(order, ModuleLease()));
    auto scale = second.Register(ScaleNode(), ModuleLease());
    REQUIRE(scale);
    CHECK(SettingsKey(second, allocator) == key);

    // 노드의 버전이 오르면 다르다.
    REQUIRE(second.Unregister(scale.Value()));
    RigNodeType newer = ScaleNode();
    newer.version = 3;
    REQUIRE(second.Register(newer, ModuleLease()));
    CHECK(!(SettingsKey(second, allocator) == key));

    // 디버그 노드가 되었다. 빼는 프로필에서는 결과가 다르다.
    RigNodeRegistry plain(allocator);
    REQUIRE(plain.Register(DebugNode(), ModuleLease()));
    RigNodeType ordinary = DebugNode();
    ordinary.isDebug = false;
    RigNodeRegistry changed(allocator);
    REQUIRE(changed.Register(ordinary, ModuleLease()));
    CHECK(!(SettingsKey(plain, allocator) == SettingsKey(changed, allocator)));

    // 노드는 그대로인데 핀이 쓰는 열거형의 값이 바뀌었다.
    RigNodePin changedPins[] = {pins[0], pins[1]};
    changedPins[0].enumType = &ChangedOrderSchema;
    RigNodeRegistry third(allocator);
    REQUIRE(third.Register(ScaleNode(), ModuleLease()));
    REQUIRE(third.Register(rig_test::PureNode("Test.Order", changedPins, &EvaluateNothing),
                           ModuleLease()));
    CHECK(!(SettingsKey(third, allocator) == key));
}

TEST(ControlRigCook_Registration) {
    AssetScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.assets.types, fallback);
    CHECK(RegisterControlRigCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterControlRigCookProcessor(&scene.processor, table));
    auto found = table.Find(TypeIdOf<ControlRig>());
    REQUIRE(found);
    CHECK(found.Value() == &scene.processor);
    CHECK(scene.processor.Identity().processor == ControlRigCookProcessorId.processor);
}

} // namespace control_rig_cook_tests
