#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphValidation.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <ObjectSerialization/StructRecord.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <TestSupport/Test.h>

// AU10f4a SoundGraph 쿠킹 처리기 시험이다(Docs/Design/AudioSystem 3.57.18절): 문서를 다시 컴파일해
// program bulk를 쿠킹 패키지에 싣고(로드 뒤 같은 프로그램), oneShot인데 OnFinished가 없으면 경고,
// 컴파일 실패는 SoundGraphCompileFailed(detail = 첫 오류 코드)다. AU10f9a(3.57.46절): 처리기는
// 문서가 부르는 Patch를 의존 열기로 모으고(Patch가 바뀌면 프로그램이 바뀐다), Build 의존 hook은
// 문서가 직접 부르는 Patch를 보고한다(중첩은 각 Patch의 hook).
using namespace rocks;
namespace sound_graph_cook_tests_file {

using namespace rocks::soundgraph;

namespace {

constexpr Guid GraphCookMainGraph{0x534e44434b4d4149ull, 1};
constexpr uint64 GraphCookNodeHigh = 0x534e44434b4e4f44ull;

AssetId GraphCookAssetId(uint64 seed) noexcept {
    return AssetId{Guid{0x534e44474b4f4f4bull, seed}};
}

Result<Span<const uint8>> ReadGraphPackageBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const Package*>(context)->BulkBytes(ref);
}

struct GraphCookOut {
    explicit GraphCookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// SoundGraph 타입을 등록한 패키지 정책 Registry 둘(에디터·쿠킹 로드)과 에디터 패키지 하나다.
struct GraphCookScene {
    GraphCookScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator), sourceBulk(allocator),
          profile(allocator), entry(allocator), processor(allocator) {
        ready = RegisterAudioAssetsTypes(registration).IsOk() &&
                RegisterSoundGraphTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x534e44474bull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x534e44474bull, 2}, options);
        if (made && other) {
            editor = Move(made.Value());
            cooked = Move(other.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr &&
                static_cast<bool>(profile.id.TryAssign("Windows"));
    }

    ~GraphCookScene() noexcept {
        package.Reset();
        patchPackage.Reset();
        innerPackage.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext EditorAccess() const noexcept {
        return editor->OwnerAccess();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // 새 에디터 패키지에 SoundGraph 하나를 만든다. finished면 Clip Player의 On Finished를 출력에
    // 잇고, output이 거짓이면 출력 노드를 두지 않는다(컴파일 실패).
    bool Make(uint64 id, bool finished, bool output) noexcept {
        package.Reset();
        asset = GraphCookAssetId(id);
        auto made = NewPackage(*editor, EditorAccess(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<SoundGraph>(EditorAccess(), TypeIdOf<SoundGraph>(),
                                                     package.Handle(), "");
        if (!created) {
            return false;
        }

        graph = created.Value().Handle();
        auto borrowed = editor->ResolveForWrite<SoundGraph>(EditorAccess(), graph);
        if (!borrowed || !borrowed.Value().Get()) {
            return false;
        }

        nodegraph::GraphDocument& document = borrowed.Value().Get().Value()->document;
        Allocator& objectAllocator = document.graphs.GetAllocator();
        document.domain = Intern(SoundGraphDomainName);
        document.mainGraph = GraphCookMainGraph;
        nodegraph::Graph main(objectAllocator);
        main.id = GraphCookMainGraph;
        const auto add = [&](uint64 low, StringView type) noexcept {
            nodegraph::GraphNode node(objectAllocator);
            node.id = Guid{GraphCookNodeHigh, low};
            node.type = Intern(type);
            node.typeSchemaVersion = SoundDocumentNodeVersion;
            return main.nodes.TryPushBack(Move(node)).IsOk();
        };

        const auto connect = [&](uint64 from, StringView fromPin, uint64 to,
                                 StringView toPin) noexcept {
            nodegraph::GraphEdge edge;
            edge.fromNode = Guid{GraphCookNodeHigh, from};
            edge.fromPin = Intern(fromPin);
            edge.toNode = Guid{GraphCookNodeHigh, to};
            edge.toPin = Intern(toPin);
            return main.edges.TryPushBack(edge).IsOk();
        };

        // 노드 id 순(정규 순서): 1 OnPlay, 2 Clip Player, 3 출력. 간선은 (입력 노드, 입력 핀) 순.
        bool ok = add(1, "Sound.OnPlay") && add(2, "Sound.ClipPlayer.Mono") &&
                  (!output || add(3, "Sound.Output.Mono"));
        ok = ok && connect(1, "On Play", 2, "Play");
        if (output) {
            ok = ok && (!finished || connect(2, "On Finished", 3, "On Finished")) &&
                 connect(2, "Out 0", 3, "Out 0");
        }

        return ok && document.graphs.TryPushBack(Move(main)).IsOk();
    }

    template <class S>
    Array<uint8> Save(const S& value) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        if (!lease) {
            return Array<uint8>(allocator);
        }

        auto saved = SaveStructRecord(allocator, *editor, EditorAccess(), lease.Value(), &value);
        return saved ? Move(saved.Value()) : Array<uint8>(allocator);
    }

    // 문서를 비우고 주 그래프 하나(노드·간선은 build가 채운다)로 다시 만든 뒤 정규 순서로 맞춘다.
    template <class Build>
    bool Fill(nodegraph::GraphDocument& document, Build&& build) noexcept {
        Allocator& objectAllocator = document.graphs.GetAllocator();
        document.graphs.Clear();
        document.domain = Intern(SoundGraphDomainName);
        document.mainGraph = GraphCookMainGraph;
        nodegraph::Graph main(objectAllocator);
        main.id = GraphCookMainGraph;
        return build(main, objectAllocator) && document.graphs.TryPushBack(Move(main)).IsOk() &&
               nodegraph::CanonicalizeGraphDocument(document, nullptr, names, allocator).IsOk();
    }

    bool AddNode(nodegraph::Graph& main, Allocator& objectAllocator, uint64 low, StringView type,
                 const Array<uint8>& properties) noexcept {
        nodegraph::GraphNode node(objectAllocator);
        node.id = Guid{GraphCookNodeHigh, low};
        node.type = Intern(type);
        node.typeSchemaVersion = SoundDocumentNodeVersion;
        return node.properties.bytes.TryAppend(properties.View()).IsOk() &&
               main.nodes.TryPushBack(Move(node)).IsOk();
    }

    bool AddEdge(nodegraph::Graph& main, uint64 from, StringView fromPin, uint64 to,
                 StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = Guid{GraphCookNodeHigh, from};
        edge.fromPin = Intern(fromPin);
        edge.toNode = Guid{GraphCookNodeHigh, to};
        edge.toPin = Intern(toPin);
        return main.edges.TryPushBack(edge).IsOk();
    }

    // Sound.Patch 속성(patch, 입력 In·출력 Out — Audio)이다.
    Array<uint8> CallRecord(AssetId target) noexcept {
        Allocator& objectAllocator = editor->ObjectAllocator();
        SoundPatchProperties properties(objectAllocator);
        properties.patch = target.value;
        SoundPatchPin in(objectAllocator);
        SoundPatchPin out(objectAllocator);
        in.type = static_cast<int32>(SoundPinType::Audio);
        out.type = static_cast<int32>(SoundPinType::Audio);
        const bool ok = in.name.TryAssign("In").IsOk() && out.name.TryAssign("Out").IsOk() &&
                        properties.inputs.TryPushBack(Move(in)).IsOk() &&
                        properties.outputs.TryPushBack(Move(out)).IsOk();
        return ok ? Save(properties) : Array<uint8>(allocator);
    }

    Array<uint8> NameRecord(StringView name, bool input) noexcept {
        Allocator& objectAllocator = editor->ObjectAllocator();
        if (input) {
            SoundGraphInputProperties properties(objectAllocator);
            return properties.name.TryAssign(name) ? Save(properties) : Array<uint8>(allocator);
        }

        SoundGraphOutputProperties properties(objectAllocator);
        return properties.name.TryAssign(name) ? Save(properties) : Array<uint8>(allocator);
    }

    // 새 에디터 패키지에 SoundGraphPatch 하나를 만든다(문서는 SetPatch가 채운다).
    bool MakePatch(uint64 id) noexcept {
        return NewPatch(id, patchPackage, patch, patchAsset);
    }

    // 중첩 시험의 안쪽 Patch다(문서는 SetPatch(…, inner)가 채운다).
    bool MakeInner(uint64 id) noexcept {
        return NewPatch(id, innerPackage, inner, innerAsset);
    }

    bool NewPatch(uint64 id, RootRef<Package>& owner, ObjectHandle& object,
                  AssetId& target) noexcept {
        owner.Reset();
        target = GraphCookAssetId(id);
        auto made = NewPackage(*editor, EditorAccess(), target, PackageKind::Editor);
        if (!made) {
            return false;
        }

        owner = Move(made.Value());
        auto created = editor->NewObject<SoundGraphPatch>(
            EditorAccess(), TypeIdOf<SoundGraphPatch>(), owner.Handle(), "");
        if (!created) {
            return false;
        }

        object = created.Value().Handle();
        return true;
    }

    // Patch 문서: 1 In(Audio 입력) → 2 Gain(Gain = gain) → 3 Out(Audio 출력). calls의 Patch를
    // 부르는 호출 노드(4부터, 핀 없음)도 둔다(Build 의존 hook 시험).
    bool SetPatch(float gain, Span<const AssetId> calls = {},
                  ObjectHandle target = ObjectHandle{}) noexcept {
        auto borrowed = editor->ResolveForWrite<SoundGraphPatch>(EditorAccess(),
                                                                 target.IsNull() ? patch : target);
        if (!borrowed || !borrowed.Value().Get()) {
            return false;
        }

        SoundPinValue value(editor->ObjectAllocator());
        value.floatValue = gain;
        const Array<uint8> gainBytes = Save(value);
        const Array<uint8> none(allocator);
        SoundPatchProperties bare(editor->ObjectAllocator());
        return Fill(
            borrowed.Value().Get().Value()->document,
            [&](nodegraph::Graph& main, Allocator& objectAllocator) noexcept {
                bool ok = AddNode(main, objectAllocator, 1, "Sound.Input.Audio",
                                  NameRecord("In", true)) &&
                          AddNode(main, objectAllocator, 2, "Sound.Gain", none) &&
                          AddNode(main, objectAllocator, 3, "Sound.ValueOutput.Audio",
                                  NameRecord("Out", false)) &&
                          AddEdge(main, 1, "Value", 2, "In") && AddEdge(main, 2, "Out", 3, "Value");
                for (usize index = 0; ok && index < calls.Size(); ++index) {
                    bare.patch = calls[index].value;
                    ok = AddNode(main, objectAllocator, 4 + index, "Sound.Patch", Save(bare));
                }

                nodegraph::PinValueEntry entry(objectAllocator);
                entry.pin = Intern("Gain");
                return ok && !gainBytes.IsEmpty() &&
                       entry.value.bytes.TryAppend(gainBytes.View()).IsOk() &&
                       main.nodes[1].inputDefaults.TryPushBack(Move(entry)).IsOk();
            });
    }

    // 새 에디터 패키지의 SoundGraph가 Patch를 부른다: 1 OnPlay → 2 Clip Player → 3 Patch(In → Out)
    // → 4 출력, Player On Finished → 출력.
    bool MakePatched(uint64 id) noexcept {
        if (!Make(id, true, true)) {
            return false;
        }

        auto borrowed = editor->ResolveForWrite<SoundGraph>(EditorAccess(), graph);
        if (!borrowed || !borrowed.Value().Get()) {
            return false;
        }

        const Array<uint8> none(allocator);
        const Array<uint8> call = CallRecord(patchAsset);
        return !call.IsEmpty() &&
               Fill(borrowed.Value().Get().Value()->document,
                    [&](nodegraph::Graph& main, Allocator& objectAllocator) noexcept {
                        return AddNode(main, objectAllocator, 1, "Sound.OnPlay", none) &&
                               AddNode(main, objectAllocator, 2, "Sound.ClipPlayer.Mono", none) &&
                               AddNode(main, objectAllocator, 3, "Sound.Patch", call) &&
                               AddNode(main, objectAllocator, 4, "Sound.Output.Mono", none) &&
                               AddEdge(main, 1, "On Play", 2, "Play") &&
                               AddEdge(main, 2, "Out 0", 3, "In") &&
                               AddEdge(main, 3, "Out", 4, "Out 0") &&
                               AddEdge(main, 2, "On Finished", 4, "On Finished");
                    });
    }

    Result<void> Cook(GraphCookOut& out, CookDependencyOpener* opener = nullptr) noexcept {
        entry.id = asset;
        CookContext context;
        context.dependencies = opener;
        context.allocator = &allocator;
        context.registry = editor.Get();
        context.access = EditorAccess();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &sourceBulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return processor.Cook(context);
    }

    // 쿠킹 패키지를 쿠킹 Registry로 올려 대표 SoundGraph의 프로그램 byte를 올린다.
    bool LoadProgram(Span<const uint8> bytes, Array<uint8>& program) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes)) {
            return false;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *cooked, types,
                                                         cooked->OwnerAccess(), options);
        if (!made || !made.Value()->Prepare(Move(copy), nullptr)) {
            return false;
        }

        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return false;
        }

        auto child = cooked->FindChild(cooked->OwnerAccess(), handles[0], "");
        auto owner = cooked->Resolve<Package>(cooked->OwnerAccess(), handles[0]);
        if (!child || !owner || !owner.Value().Get()) {
            return false;
        }

        auto borrowed = cooked->ResolveForWrite<SoundGraph>(cooked->OwnerAccess(), child.Value());
        if (!borrowed || !borrowed.Value().Get()) {
            return false;
        }

        SoundGraph& loaded = *borrowed.Value().Get().Value();
        const Package* source = owner.Value().Get().Value();
        return loaded.LoadProgram(allocator, &ReadGraphPackageBulk, const_cast<Package*>(source)) &&
               program.TryAppend(loaded.ProgramBytes()).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> package;
    RootRef<Package> patchPackage;
    RootRef<Package> innerPackage;
    ObjectHandle graph{};
    ObjectHandle patch{};
    AssetId patchAsset{};
    ObjectHandle inner{};
    AssetId innerAsset{};
    AssetId asset{};
    MemoryBulkSource sourceBulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    SoundGraphCookProcessor processor;
    bool ready = false;
};

// 이미 연 패키지를 돌려주는 의존 열기다(그 밖 id는 NotFound).
class PatchOpener final : public CookDependencyOpener {
public:
    static constexpr uint32 MaxEntries = 3;

