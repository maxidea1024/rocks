#pragma once

#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeScriptResolver.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>

// PU4c 호출 시험 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.8절). 시험
// 해석기(자산 id → 문서 표), 호출 노드·피호출 출력 노드·노출 입력 노드 조립.
namespace rocks::plume_compiler_test {

inline constexpr uint64 CallScriptIdHigh = 0x504c554d4543414cull;
// 시험 해석기가 등록 차례로 주는 노출 판 id 상위 값이다(9.8.6절 해석기 판).
inline constexpr uint64 CallScriptVersionHigh = 0x504c554d45564552ull;

// 시험 스크립트 자산 id다.
inline AssetId CallScriptId(uint64 index) noexcept {
    return AssetId{Guid{CallScriptIdHigh, index}};
}

// 문서 표 해석기다. outOfMemory면 모든 해석이 OutOfMemory다.
//
// 사용 예:
//   ScriptLibrary scripts;
//   scripts.Add(CallScriptId(1), callee);
//   doc.scripts = &scripts;
class ScriptLibrary final : public PlumeScriptResolver {
public:
    ScriptLibrary() noexcept
        : ids_(TestAllocator()), documents_(TestAllocator()), variables_(TestAllocator()),
          versions_(TestAllocator()), deprecations_(TestAllocator()) {
    }

    // doc을 정규 순서로 두고 id로 등록한다(doc·variables는 해석기보다 오래 산다). variables는
    // 피호출 그래프의 스크립트 변수 기본값 모드다(PU4f2c1).
    void
    Add(AssetId id, ScriptDoc& doc,
        Span<const PlumeCompileVariable> variables = Span<const PlumeCompileVariable>()) noexcept {
        Need(static_cast<bool>(nodegraph::CanonicalizeGraphDocument(
                 doc.document, nullptr, doc.env.names, doc.env.allocator)),
             "callee document was not canonicalized");
        Need(ids_.TryPushBack(id).IsOk() && documents_.TryPushBack(&doc.document).IsOk() &&
                 variables_.TryPushBack(variables).IsOk() &&
                 versions_.TryPushBack(Guid{CallScriptVersionHigh, ids_.Size()}).IsOk() &&
                 deprecations_.TryPushBack(Deprecation{}).IsOk(),
             "script library failed");
    }

    // 등록한 id를 폐기로 표시한다(note는 폐기 이유, recommendation은 추천 경로 글 — 빈 글이면 없음,
    // 둘 다 해석기보다 오래 산다 — 09.21.14절 PUD393). 등록하지 않은 id면 시험 실패다.
    void SetDeprecated(AssetId id, StringView note, StringView recommendation) noexcept {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == id) {
                deprecations_[index] = Deprecation{true, note, recommendation};
                return;
            }
        }

        Need(false, "script library id is not registered");
    }

    // id의 노출 판이다(빈 판 요청이 푸는 판 — 등록하지 않은 id는 빈 Guid).
    Guid ExposedVersion(AssetId id) const noexcept {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == id) {
                return versions_[index];
            }
        }

        return Guid();
    }

    // 등록한 id의 노출 판을 version으로 바꾼다(같은 문서의 판만 바뀐 해석기 — 컴파일 키 시험,
    // 9.8.9절). 등록하지 않은 id면 시험 실패다.
    void SetExposedVersion(AssetId id, Guid version) noexcept {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == id) {
                versions_[index] = version;
                return;
            }
        }

        Need(false, "script library id is not registered");
    }

    // id를 해석할 때마다 first·second를 번갈아 돌려준다(첫 해석이 first). 모으기 번역과 마지막
    // 번역이 다른 그래프를 받는 해석기 계약 위반 시험이다 — 번역마다 id를 한 번 해석하는 그래프를
    // 한 번 컴파일할 때만 뜻이 있다(ScriptDoc::optimize를 끈다).
    void AddAlternating(AssetId id, ScriptDoc& first, ScriptDoc& second) noexcept {
        Add(id, first);
        Need(static_cast<bool>(nodegraph::CanonicalizeGraphDocument(
                 second.document, nullptr, second.env.names, second.env.allocator)),
             "alternate document was not canonicalized");
        alternateId_ = id;
        alternate_ = &second.document;
    }

    Result<PlumeResolvedScript> ResolveScript(AssetId script,
                                              Guid version) const noexcept override {
        if (outOfMemory) {
            return Result<PlumeResolvedScript>::Failure(ErrorCode::OutOfMemory);
        }

        if (nullDocument) {
            return Result<PlumeResolvedScript>::Success(PlumeResolvedScript{});
        }

        const Guid exposed = ExposedVersion(script);
        // 판 계약 위반 시험: 빈 판을 돌려준다(번역기는 ScriptNotFound로 다룬다).
        const Guid resolved = emptyVersion ? Guid() : (version == Guid() ? exposed : version);
        if (alternate_ != nullptr && script == alternateId_) {
            ++alternateResolves_;
            if (alternateResolves_ % 2 == 0) {
                return Result<PlumeResolvedScript>::Success(
                    PlumeResolvedScript{alternate_, Span<const PlumeCompileVariable>(), resolved,
                                        false, StringView(), StringView()});
            }
        }

        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == script) {
                const Deprecation& deprecation = deprecations_[index];
                return Result<PlumeResolvedScript>::Success(PlumeResolvedScript{
                    documents_[index], variables_[index], resolved, deprecation.deprecated,
                    deprecation.note, deprecation.recommendation});
            }
        }

        return Result<PlumeResolvedScript>::Failure(ErrorCode::NotFound);
    }

    bool outOfMemory = false;
    // 참이면 모든 해석이 성공과 함께 null 문서를 돌려준다(해석기 계약 위반 시험).
    bool nullDocument = false;
    // 참이면 해석이 빈 판을 돌려준다(해석기 판 계약 위반 시험 — 9.8.6절).
    bool emptyVersion = false;

