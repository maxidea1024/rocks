#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <TestSupport/Test.h>

// AU10f4a SoundGraph 쿠킹 처리기 시험이다(Docs/Design/AudioSystem 3.57.18절): 문서를 다시 컴파일해
// program bulk를 쿠킹 패키지에 싣고(로드 뒤 같은 프로그램), oneShot인데 OnFinished가 없으면 경고,
// 컴파일 실패는 SoundGraphCompileFailed(detail = 첫 오류 코드)다.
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

    Result<void> Cook(GraphCookOut& out) noexcept {
        entry.id = asset;
        CookContext context;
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
    ObjectHandle graph{};
    AssetId asset{};
    MemoryBulkSource sourceBulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    SoundGraphCookProcessor processor;
    bool ready = false;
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

} // namespace sound_graph_cook_tests_file