    PatchOpener(AssetId asset, ObjectHandle package) noexcept {
        Add(asset, package);
    }

    void Add(AssetId asset, ObjectHandle package) noexcept {
        if (count_ < MaxEntries) {
            assets_[count_] = asset;
            packages_[count_++] = package;
        }
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        (void)failure;
        ++opened;
        for (uint32 index = 0; index < count_; ++index) {
            if (assets_[index] == id) {
                return Result<ObjectHandle>::Success(packages_[index]);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    uint32 opened = 0;

private:
    AssetId assets_[MaxEntries] = {};
    ObjectHandle packages_[MaxEntries] = {};
    uint32 count_ = 0;
};

bool HasWarning(const GraphCookOut& out, AssetDiagnosticCode code) noexcept {
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.code == code && warning.warning) {
            return true;
        }
    }

    return false;
}

} // namespace

// 쿠킹 패키지에 문서를 다시 컴파일한 프로그램이 실리고(로드 뒤 읽힌다), 경고가 없다.
TEST(SoundGraphCook_WritesProgram) {
    GraphCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(1, true, true));
    GraphCookOut out(scene.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(out.warnings.IsEmpty());
    Array<uint8> program(scene.allocator);
    REQUIRE(scene.LoadProgram(out.sink.Bytes(), program));
    auto read = ReadSoundGraphProgram(program.View(), Span<const SharedPtr<const SoundPcm>>{},
                                      scene.allocator);
    REQUIRE(read);
    CHECK(read.Value()->Nodes().Size() == 1);
    CHECK(read.Value()->FinishedSlot() != NoSoundSlot);
}

// oneShot인데 OnFinished가 이어지지 않으면 SoundGraphNoFinish 경고다(쿠킹은 성공). loop 그래프
// (oneShot 거짓)는 경고하지 않는다.
TEST(SoundGraphCook_WarnsWithoutFinish) {
    GraphCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(2, false, true));
    GraphCookOut out(scene.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(HasWarning(out, AssetDiagnosticCode::SoundGraphNoFinish));

    {
        auto borrowed =
            scene.editor->ResolveForWrite<SoundGraph>(scene.EditorAccess(), scene.graph);
        REQUIRE(borrowed && borrowed.Value().Get());
        borrowed.Value().Get().Value()->oneShot = false;
    }

    GraphCookOut loop(scene.allocator);
    REQUIRE(scene.Cook(loop));
    CHECK(loop.warnings.IsEmpty());
}

// 컴파일 실패(출력 노드 없음)는 SoundGraphCompileFailed, detail = MissingOutput이고 에디터 객체의
// program은 그대로다.
TEST(SoundGraphCook_ReportsCompileFailure) {
    GraphCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(3, true, false));
    GraphCookOut out(scene.allocator);
    auto cooked = scene.Cook(out);
    CHECK(!cooked && cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(out.failure.code == AssetDiagnosticCode::SoundGraphCompileFailed);
    CHECK(out.failure.detail == static_cast<uint64>(SoundGraphDiagnosticCode::MissingOutput));
    auto borrowed = scene.editor->Resolve<SoundGraph>(scene.EditorAccess(), scene.graph);
    REQUIRE(borrowed && borrowed.Value().Get());
    CHECK(borrowed.Value().Get().Value()->program.IsEmpty());
}

// Patch 공급(AU10f9a — 3.57.46절): 처리기는 문서가 부르는 Patch를 의존 열기로 모아 컴파일한다
// (Patch 안 Gain이 프로그램에 든다). Patch를 고치면 프로그램 byte가 바뀐다. 의존 열기가 없으면
// 컴파일 실패 MissingPatch다(조용히 무음이 되지 않는다).
TEST(SoundGraphCook_GathersPatches) {
    GraphCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakePatch(10));
    REQUIRE(scene.SetPatch(0.5f));
    REQUIRE(scene.MakePatched(11));
    PatchOpener opener(scene.patchAsset, scene.patchPackage.Handle());
    GraphCookOut out(scene.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(out.warnings.IsEmpty());
    CHECK(opener.opened == 1);
    Array<uint8> program(scene.allocator);
    REQUIRE(scene.LoadProgram(out.sink.Bytes(), program));
    auto read = ReadSoundGraphProgram(program.View(), Span<const SharedPtr<const SoundPcm>>{},
                                      scene.allocator);
    REQUIRE(read);
    bool gain = false;
    for (const SoundGraphNodeRecord& node : read.Value()->Nodes()) {
        gain = gain || node.type->id == "Sound.Gain";
    }

    CHECK(gain);

    REQUIRE(scene.SetPatch(0.25f));
    GraphCookOut changed(scene.allocator);
    REQUIRE(scene.Cook(changed, &opener));
    Array<uint8> other(scene.allocator);
    REQUIRE(scene.LoadProgram(changed.sink.Bytes(), other));
    bool same = program.Size() == other.Size();
    for (usize index = 0; same && index < program.Size(); ++index) {
        same = program[index] == other[index];
    }

    CHECK(!same);

    GraphCookOut missing(scene.allocator);
    auto failed = scene.Cook(missing);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(missing.failure.code == AssetDiagnosticCode::SoundGraphCompileFailed);
    CHECK(missing.failure.detail == static_cast<uint64>(SoundGraphDiagnosticCode::MissingPatch));
}

// Build 의존 hook: SoundGraph는 문서가 부르는 Patch를, SoundGraphPatch는 자기 문서가 부르는
// Patch(중첩 — 자기 참조는 뺀다)를 보고한다. 바깥 그래프의 hook은 중첩 Patch를 보고하지 않는다
// (Build 의존은 전이로 닫힌다).
TEST(SoundGraphCook_PatchBuildDependencies) {
    GraphCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakePatch(20));
    const AssetId inner = GraphCookAssetId(22);
    const AssetId calls[] = {inner, scene.patchAsset, inner};
    REQUIRE(scene.SetPatch(1.0f, Span<const AssetId>(calls)));
    REQUIRE(scene.MakePatched(21));
    AssetTypeHookTable hooks(scene.allocator, scene.types);
    Array<AssetTypeHookRegistration> tokens(scene.allocator);
    REQUIRE(RegisterSoundGraphAssetHooks(hooks, tokens));

