#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/BindingSchema.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LiteralDictionary.h>
#include <SparksCompiler/PackageManifest.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/CodeStrip.h>
#include <SparksCompiler/Symbols.h>
#include <SparksCompiler/SyntaxTree.h>

// Sparks 컴파일 단위다(Docs/Design/SparksLanguage 3.4절 패키지·모듈·import, 10.2절 binding
// schema, 18.2절 LC2a). 한 번의 컴파일에 함께 넣는 엔진 binding schema 파일과 소스
// 패키지(manifest와 모듈 파일)를 받아 검사한다.
//
// 사용 예:
//   Compilation compilation(allocator, sources);
//   compilation.AddBindingSchema(engineSchemaId);
//   auto game = compilation.AddPackage(manifestId);
//   compilation.AddModule(game.Value(), doorId, "Props/Door.spark");
//   auto checked = compilation.Check(diagnostics);   // 진단은 diagnostics에
//
// 검사 순서: binding schema → manifest → 패키지 이름 중복 → 패키지마다 모듈 경로·의존·최상위 이름 →
// 패키지 의존 순환 → manifest가 맞는 패키지의 모듈 구문 분석 → import 해석(LC2a) → 이름 해석(LC2b,
// 3.9절: 언어·엔진 이름 → 모듈 선언 → import 이름 → 선언 타입·기반 → 상속 → 멤버 검사 → 본문 →
// services). 뒤 마일스톤이 타입 검사를 더한다.
//
// 수명·스레드: 원문(SourceSet)은 Compilation보다 오래 산다. 결과(트리·해석)는 Compilation이 가진다.
// 한 객체는 한 스레드에서 쓴다.

namespace rocks::sparks {

// Check가 어디까지 검사하는지다(corpus `.expect`의 `stage` — 13.1절). 뒤 단계는 앞 단계를 포함한다.
enum class CompilationStage : uint8 {
    Syntax,  // schema·manifest·모듈 경로·의존·어휘·구문 분석까지
    Imports, // 위에 더해 import 해석(LC2a)
    Names,   // 위에 더해 이름 해석(LC2b)
    Types,   // 위에 더해 타입 검사(LC2c)
    Flow,    // 위에 더해 흐름·대입·미사용·상수식·필드·프로필 검사(LC2d)
    Rules,   // 위에 더해 문맥·수명 규칙(이벤트·hook·효과·자원·권한·저장 — LC3)
    Codegen, // 위에 더해 오류 없는 컴파일의 typed IR 내림(LC4)
    All = Codegen
};

// 디버거가 멈춘 자리에서 계산할 식에 기대하는 값이다(Compilation::SetProbe).
enum class ProbeKind : uint8 {
    Value,     // 값이면 무엇이든(watch)
    Condition, // `bool`(breakpoint의 조건)
    Text       // `string`(로그 breakpoint의 메시지)
};

// 모듈·패키지 번호가 없음을 나타낸다.
inline constexpr uint32 NoModule = NumericLimits<uint32>::Max();
inline constexpr uint32 NoPackage = NumericLimits<uint32>::Max();

// import 하나의 해석 결과다.
struct ImportResolution {
    uint32 node = NoNode;     // 그 모듈 구문 트리의 Import 노드
    uint32 module = NoModule; // 대상 모듈. 해석하지 못했으면(진단을 냈거나 판정하지 않음) NoModule
    // 경로가 가리키는 모듈이다. 해석한 import와 같은 모듈의 거듭된 import(S0303)·자기
    // import(S0304)는 그 모듈이고, 경로를 해석하지 못했거나 판정하지 않았으면 NoModule이다(3.9절
    // 연쇄 방지).
    uint32 target = NoModule;
};

// 발급 대기 ID 하나다(SparksBytecode 6.1절): manifest에 없는 선언의 kind·이름 키와, `@formerly`로
// 이은 옛 이름 키(rename — 없으면 빈 글자). 발급은 이 목록을 받는 도구가 한다.
struct PendingId {
    StringView kind;
    StringView name;
    StringView formerName;
};

// 스크립트 `Loc` 문구 하나다(Docs/Design/Localization 6.3절 "스크립트의 Loc 목록" — 번역 원문
// 수집, ScriptRuntime 23.2절 b-D4). note·maxChars는 번역자용 예약 라벨(`Note:`·`MaxChars:`)의
// 값이고 없으면 빈 값·0이다. 문자열은 컴파일이 살아 있는 동안 유효하다.
struct LocText {
    uint32 module = 0;
    SourceLocation location; // `Loc(...)` 식의 시작
    StringView key;
    StringView source;
    StringView note;
    uint32 maxChars = 0;
};

namespace detail {
class CompilationChecker;
class FlowAnalyzer;
class IrBuilder;
class IrWriter;
class BytecodeEncoder;
class NameBinder;
class TypeChecker;
} // namespace detail

class ROCKS_SPARKSCOMPILER_API Compilation final {
public:
    Compilation(Allocator& allocator, const SourceSet& sources) noexcept;

