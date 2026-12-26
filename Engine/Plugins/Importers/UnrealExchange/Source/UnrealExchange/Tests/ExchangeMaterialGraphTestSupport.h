#pragma once

#include "ExchangeMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Material/MaterialModule.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>
#include <UnrealExchange/ExchangeMaterialSettings.h>

// 머티리얼 그래프 변환 시험의 도우미다(Docs/Design/UnrealExchange 8.7절): 노드 등록부가 있는 환경,
// 편집한 교환 에셋의 번역 결과, 결과 그래프에서 노드·연결·경고 찾기.
namespace rocks::exchange_material_test {

using namespace rocks::exchange_test;

inline constexpr StringView GoldenMaterialPath = "/Game/RxGolden/M_Golden.M_Golden";

// Material 타입·Name pool을 가진 Registry와 그 pool의 노드 등록부(쿠킹 MaterialCookCatalog와 같은
// 구성 — Material·Function domain schema와 엔진 노드)다.
struct GraphEnv {
    explicit GraphEnv(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          objects(allocator, types, ContextId{0x4d47ull, 1}, Options(names)),
          access(objects.OwnerAccess()), registry(allocator, names), nodes(allocator),
          schema(material::MaterialGraphKind::Material, nodes, names, allocator),
          functionSchema(material::MaterialGraphKind::Function, nodes, names, allocator) {
        ready = static_cast<bool>(RegisterMaterialTypes(modules)) && registry.Initialize() &&
                schema.Ready() && functionSchema.Ready() &&
                registry.RegisterSchema(schema, ModuleLease()) &&
                registry.RegisterSchema(functionSchema, ModuleLease()) &&
                nodes.RegisterGroups(registry, schema, material::BuiltinMaterialNodeGroups(),
                                     ModuleLease()) &&
                nodes.RegisterGroups(registry, functionSchema,
                                     material::BuiltinMaterialNodeGroups(), ModuleLease());
    }

    ~GraphEnv() {
        CHECK(objects.Shutdown(access));
        CHECK(names.Shutdown());
        CHECK(modules.Unregister());
        CHECK(types.Shutdown());
    }

    static RegistryOptions Options(NamePool& pool) noexcept {
        (void)pool.Initialize();
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    ObjectRegistry objects;
    ObjectAccessContext access;
    nodegraph::NodeTypeRegistry registry;
    material::MaterialNodeCatalog nodes;
    material::MaterialGraphSchema schema;
    material::MaterialGraphSchema functionSchema;
    bool ready = false;
};

inline bool OpenFixture(Allocator& allocator, StringView fixture, ExchangeBundle& bundle) noexcept {
    StringBuilder<512> directory(allocator);
    ExchangeDiagnostics diagnostics(allocator);
    return FixtureSourcePath(fixture, directory) &&
           ReadExchangeBundle(platform::PhysicalFileSystem(), directory.View(), {}, bundle,
                              diagnostics);
}

// 편집한 사본 하나의 설정·그래프 번역 결과다.
struct Attempt {
    explicit Attempt(Allocator& allocator) noexcept
        : edited(allocator), usage(allocator), document(allocator), layout(allocator),
          warnings(allocator) {
    }

    EditedAsset edited;
    material::MaterialTraitsDesc traits;
    material::VertexInputUsage usage;
    MaterialPreviewSettings preview;
    nodegraph::GraphDocument document;
    nodegraph::GraphDocumentLayout layout;
    Array<ExchangeSettingWarning> warnings;
    ExchangeMaterialFailure failure;
    ErrorCode error = ErrorCode::None;
    bool prepared = false;
};

// 도달 판정의 번역 대상이다(UE 기본 대상 하나 — 시험은 형식 정의를 읽지 않는다).
inline const material::MaterialTranslationTarget DefaultTargets[] = {
    material::MaterialTranslationTarget{}};

// 판정 대상 공급이다(state = Span<const MaterialTranslationTarget>*).
inline Result<void> CopyTargets(void* state,
                                Array<material::MaterialTranslationTarget>& out) noexcept {
    for (const material::MaterialTranslationTarget& target :
         *static_cast<const Span<const material::MaterialTranslationTarget>*>(state)) {
        if (auto pushed = out.TryPushBack(target); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

inline void Run(GraphEnv& env, Allocator& allocator, const ExchangeAsset& base,
                Span<const JsonEdit> edits, Attempt& attempt,
                Span<const material::MaterialTranslationTarget> targets = DefaultTargets,
                bool substrate = false, bool* substrateMode = nullptr) noexcept {
    attempt.prepared = Edit(allocator, base, {}, edits, attempt.edited);
    if (!attempt.prepared) {
        return;
    }

    ExchangeMaterialSettingsInput settings;
    settings.asset = &attempt.edited.asset;
    settings.registry = &env.objects;
    settings.access = env.access;
    Array<ExchangeSettingWarning> settingWarnings(allocator);
    ExchangeMaterialFailure settingFailure;
    REQUIRE(TranslateExchangeMaterialSettings(settings, attempt.traits, attempt.usage,
                                              attempt.preview, settingWarnings, settingFailure));
    ExchangeMaterialGraphInput input;
    input.asset = &attempt.edited.asset;
    input.traits = &attempt.traits;
    input.nodeTypes = &env.registry;
    input.catalog = &env.nodes;
    input.registry = &env.objects;
    input.access = env.access;
    input.allocator = &allocator;
    input.loadTargets = &CopyTargets;
    input.targetState = &targets;
    input.substrate = substrate;
    input.substrateMode = substrateMode;
    auto translated = TranslateExchangeMaterialGraph(input, attempt.document, attempt.layout,
                                                     attempt.warnings, attempt.failure);
    attempt.error = translated ? ErrorCode::None : translated.Error();
}

// 함수 그래프·참조가 있는 번역이다(UX4b1b3a). 함수면 설정 번역 없이 기본 traits다.
inline void RunWith(GraphEnv& env, Allocator& allocator, const ExchangeAsset& base,
                    Span<const JsonEdit> edits, Attempt& attempt,
                    const OrderedMap<String, AssetId>* references, bool function, bool shared,
                    Span<const ExchangeFunctionParameter> functionParameters = {}) noexcept {
    attempt.prepared = Edit(allocator, base, {}, edits, attempt.edited);
    if (!attempt.prepared) {
        return;
    }

    if (!function) {
        ExchangeMaterialSettingsInput settings;
        settings.asset = &attempt.edited.asset;
        settings.registry = &env.objects;
        settings.access = env.access;
        Array<ExchangeSettingWarning> settingWarnings(allocator);
        ExchangeMaterialFailure settingFailure;
        REQUIRE(TranslateExchangeMaterialSettings(settings, attempt.traits, attempt.usage,
                                                  attempt.preview, settingWarnings,
                                                  settingFailure));
    }

    Span<const material::MaterialTranslationTarget> targets = DefaultTargets;
    ExchangeMaterialGraphInput input;
    input.asset = &attempt.edited.asset;
    input.traits = &attempt.traits;
    input.nodeTypes = &env.registry;
    input.catalog = &env.nodes;
    input.registry = &env.objects;
    input.access = env.access;
    input.references = references;
    input.allocator = &allocator;
    input.loadTargets = &CopyTargets;
    input.targetState = &targets;
    input.function = function;
    input.sharedParameters = shared;
    input.functionParameters = functionParameters;
    auto translated = TranslateExchangeMaterialGraph(input, attempt.document, attempt.layout,
                                                     attempt.warnings, attempt.failure);
    attempt.error = translated ? ErrorCode::None : translated.Error();
}

inline const nodegraph::Graph& Main(const Attempt& attempt) noexcept {
    return attempt.document.graphs[0];
}

// type 노드 수다.
inline usize CountType(GraphEnv& env, const Attempt& attempt, StringView type) noexcept {
    auto name = env.names.TryFind(type);
    usize count = 0;
    for (const nodegraph::GraphNode& node : Main(attempt).nodes) {
        count += name && node.type == name.Value() ? 1 : 0;
    }

    return count;
}

inline const nodegraph::GraphNode* FindType(GraphEnv& env, const Attempt& attempt, StringView type,
                                            usize skip = 0) noexcept {
    auto name = env.names.TryFind(type);
    for (const nodegraph::GraphNode& node : Main(attempt).nodes) {
        if (name && node.type == name.Value()) {
            if (skip == 0) {
                return &node;
            }

            --skip;
        }
    }

    return nullptr;
}

// from 노드의 fromPin → to 노드의 toPin 간선이 있는가.
inline bool HasEdge(GraphEnv& env, const Attempt& attempt, const nodegraph::GraphNode* from,
                    StringView fromPin, const nodegraph::GraphNode* to, StringView toPin) noexcept {
    auto fromName = env.names.TryFind(fromPin);
    auto toName = env.names.TryFind(toPin);
    if (from == nullptr || to == nullptr || !fromName || !toName) {
        return false;
    }

    for (const nodegraph::GraphEdge& edge : Main(attempt).edges) {
        if (edge.fromNode == from->id && edge.fromPin == fromName.Value() &&
            edge.toNode == to->id && edge.toPin == toName.Value()) {
            return true;
        }
    }

    return false;
}

// to 노드의 toPin으로 들어오는 연결이 있는가.
inline bool HasEdgeInto(GraphEnv& env, const Attempt& attempt, const nodegraph::GraphNode* to,
                        StringView toPin) noexcept {
    auto toName = env.names.TryFind(toPin);
    if (to == nullptr || !toName) {
        return false;
    }

    for (const nodegraph::GraphEdge& edge : Main(attempt).edges) {
        if (edge.toNode == to->id && edge.toPin == toName.Value()) {
            return true;
        }
    }

    return false;
}

inline usize CountWarningKey(const Attempt& attempt, AssetDiagnosticCode code,
                             StringView key) noexcept {
    usize count = 0;
    for (const ExchangeSettingWarning& warning : attempt.warnings) {
        count += warning.code == code && warning.key == key ? 1 : 0;
    }

    return count;
}

inline usize CountWarnings(const Attempt& attempt, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const ExchangeSettingWarning& warning : attempt.warnings) {
        count += warning.code == code ? 1 : 0;
    }

    return count;
}

inline bool Rejected(const Attempt& attempt, AssetDiagnosticCode code, ErrorCode error,
                     uint64 detail) noexcept {
    return attempt.prepared && attempt.error == error && attempt.failure.code == code &&
           attempt.failure.detail == detail;
}

inline bool SchemaClean(GraphEnv& env, Allocator& allocator, const Attempt& attempt) noexcept {
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    const nodegraph::GraphReadView view(attempt.document, env.registry);
    if (!env.schema.Validate(view, diagnostics)) {
        return false;
    }

    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::exchange_material_test