    AssetDependencySink graphSink(scene.allocator);
    REQUIRE(hooks.CollectBuildDependencies(*scene.editor, scene.EditorAccess(), scene.graph,
                                           TypeIdOf<SoundGraph>(), scene.asset, graphSink));
    REQUIRE(graphSink.Dependencies().Size() == 1);
    CHECK(graphSink.Dependencies()[0].asset == scene.patchAsset);

    AssetDependencySink patchSink(scene.allocator);
    REQUIRE(hooks.CollectBuildDependencies(*scene.editor, scene.EditorAccess(), scene.patch,
                                           TypeIdOf<SoundGraphPatch>(), scene.patchAsset,
                                           patchSink));
    REQUIRE(patchSink.Dependencies().Size() == 1);
    CHECK(patchSink.Dependencies()[0].asset == inner);
}

// 중첩 Gather(리뷰 반영): 바깥 Patch가 부르는 안쪽 Patch도 연다(에셋마다 한 번 — 바깥이 안쪽을 두
// 번 불러도 열기 둘). 열리지만 Patch가 아닌 에셋(SoundGraph)은 건너뛰어 컴파일이 MissingPatch로
// 진단한다(Gather 오류가 아니다).
TEST(SoundGraphCook_GathersNestedPatches) {
    GraphCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeInner(40));
    REQUIRE(scene.SetPatch(0.5f, {}, scene.inner));
    REQUIRE(scene.MakePatch(41));
    const AssetId twice[] = {scene.innerAsset, scene.innerAsset};
    REQUIRE(scene.SetPatch(0.5f, Span<const AssetId>(twice)));
    REQUIRE(scene.MakePatched(42));
    PatchOpener opener(scene.patchAsset, scene.patchPackage.Handle());
    opener.Add(scene.innerAsset, scene.innerPackage.Handle());
    GraphCookOut out(scene.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(opener.opened == 2);

    const AssetId graphs[] = {scene.asset};
    REQUIRE(scene.SetPatch(0.5f, Span<const AssetId>(graphs)));
    PatchOpener other(scene.patchAsset, scene.patchPackage.Handle());
    other.Add(scene.asset, scene.package.Handle());
    GraphCookOut skipped(scene.allocator);
    auto failed = scene.Cook(skipped, &other);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(other.opened == 2);
    CHECK(skipped.failure.code == AssetDiagnosticCode::SoundGraphCompileFailed);
    CHECK(skipped.failure.detail == static_cast<uint64>(SoundGraphDiagnosticCode::MissingPatch));
}

} // namespace sound_graph_cook_tests_file