    Compilation(const Compilation&) = delete;
    Compilation& operator=(const Compilation&) = delete;
    ~Compilation() noexcept = default;

    // 엔진 binding schema 파일 하나를 더한다. 실패: Check 뒤면 InvalidArgument, 할당 실패.
    Result<void> AddBindingSchema(SourceId id) noexcept;

    // 리터럴 사전 파일(`*.sparkdict.json` — ScriptRuntime 24장 28.2절 h-D2) 하나를 더한다. 같은
    // 종류의 절은 파일 하나만 둔다(두 번째 파일의 그 절은 S1121이고 쓰지 않는다). 실패: Check
    // 뒤면 InvalidArgument, 할당 실패.
    Result<void> AddLiteralDictionary(SourceId id) noexcept;

    // 소스 패키지 하나(manifest 파일)를 더하고 패키지 번호를 돌려준다. 실패: Check 뒤면
    // InvalidArgument, 할당 실패.
    Result<uint32> AddPackage(SourceId manifest) noexcept;

    // package에 모듈 파일 하나를 더하고 모듈 번호를 돌려준다. path는 패키지 루트 기준 경로(`/`
    // 구분, `Combat/Score.spark`)이며 규칙 검사는 Check가 한다(S1108). 실패: 없는 package, 같은
    // 패키지에 같은 path를 두 번, Check 뒤면 InvalidArgument, 할당 실패.
    Result<uint32> AddModule(uint32 package, SourceId source, StringView path) noexcept;

    // package의 안정 ID manifest(`<패키지>.rocksids.json`, SparksBytecode 6.1절)를 더한다. 패키지
    // 하나에 하나다. 실패: 없는 package, 이미 더함, Check 뒤면 InvalidArgument.
    Result<void> AddIdManifest(uint32 package, SourceId id) noexcept;

    // Check가 검사할 마지막 단계를 정한다(기본 CompilationStage::All). 뒤 단계의 결과 접근은 빈
    // 결과다(예: Syntax면 ModuleImports가 비고 NodeSymbol이 NoSymbol). 실패: Check 뒤면
    // InvalidArgument.
    Result<void> SetLastStage(CompilationStage stage) noexcept;

    // 대상 빌드에서 뺄 코드를 정한다(기본 CodeStrip::None — SparksLanguage 14.7절). 진단과
    // 이름·타입 결과는 이 값과 무관하고 IR·bytecode의 본문만 달라진다. 실패: Check 뒤면
    // InvalidArgument.
    Result<void> SetCodeStrip(CodeStrip strip) noexcept;

    // 지역 변수의 값을 선언한 블록이 끝날 때까지 레지스터에 남긴다(기본 false). 디버거가 마지막으로
    // 쓴 뒤의 변수도 보인다. 실행 결과는 같고 이동 명령과 레지스터를 조금 더 쓴다. 상한을 넘는
    // 함수는 남기지 않고 컴파일한다(SparksDebugger 3절). 실패: Check 뒤면 InvalidArgument.
    Result<void> SetKeepLocals(bool keep) noexcept;

    bool KeepsLocals() const noexcept {
        return keepLocals_;
    }

    CodeStrip Strip() const noexcept {
        return codeStrip_;
    }

