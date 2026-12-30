#pragma once

#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <PlumeCook/PlumeScriptSourceImporter.h>
#include <PlumeSchema/PlumeSchemaModule.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Plume 스크립트 원본 임포터 시험 지원이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.14-Pu4fTests.ko.md PU4f1a): 실패를 주입할 수 있는 타입·이름 pool·Registry 환경, 출력·실패를
// 모으는 가짜 임포트 문맥, 시험 모듈 그래프를 `rocks.graph-document` 텍스트로 쓰는 도움 함수.
// 그래프 조립은 Plume 시험 fixture(PlumeTestFixtures — ScriptEnv·ScriptDoc)를 쓴다.
namespace rocks::plume_cook_test {

inline constexpr ContextId SourceRegistryContext{0x504c434f4f4b5352ull, 1};
// 시험 에셋 id의 상위 값이다(하위 값은 시험마다 다르다).
inline constexpr uint64 SourceAssetIdHigh = 0x504c434f4f4b4153ull;
// 시험 모듈 그래프의 노드·간선 수다(맵 입력·MapGet·Mul·Add·MapSet·출력).
inline constexpr usize SourceModuleNodes = 6;
inline constexpr usize SourceModuleEdges = 8;
// 배치 시험 값이다(노드 i의 x = i × 간격, y = 고정 값).
inline constexpr float SourceLayoutStep = 100.0f;
inline constexpr float SourceLayoutY = -20.0f;

inline AssetId SourceAssetId(uint64 low) noexcept {
    return AssetId{Guid{SourceAssetIdHigh, low}};
}

// allocator는 실패를 주입할 수 있다(failing — 기본은 실패 없음). 이름 pool·타입·Registry가 모두
// 쓴다. roots는 가져온 대표 에셋을 붙잡는다(재가져오기 시험이 같은 handle을 다시 준다).
struct SourceEnv {
    SourceEnv() noexcept
        : failing(system), allocator(failing), names(allocator), types(allocator),
          registration(types, allocator),
          ready(names.Initialize().IsOk() && RegisterPlumeTypes(registration).IsOk() &&
                RegisterPlumeSchemaTypes(registration).IsOk()),
          objects(allocator, types, SourceRegistryContext, Options(names)), roots(allocator) {
    }

    ~SourceEnv() noexcept {
        roots.Clear();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
    }