private:
    struct Deprecation {
        bool deprecated = false;
        StringView note;
        StringView recommendation;
    };

    Array<AssetId> ids_;
    Array<const nodegraph::GraphDocument*> documents_;
    Array<Span<const PlumeCompileVariable>> variables_;
    Array<Guid> versions_;
    Array<Deprecation> deprecations_;
    AssetId alternateId_;
    const nodegraph::GraphDocument* alternate_ = nullptr;
    // 번갈아 돌려주는 id의 해석 수다(해석은 const라 바뀌는 셈만 mutable).
    mutable usize alternateResolves_ = 0;
};

// 호출 노드다(입력·출력 핀 목록은 대상 interface 사본).
inline Guid CallNode(ScriptDoc& doc, StringView name, AssetId script,
                     std::initializer_list<ScriptPin> inputs,
                     std::initializer_list<ScriptPin> outputs) noexcept {
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = name.IsEmpty() ? Name() : doc.env.Intern(name);
    properties.script = script;
    doc.env.Pins(properties.inputs, inputs);
    doc.env.Pins(properties.outputs, outputs);
    return doc.Add(PlumeNodeKind::Call, properties);
}

// 모듈 호출 노드다(Source 맵 입력·Dest 맵 출력 + 값 입력).
inline Guid ModuleCall(ScriptDoc& doc, StringView name, AssetId script,
                       std::initializer_list<ScriptPin> values = {}) noexcept {
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = name.IsEmpty() ? Name() : doc.env.Intern(name);
    properties.script = script;
    doc.env.Pins(properties.inputs, {{"Source", "parameterMap"}});
    doc.env.Pins(properties.inputs, values);
    doc.env.Pins(properties.outputs, {{"Dest", "parameterMap"}});
    return doc.Add(PlumeNodeKind::Call, properties);
}

// 함수·동적 입력 출력 노드다(outputs가 입력 핀).
inline Guid FunctionOutput(ScriptDoc& doc, PlumeScriptRole role,
                           std::initializer_list<ScriptPin> outputs) noexcept {
    PlumeOutputNodeProperties properties(doc.env.allocator);
    properties.role = role;
    doc.env.Pins(properties.outputs, outputs);
    return doc.Add(PlumeNodeKind::Output, properties);
}

// 노출 매개변수 입력 노드다(required·기본값을 고른다).
inline Guid ExposedInput(ScriptDoc& doc, StringView name, StringView type, bool required,
                         const Array<uint8>* defaultValue = nullptr,
                         bool isStatic = false) noexcept {
    PlumeInputNodeProperties properties(doc.env.allocator);
    properties.name = name.IsEmpty() ? Name() : doc.env.Intern(name);
    properties.type = doc.env.Intern(type);
    properties.isStatic = isStatic;
    properties.required = required;
    if (defaultValue != nullptr) {
        Need(properties.defaultValue.TryAppend(defaultValue->View()).IsOk(), "default failed");
    }

    return doc.Add(PlumeNodeKind::Input, properties);
}

// 모듈 문서 뼈대다: 맵 입력 → (몸통) → 모듈 출력. map·output 노드 id를 돌려준다.
struct ModuleShell {
    Guid map;
    Guid output;
};

inline ModuleShell MakeModuleShell(ScriptDoc& doc) noexcept {
    ModuleShell shell;
    shell.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    shell.output = doc.Output(PlumeScriptRole::Module);
    return shell;
}

} // namespace rocks::plume_compiler_test