    // module의 원문이 InsertProbe(SparksCompiler/Probe.h)가 만든 것이고 byte position에 디버거 식
    // 문장이 있음을 알린다(SparksDebugger 6.3절 DB-D15). 그 식은 `@pure` 함수처럼 읽기만 할 수
    // 있고, kind의 값이어야 한다. 코드는 그 식만 내린다: ProbeBytecode에 있고 ModuleBytecode는 모두
    // nullptr다. 실패: 없는 module, Check 뒤면 InvalidArgument.
    Result<void> SetProbe(uint32 module, uint32 position, ProbeKind kind) noexcept;

    // module이 실행 중에 보낸 문장이고 다른 모듈은 선언만 있음을 알린다(본문을 뺀 원문 —
    // SparksRelease 8.2절, SparksCompiler/Snippet.h가 쓴다). 다른 모듈에서는 타입 검사부터의 진단을
    // 내지 않고 코드도 내지 않는다(ModuleBytecode는 module만). module의 최상위 함수에서 마지막
    // 문장이 식이고 `return`이 없으면 그 식의 값이 함수의 결과다. 결과는 지역 `$result`이고 그 타입
    // 표기는 지역 변수 표에 있다. 실패: 없는 module, Check 뒤면 InvalidArgument.
    Result<void> SetSnippet(uint32 module) noexcept;

    // 더한 입력을 검사한다(한 번만). 진단은 diagnostics에 붙인다. 실패: 두 번째 호출은
    // InvalidArgument, 할당 실패는 그 오류(결과·진단은 정해지지 않는다).
    Result<void> Check(DiagnosticList& diagnostics) noexcept;

    // ---- 결과(Check 뒤) ----

    uint32 SchemaCount() const noexcept {
        return static_cast<uint32>(schemas_.Size());
    }

    // schema 파일을 형식 오류 없이 읽었는지다.
    bool SchemaIsValid(uint32 schema) const noexcept;
    const BindingSchema& Schema(uint32 schema) const noexcept;

    // kind를 대조할 사전이다(그 절이 있는 형식 오류 없는 첫 파일). 없으면 nullptr — 그 종류는
    // 컴파일 때 대조하지 않는다(링크가 관문 — h-D1).
    const LiteralDictionary* DictionaryFor(LiteralKind kind) const noexcept;

    // 호출 노드 call이 검증 리터럴 `Tag`·`Action`·`CVar` 호출이면 그 종류를 kind에 두고 참이다
    // (callee가 prelude 리터럴 심볼 — 같은 이름의 지역·사용자 선언은 아니다, ScriptRuntime 24장
    // 28.8절 h3-D4). 대조와 같은 종류 표다. Check 뒤, 범위 밖 번호는 거짓이다.
    // 사용 예: 언어 서버의 리터럴 인자
    // 자동완성(Docs/Design/SparksTools/07-EditorFeatures.ko.md 11.6절).
    bool LiteralCallKind(uint32 module, uint32 call, LiteralKind& kind) const noexcept;

    // 사전 에셋의 대표 타입 이름 typeName(binding schema 이름)이 `Asset(...)` 호출 식의 타입
    // expected(ExpressionType — 에셋 `T` 또는 `Soft<T>`)에 맞는지다(ScriptRuntime 25장 29.34절
    // c5-D4· c5-D6 — 대조 S0434와 같은 판정, 파생은 binding schema base 사슬). expected가
    // NoType(기대 타입 없음)이면 참이고, schema에 없는 이름은 거짓이다. 엔진 타입을 이름으로
    // 찾으므로 심볼 수에 비례한다(부르는 쪽이 이름마다 한 번 묻는다). 사용 예(언어 서버 자동완성):
    //   const uint32 expected = compilation.ExpressionType(module, call);
    //   bool fits = compilation.AssetTypeFits(expected, dictionary.AssetTypeAt(index));
    bool AssetTypeFits(uint32 expected, StringView typeName) const noexcept;

    // module의 이름 문자열 node(검증 리터럴 `Tag`의 인자)가 사전 redirect로 받은 옛 이름이면 대상
    // 이름(사전 글자 — 컴파일이 사는 동안 유효), 아니면 빈 view다(h-D3). IR 내림과 언어 서버의
    // redirect 수정(h3-D3)이 쓴다.
    StringView LiteralRedirectOf(uint32 module, uint32 node) const noexcept;