    static RegistryOptions Options(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    // handle의 T 값을 빌려 fn(T&)를 부른다. 빌리지 못하면 거짓이다.
    template <class T, class Fn>
    bool With(ObjectHandle handle, Fn&& fn) noexcept {
        auto borrowed = objects.ResolveForWrite<T>(objects.OwnerAccess(), handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        fn(*value.Value());
        return true;
    }

    // 에셋 asset의 버전 목록 첫 원소다(없으면 null).
    ObjectHandle FirstVersion(ObjectHandle asset) noexcept {
        ObjectHandle version{};
        (void)With<PlumeScript>(asset, [&](PlumeScript& script) noexcept {
            if (script.versions.Size() > 0) {
                version = script.versions[0];
            }
        });
        return version;
    }

    SystemAllocator system;
    test::NFailAllocator failing;
    Allocator& allocator;
    NamePool names;
    TypeRegistry types;
    ModuleRegistration registration;
    bool ready = false;
    ObjectRegistry objects;
    Array<RootRef<Asset>> roots;
};

// 가짜 임포트 문맥이다. 새 가져오기는 Output이 새 PlumeScript를(roots가 붙잡는다), 재가져오기는
// existing을 준다. 단일 구성원이고 MemberAsset(0)이 asset이다. path는 원본 경로 표기다(엔진 원본은
// Engine 폴더 상대 경로).
class SourceImportContext final : public AssetImportContext {
public:
    SourceImportContext(ObjectRegistry& objects, Array<RootRef<Asset>>& roots, StringView text,
                        AssetId asset, ObjectHandle existing = {},
                        StringView path = "Test.rplumescript") noexcept
        : objects_(&objects), roots_(&roots), access_(objects.OwnerAccess()),
          source_{DefaultImportSourceRole, path,
                  Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount())},
          asset_(asset), existing_(existing) {
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return Span<const AssetImportSource>(&source_, 1);
    }

    const void* Options() const noexcept override {
        return nullptr;
    }

    bool IsReimport() const noexcept override {
        return !existing_.IsNull();
    }

    ObjectRegistry& Registry() noexcept override {
        return *objects_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override {
        if (!key.IsEmpty() || !output.IsNull()) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        if (!existing_.IsNull()) {
            output = existing_;
            return Result<ObjectHandle>::Success(output);
        }

        auto made = objects_->NewObject<Asset>(access_, type);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        output = made.Value().Handle();
        if (auto pushed = roots_->TryPushBack(Move(made.Value())); !pushed) {
            return Result<ObjectHandle>::Failure(pushed.Error());
        }

        return Result<ObjectHandle>::Success(output);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::Unsupported);
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        failCode = code;
        failError = error;
        failDetail = detail;
        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize index) const noexcept override {
        return index == 0 ? asset_ : AssetId{};
    }

    ObjectHandle output{};
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    ErrorCode failError = ErrorCode::None;
    uint64 failDetail = 0;

private:
    ObjectRegistry* objects_;
    Array<RootRef<Asset>>* roots_;
    ObjectAccessContext access_;
    AssetImportSource source_;
    AssetId asset_;
    ObjectHandle existing_;
};

// 시험 모듈 그래프의 모양이다.
struct SourceGraphShape {
    // 출력 노드 역할이다.
    PlumeScriptRole outputRole = PlumeScriptRole::Module;
    // 꺼지지 않은 출력 노드 수(0·1·2)다.
    usize outputs = 1;
    // 꺼진 출력 노드를 하나 더 둔다(Plume.Output은 끄기가 없어 GI13).
    bool disabledOutput = false;
    // 노드·간선 배열을 거꾸로 둔다(정규 순서 시험).
    bool reversed = false;
    // 노드마다 배치를 쓴다.
    bool layout = false;
};

// Particles.Age += Module.Accel × Engine.DeltaTime 모듈 그래프를 `rocks.graph-document` JSON으로
// 쓴다(PlumeCompiler 시험 환경으로 조립 — 텍스트는 이름 pool과 무관하다).
inline String SourceGraphText(Allocator& allocator, const SourceGraphShape& shape) noexcept {
    plume_compiler_test::ScriptEnv env;
    plume_compiler_test::ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet(
        {{"Module.Accel", "float"}, {"Particles.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid mul = doc.Op("Numeric::Mul");
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Module.Accel", mul, "A");
    doc.Connect(get, "Engine.DeltaTime", mul, "B");
    doc.Connect(get, "Particles.Age", add, "A");
    doc.Connect(mul, "Result", add, "B");
    doc.Connect(add, "Result", set, "Particles.Age");
    // 모듈 출력은 맵 Dest를, 함수·동적 입력 출력은 핀 목록의 Sum을 받는다.
    const bool module = shape.outputRole == PlumeScriptRole::Module;
    for (usize index = 0; index < shape.outputs; ++index) {
        const Guid output =
            module ? doc.Output(shape.outputRole)
                   : plume_compiler_test::FunctionOutput(doc, shape.outputRole, {{"Sum", "float"}});
        if (index == 0 && module) {
            doc.Connect(set, "Dest", output, "Source");
        } else if (index == 0) {
            doc.Connect(add, "Result", output, "Sum");
        }
    }

    if (shape.disabledOutput) {
        const Guid disabled = doc.Output(shape.outputRole);
        doc.Find(disabled).enableState = nodegraph::NodeEnableState::Disabled;
    }

    nodegraph::GraphDocumentLayout layout(env.allocator);
    if (shape.layout) {
        nodegraph::GraphLayout graph(env.allocator);
        graph.graph = plume_compiler_test::ScriptMainGraphId;
        for (usize index = 0; index < doc.Main().nodes.Size(); ++index) {
            nodegraph::NodeLayout node(env.allocator);
            node.node = doc.Main().nodes[index].id;
            node.position.x = SourceLayoutStep * static_cast<float>(index);
            node.position.y = SourceLayoutY;
            plume_compiler_test::Need(graph.nodes.TryPushBack(Move(node)).IsOk(), "layout failed");
        }

        plume_compiler_test::Need(layout.graphs.TryPushBack(Move(graph)).IsOk(), "layout failed");
    }

    if (shape.reversed) {
        Array<nodegraph::GraphNode> nodes(env.allocator);
        Array<nodegraph::GraphEdge> edges(env.allocator);
        for (usize index = doc.Main().nodes.Size(); index > 0; --index) {
            plume_compiler_test::Need(nodes.TryPushBack(Move(doc.Main().nodes[index - 1])).IsOk(),
                                      "reverse failed");
        }

        for (usize index = doc.Main().edges.Size(); index > 0; --index) {
            plume_compiler_test::Need(edges.TryPushBack(doc.Main().edges[index - 1]).IsOk(),
                                      "reverse failed");
        }

        doc.Main().nodes = Move(nodes);
        doc.Main().edges = Move(edges);
    }

    StringBuilder<> text(env.allocator);
    nodegraph::GraphTextContext context(env.allocator, env.names, env.objects,
                                        env.objects.OwnerAccess());
    plume_compiler_test::Need(nodegraph::WriteGraphDocumentJson(
                                  context, doc.document, shape.layout ? &layout : nullptr, {}, text)
                                  .IsOk(),
                              "graph text failed");
    String out(allocator);
    plume_compiler_test::Need(out.TryAssign(text.View()).IsOk(), "graph text copy failed");
    return out;
}

// 조각을 차례로 이은 원본 텍스트다.
inline String SourceJoin(Allocator& allocator, std::initializer_list<StringView> parts) noexcept {
    String out(allocator);
    for (const StringView part : parts) {
        plume_compiler_test::Need(out.TryAppend(part).IsOk(), "source text failed");
    }

    return out;
}

// text에서 처음 from을 to로 바꾼 글이다(from이 없으면 시험 실패 — 빈 글).
inline String SourceReplace(Allocator& allocator, StringView text, StringView from,
                            StringView to) noexcept {
    String out(allocator);
    for (usize at = 0; at + from.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, from.ByteCount()) == from) {
            plume_compiler_test::Need(
                out.TryAssign(StringView(text.Data(), at)).IsOk() && out.TryAppend(to).IsOk() &&
                    out.TryAppend(StringView(text.Data() + at + from.ByteCount(),
                                             text.ByteCount() - at - from.ByteCount()))
                        .IsOk(),
                "source replace failed");
            return out;
        }
    }

    const bool replaced = false;
    CHECK(replaced);
    return out;
}

} // namespace rocks::plume_cook_test