    // 같은 컴파일의 `@cvar` 필드 하나다(이름은 escape를 푼 글자 — 컴파일이 사는 동안 유효).
    struct ScriptCVarInfo {
        StringView name;
        LiteralValueType type = LiteralValueType::None;
    };

    // `@cvar` 필드 표다(심볼 순 — 이름이 보간 없는 문자열이고 타입이 bool·int·float·string인
    // 필드). Types 단계 Check 뒤에 채워진다. CVar 리터럴 대조(S0433·S0434)와 언어 서버 자동완성이
    // 같은 표를 본다(h3-D4). ScriptCVarAt의 범위 밖은 Fatal이다.
    usize ScriptCVarCount() const noexcept {
        return scriptCVars_.Size();
    }

    ScriptCVarInfo ScriptCVarAt(usize index) const noexcept;

    uint32 PackageCount() const noexcept {
        return static_cast<uint32>(packages_.Size());
    }

    // manifest를 오류 없이 읽었고 이름이 겹치지 않는지다(아니면 그 패키지의 모듈은 분석하지
    // 않는다).
    bool PackageIsValid(uint32 package) const noexcept;
    // manifest다. 무효인 패키지도 `name` 값 자체가 맞으면 Name()은 그 이름이다(나머지 값은 정해지지
    // 않는다).
    const PackageManifest& Manifest(uint32 package) const noexcept;
    // 패키지 이름으로 찾는다. 같은 이름(대소문자만 다른 것 포함)이면 처음 더한 패키지가 이름을
    // 가지므로 그 패키지가 유효할 때만 돌려준다. 없으면 NoPackage.
    uint32 FindPackage(StringView name) const noexcept;

    uint32 ModuleCount() const noexcept {
        return static_cast<uint32>(modules_.Size());
    }

    uint32 ModulePackage(uint32 module) const noexcept;
    SourceId ModuleSource(uint32 module) const noexcept;
    // AddModule에 준 경로다.
    StringView ModulePath(uint32 module) const noexcept;
    // import 경로(`Combat.Score`)다. 경로가 규칙에 맞지 않으면 빈 문자열이다.
    StringView ModuleImportPath(uint32 module) const noexcept;
    // 구문 트리다. 분석하지 않았으면(manifest 오류, 원문 검사 실패) nullptr.
    const SyntaxTree* ModuleTree(uint32 module) const noexcept;
    // 모듈의 import마다 해석 결과다(트리의 import 순서).
    Span<const ImportResolution> ModuleImports(uint32 module) const noexcept;
    // package 안에서 import 경로로 모듈을 찾는다(경로가 맞는 모듈만). 없으면 NoModule.
    uint32 FindModule(uint32 package, StringView importPath) const noexcept;

    // ---- 이름 해석 결과(Check 뒤, LC2b — 3.9절) ----

    // 심볼 전부다(번호는 결정적이다 — 언어 이름 → 엔진 → 모듈 순).
    Span<const Symbol> Symbols() const noexcept {
        return symbols_.View();
    }

    // 타입 표다(0번은 NoType). 타입 인자는 TypeArguments의 구간이다.
    Span<const TypeEntry> Types() const noexcept {
        return types_.View();
    }

    Span<const uint32> TypeArguments() const noexcept {
        return typeArguments_.View();
    }

    Span<const Signature> Signatures() const noexcept {
        return signatures_.View();
    }

    Span<const uint32> SignatureParameters() const noexcept {
        return signatureParameters_.View();
    }

    // class의 해석한 기반들이다(Symbol::firstBase·baseCount 구간).
    Span<const uint32> SymbolBases() const noexcept {
        return symbolBases_.View();
    }

    // 사용자 선언 심볼(최상위 fn·class·필드 등 — 선언 노드가 있는 것)에 이름이 name인 attribute가
    // 있는지다(`@test` → "test"). 언어·엔진 심볼과 범위 밖 번호는 거짓이다.
    // 사용 예: `@test` 시험 찾기(SparksTestHost RunTests), 언어 서버의 attribute 표시.
    bool HasAttribute(uint32 symbol, StringView name) const noexcept;

    // 모듈 구문 트리 노드의 심볼이다: 선언 이름 노드는 그 선언, 식의 Identifier와 on·emit 경로의
    // 첫 Name은 가리키는 대상. 없거나 해석하지 못했으면 NoSymbol.
    uint32 NodeSymbol(uint32 module, uint32 node) const noexcept;

    // Type 노드와 기반 목록·`as?`의 Path 노드가 나타내는 타입이다. 없거나 해석하지 못했으면 NoType.
    uint32 NodeType(uint32 module, uint32 node) const noexcept;

    // 식 노드의 타입이다(LC2c — 기대 타입에 맞춘 뒤의 타입, 상수는 그 자리의 타입). 값이 아닌 식
    // (타입 이름·void·대기 등)이거나 해석하지 못했으면 NoType.
    uint32 ExpressionType(uint32 module, uint32 node) const noexcept;

    // 멤버 심볼이 receiver 타입의 값에서 있는지다: 언어 멤버(부록 B)는 원소 조건([==]·[<]·[값]·
    // [객체]·void 아님 — 3.8절)을 receiver의 첫 타입 인자로 판정하고(타입 검사와 같은 판정), 그
    // 밖의 심볼은 참이다. member나 receiver가 범위 밖이면(심볼 표·타입 표 밖 — NoType은 범위
    // 안) 거짓이다.
    // 사용 예: 언어 서버 자동완성의 멤버
    // 후보(Docs/Design/SparksTools/07-EditorFeatures.ko.md 11.6절).
    bool MemberAvailable(uint32 member, uint32 receiver) const noexcept;

    // 타입의 정규 표기를 붙인다: 내장 타입은 정규 이름(`int64` → `int`), prelude는 그 이름, 엔진
    // 타입은 `Rocks.이름`, 사용자 타입은 `패키지:모듈.이름`, 타입 매개변수는 그 이름, 제네릭은
    // `Map<string, int>`, 선택은 끝의 `?`, NoType은 `?`. 실패: 할당 실패.
    Result<void> AppendTypeText(StringBuilderBase& out, uint32 type) const noexcept;

    // 모듈 하나의 이름 해석 덤프를 붙인다(SD58, corpus `.names` golden). 형식: 한 줄(LF로 끝)에 한
    // 자리, 원문 위치(시작 byte) 순서(같으면 노드 번호 순):
    //   <줄>:<열> decl <종류> <정규 이름>          선언(최상위·멤버·case·별칭·매개변수·지역 이름)
    //   <줄>:<열> <글자> -> <대상>                  식의 이름, on·emit 경로의 첫 이름
    //   <줄>:<열> type <정규 타입>                  Type 노드, 기반 목록·`as?`의 Path
    // 종류는 class·struct·enum·interface·const·fn·field·method·event·case·imethod·param·local·
    // alias다. 정규 이름은 `패키지:모듈.이름`(멤버·case는 `패키지:모듈.타입.이름`), 매개변수·지역
    // 이름은 `이름@줄:열`, 별칭은 `이름=패키지:모듈`이다. 대상은 "<종류> <정규 이름>"이며 그 밖의
    // 종류는 builtin·prelude·context·rpc(이름), engine-type(`Rocks.이름`)·engine-field·engine-fn·
    // engine-event(`Rocks.타입.이름`)다. 해석하지 못한 이름은 `?`다. 결정적이다.
    // 실패: 분석하지 않은 모듈(ModuleTree가 nullptr)은 InvalidArgument, 할당 실패는 그 오류.
    Result<void> AppendNameDump(StringBuilderBase& out, uint32 module) const noexcept;

    // 모듈 하나의 식 타입 덤프를 붙인다(SD58, corpus `.types` golden, LC2c). 형식: 한 줄(LF로 끝)에
    // 식 하나, 시작이 앞선 식 먼저(같으면 끝이 먼 바깥 식 먼저, 그래도 같으면 노드 번호 순):
    //   <줄>:<열>-<줄>:<열> <노드 종류> <정규 타입>
    // 범위는 `.ast`와 같은 노드 범위(끝은 마지막 글자 다음)다.
    // 노드 종류는 SyntaxKindName, 타입은 AppendTypeText 표기다(기대 타입에 맞춘 뒤의 타입 — 상수는
    // 그 자리의 타입). 상수로 접힌 식(`1 + 2`)은 바깥 식 하나만 적고 안쪽 상수 피연산자는 적지
    // 않는다. 값이 아닌 식(타입 이름·이름공간·void·대기)과 오류 난 식도 적지 않는다. 결정적이다.
    // 실패: 타입 검사를 하지 않은 모듈(단계가 Types보다 앞이거나 이름 해석 전에 멈춘 모듈)은
    // InvalidArgument, 할당 실패는 그 오류.
    Result<void> AppendTypeDump(StringBuilderBase& out, uint32 module) const noexcept;

    // 모듈의 typed IR 덤프(Docs/Design/SparksBytecode.ko.md 3.2절 `.ir` 형식)를 out에 붙인다. 함수·
    // handler마다 머리 줄(이름·매개변수 레지스터), 가상 레지스터 표, 블록마다 명령 한 줄과 원문
    // 위치(`; 줄:열`)다. 결정적이다. 실패: Codegen 단계까지 검사하지 않았거나 진단이 있어 내리지
    // 않은 컴파일은 InvalidArgument, 할당 실패는 그 오류.
    Result<void> AppendIrDump(StringBuilderBase& out, uint32 module) const noexcept;

    // 발급 대기 ID다(Rules 단계 이상 — 모듈·선언 순). 결과는 컴파일이 살아 있는 동안 유효하다.
    uint32 PendingIdCount() const noexcept {
        return static_cast<uint32>(pendingIds_.Size());
    }

    PendingId PendingIdAt(uint32 index) const noexcept;

    // 검사한 `Loc` 문구다(Types 단계 이상 — 모듈 번호·원문 위치 순, 같은 식은 한 번). 진단이 있는
    // 컴파일에서는 진단 없는 `Loc`만 있다.
    //
    // 사용 예:
    //   for (uint32 index = 0; index < compilation.LocTextCount(); ++index) {
    //       const LocText text = compilation.LocTextAt(index); // text.key, text.source …
    //   }
    uint32 LocTextCount() const noexcept {
        return static_cast<uint32>(locTexts_.Size());
    }

    LocText LocTextAt(uint32 index) const noexcept;

    // 모듈의 bytecode(Docs/Design/SparksBytecode.ko.md 4절)다. Codegen 단계까지 검사했고 진단이
    // 없는 컴파일에서만 있다(아니면 nullptr). 컴파일이 살아 있는 동안 유효하다.
    const BytecodeModule* ModuleBytecode(uint32 module) const noexcept;

    // 모듈의 bytecode를 out으로 옮긴다. 뒤로는 그 모듈의 ModuleBytecode가 nullptr이고, out은 컴파일
    // 보다 오래 산다(컴파일의 allocator는 그대로 쓴다). bytecode가 없으면 false다.
    bool TakeModuleBytecode(uint32 module, BytecodeModule& out) noexcept;

    // SetProbe로 알린 식의 bytecode다. 함수 `$probe` 하나를 담고, 원문 모듈의 선언도 다른 모듈의
    // 것처럼
    // `<import 경로>:`로 가리킨다. 매개변수는 `this`(class·struct 안이면)와 식이 읽는 지역
    // 변수이고, 그 이름과 타입은 지역 변수 표에 원문 모듈의 표기로 있다. 결과는 지역 `$result`이고
    // 그 타입 표기는 이 모듈의 것이다. 진단이 있거나 식을 알리지 않았으면 nullptr다. 컴파일이 살아
    // 있는 동안 유효하다.
    const BytecodeModule* ProbeBytecode() const noexcept;

    // 모듈의 bytecode 덤프(`.bc` — AppendBytecodeDump)를 out에 붙인다. 실패: bytecode가 없으면
    // InvalidArgument, 할당 실패는 그 오류.
    Result<void> AppendBytecodeDump(StringBuilderBase& out, uint32 module) const noexcept;

private:
    friend class detail::CompilationChecker;
    friend class detail::FlowAnalyzer;
    friend class detail::IrBuilder;
    friend class detail::IrWriter;
    friend class detail::BytecodeEncoder;
    friend class detail::NameBinder;
    friend class detail::TypeChecker;

    // 타입 intern 색인이다. 열쇠는 타입 번호이고 해시·비교는 그 타입의 심볼·인자·선택 여부로 한다.
    struct TypeProbe {
        uint32 symbol = NoSymbol;
        Span<const uint32> arguments;
        bool optional = false;
    };

    struct TypeHash {
        const Compilation* owner = nullptr;
        uint64 operator()(uint32 type) const noexcept;
        uint64 operator()(const TypeProbe& probe) const noexcept;
    };

    struct TypeEqual {
        const Compilation* owner = nullptr;
        bool operator()(uint32 left, uint32 right) const noexcept;
        bool operator()(uint32 left, const TypeProbe& right) const noexcept;
    };

    TypeProbe ProbeOf(uint32 type) const noexcept;
    Result<void> AppendSymbolName(StringBuilderBase& out, uint32 symbol) const noexcept;

    // 이름이 정확히 name인 패키지 중 처음 더한 것이다(유효 여부와 무관, Check 뒤). 없으면
    // NoPackage.
    uint32 FindNamedPackage(StringView name) const noexcept;

    // AddModule의 (패키지, 경로) 중복 색인이다. 열쇠는 모듈 번호이고 해시·비교는 그 모듈의 패키지와
    // 경로 글자로 한다(경로 글자는 커지는 text_에 있으므로 열쇠에 포인터를 두지 않는다).
    struct ModulePathProbe {
        uint32 package = 0;
        StringView path;
    };

    struct ModulePathHash {
        const Compilation* owner = nullptr;
        uint64 operator()(uint32 module) const noexcept;
        uint64 operator()(const ModulePathProbe& probe) const noexcept;
    };

    struct ModulePathEqual {
        const Compilation* owner = nullptr;
        bool operator()(uint32 left, uint32 right) const noexcept;
        bool operator()(uint32 left, const ModulePathProbe& right) const noexcept;
    };

    struct TextRef {
        uint32 offset = 0;
        uint32 length = 0;
    };

    struct DictionaryEntry {
        LiteralDictionary dictionary;
        SourceId source;
        bool valid = false;
    };

    struct SchemaEntry {
        BindingSchema schema;
        SourceId source;
        bool valid = false;
    };

    struct PackageIdManifest {
        SourceId source;
        bool present = false;
    };

    struct PackageEntry {
        PackageManifest manifest;
        SourceId source;
        bool valid = false;
        PackageIdManifest ids;
    };

    struct PendingIdRef {
        uint8 kind = 0;
        TextRef name;
        TextRef former;
    };

    // 사전 redirect로 받은 태그 리터럴(ScriptRuntime 24장 28.2절 h-D3)이다. node는 이름 문자열
    // 노드이고 target은 사전 글자(dictionaries_ 안 — 컴파일이 사는 동안 유효)다.
    struct LiteralRedirect {
        uint32 module = 0;
        uint32 node = 0;
        StringView target;
    };

    // `@cvar` 필드 표의 원소다(이름은 scriptCVarText_ 안).
    struct ScriptCVar {
        uint32 offset = 0;
        uint32 length = 0;
        LiteralValueType type = LiteralValueType::None;
    };

    // 검사한 `Loc` 문구다(LocText — offset은 `Loc(...)` 식의 첫 byte).
    struct LocTextRef {
        uint32 module = 0;
        uint32 offset = 0;
        TextRef key;
        TextRef source;
        TextRef note;
        uint32 maxChars = 0;
    };

    struct ModuleEntry {
        uint32 package = NoPackage;
        SourceId source;
        TextRef path;
        TextRef importPath;
        bool validPath = false;
        bool parsed = false;
        uint32 firstImport = 0;
        uint32 importCount = 0;
    };

    StringView Text(TextRef text) const noexcept {
        return StringView(text_.Data() + text.offset, text.length);
    }

    Allocator* allocator_;
    const SourceSet* sources_;
    Array<char> text_;
    Array<SchemaEntry> schemas_;
    Array<DictionaryEntry> dictionaries_;
    // 종류마다 대조할 사전 번호다(NoDictionary면 없음 — Check가 정한다).
    static constexpr uint32 NoDictionary = NumericLimits<uint32>::Max();
    uint32 dictionaryFor_[static_cast<usize>(LiteralKind::Count)] = {NoDictionary, NoDictionary,
                                                                     NoDictionary, NoDictionary};
    Array<PackageEntry> packages_;
    Array<ModuleEntry> modules_;
    Array<SyntaxTree> trees_; // modules_와 같은 번호
    Array<ImportResolution> imports_;
    HashSet<uint32, ModulePathHash, ModulePathEqual> modulePaths_;
    // 이름 있는 패키지 번호를 이름 byte 순(같으면 번호 순)으로 담는다(FindNamedPackage).
    Array<uint32> packagesByName_;
    Array<Symbol> symbols_;
    Array<TypeEntry> types_;
    Array<uint32> typeArguments_;
    HashSet<uint32, TypeHash, TypeEqual> typeIndex_;
    Array<Signature> signatures_;
    Array<uint32> signatureParameters_;
    Array<uint32> symbolBases_;
    // 모듈마다 노드 번호 → 심볼·타입이다(분석한 모듈의 구간이 nodeBase_[모듈]부터 노드 수만큼,
    // 분석하지 않은 모듈은 NoNode).
    Array<uint32> nodeSymbols_;
    Array<uint32> nodeTypes_;
    Array<uint32> exprTypes_;
    Array<uint32> nodeBase_;
    // 패키지마다 경로가 맞는 모듈 번호를 import 경로 byte 순으로 담는다(packages_와 같은 번호, 그
    // 구간이 sortedModules_ 안의 [first, first + count)).
    Array<uint32> sortedModules_;
    Array<uint32> sortedFirst_;
    Array<uint32> sortedCount_;
    // 모듈마다 IR 덤프 글자(text_ 안 — Codegen 단계에서 내린 모듈만)다.
    Array<TextRef> irDumps_;
    // 모듈마다 bytecode(Codegen 단계에서 내린 컴파일만 — 모듈 번호와 같은 순서).
    Array<BytecodeModule> bytecode_;
    // 모듈마다 내림·인코딩·verifier를 모두 마쳤는지다(S1150 등으로 멈춘 모듈은 0 — 덤프·bytecode
    // 없음).
    Array<uint8> lowered_;
    Array<PendingIdRef> pendingIds_;
    Array<LocTextRef> locTexts_;
    Array<LiteralRedirect> literalRedirects_;
    Array<char> scriptCVarText_;
    Array<ScriptCVar> scriptCVars_;
    // 심볼마다 manifest로 푼 안정 ID다(type·field·subobject — 발급 대기·그 밖은 0, bytecode 형식 8
    // CLAS가 싣는다 — ScriptRuntime SR-D3).
    Array<BytecodeStableId> symbolIds_;
    // 심볼마다 소유 subobject 필드인지다(manifest kind `subobject` 판정 — CLAS attribute
    // BytecodeFieldSubobject).
    Array<uint8> subobjectSymbols_;
    CompilationStage lastStage_ = CompilationStage::All;
    CodeStrip codeStrip_ = CodeStrip::None;
    bool keepLocals_ = false;
    // 디버거 식이다(SetProbe — 없으면 probeModule_이 NoModule).
    uint32 probeModule_ = NoModule;
    uint32 probePosition_ = 0;
    ProbeKind probeKind_ = ProbeKind::Value;
    Array<BytecodeModule> probeBytecode_; // 내린 식 하나(없으면 비었다)
    // 실행 중에 보낸 문장의 모듈이다(SetSnippet — 없으면 NoModule).
    uint32 snippetModule_ = NoModule;
    bool checked_ = false;
};

// 재컴파일 범위(Docs/Design/SparksBytecode.ko.md 6.2절)다. before·after의 모듈을 (패키지 이름,
// import 경로)로 맞춰, interface hash가 바뀐(또는 새) 모듈과 그것을 전이적으로 import하는 after의
// 모듈 번호를 modules에(번호 순), interface가 같은 모듈에서 body hash가 바뀐(또는 새) 함수를 (모듈
// << 32 | 함수 표 번호)로 functions에 붙인다. 실패: after에 내리지 못한 모듈(진단·Codegen 전)이
// 있으면 InvalidArgument, 할당 실패는 그 오류.
ROCKS_SPARKSCOMPILER_API Result<void> FindRecompileScope(const Compilation& before,
                                                         const Compilation& after,
                                                         Array<uint32>& modules,
                                                         Array<uint64>& functions) noexcept;

} // namespace rocks::sparks
