#pragma once

#include "PlumeScriptSourceTestSupport.h"

#include <PlumeTestFixtures/PlumeDataRunTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <Localization/Text.h>
#include <Platform/File.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeModule.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompileTag.h>
#include <PlumeCompiler/PlumeCompileVariables.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeLiveConstantValues.h>
#include <PlumeCompiler/PlumeScriptResolver.h>
#include <PlumeCook/PlumeScriptSourceImporter.h>
#include <PlumeSchema/PlumePortCalls.h>
#include <PlumeTools/PlumeGraphChain.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include <stdio.h>

// 엔진 Plume 스크립트 golden 틀이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.13-BasicModules.ko.md "golden 틀 PlumeModuleBench"): 엔진 원본(고정 id 표의 sourcePath)을
// 읽어 가져오기로 시험 Registry에 PlumeScript를 만들고, 고정 id → 노출 버전 그래프 표를 해석기로
// 시스템을 합성한 뒤 결과 형식을 쓰고(즉시 상수 값 입히기) 다시 읽어 PlumeVm으로 돌린다. 가져오기
// 문맥과 컴파일 등록표는 같은 이름 pool(ScriptEnv)을 쓴다.
//
// 사용 예:
//   ModuleBench bench;
//   REQUIRE(bench.ready && bench.ImportAll());
//   BenchEmitter emitter(bench);
//   ...
//   BenchCompile compiled(bench, system, emitters);
//   BenchExecution run(compiled.data);
namespace rocks::plume_cook_test {

// 엔진 원본·패키지 파일 하나의 크기 상한이다(4 MiB — Shape Location 패키지가 1 MiB를 넘는다).
inline constexpr uint64 BenchMaxSourceBytes = 4u * 1024u * 1024u;
// 시험 소스에서 저장소 Engine 폴더까지 걷어 낼 경로 조각
// 수다(파일·Tests·PlumeCook·Developer·Source).
inline constexpr uint32 BenchLevelsBelowEngine = 5;
// 엔진 폴더 훑기가 방문하는 폴더 수 상한이다(폴더 link 순환을 끊는다).
inline constexpr usize BenchMaxFolders = 4096;
// golden 시스템의 입자 수다.
inline constexpr usize BenchRows = 3;
// golden 시스템의 시스템 인스턴스 수다.
inline constexpr usize BenchInstanceRows = 1;
// 시험 엔진 값 Engine.DeltaTime이다.
inline constexpr float BenchDeltaTime = 0.25f;
// bool 참의 int 값이다.
inline constexpr int32 VmTrue = -1;

// value의 VM bool 값이다(참 VmTrue, 거짓 0 — 열 쓰기·비교에 쓴다).
inline constexpr int32 BenchBool(bool value) noexcept {
    return value ? VmTrue : 0;
}

// 모듈 호출 하나의 static 핀 수 상한이다(Emitter State가 아홉).
inline constexpr usize BenchMaxStatics = 16;

// 엔진 모듈의 노출 포트 Input(커브 포트 — 09.11.10절 다섯 스크립트의 Input 노드 일곱)이다. UE 호출
// 노드는 노출 Input마다 핀을 만들고 hidden Input은 advanced 핀으로 둔다
// (NiagaraNodeFunctionCall.cpp 399–431). 시험 호출은 값 핀을 손으로 고르므로 BenchAppendPortPins가
// 이 테이블로 포트 핀을 더한다: 연결·저장 값이 없어 피호출 Input의 기본 포트를 쓴다(9.8.3절 원소
// 자리 2). 원본을 다시 만들어 포트 Input이 바뀌면 이 테이블도 고친다(빠지면 피호출이 그 Input을
// 읽는 시험이 CallInterfaceMismatch로 실패한다).
struct BenchPortPin {
    AssetId script;
    StringView pin;
    StringView type;
};

inline constexpr BenchPortPin BenchPortPins[] = {
    {.script = PlumeEngineScriptEmitterStateId, .pin = "ScaleSpawnCountCurve", .type = "CurvePort"},
    {.script = PlumeEngineScriptShapeLocationId, .pin = "LatheCurve", .type = "CurvePort"},
    {.script = PlumeEngineScriptScaleColorId, .pin = "ColorCurve", .type = "ColorCurvePort"},
    {.script = PlumeEngineScriptScaleSpriteSizeId, .pin = "UniformCurve", .type = "CurvePort"},
    {.script = PlumeEngineScriptScaleSpriteSizeId,
     .pin = "NonUniformCurve",
     .type = "Vector2CurvePort"},
    {.script = PlumeEngineScriptSubUVAnimationId, .pin = "DefaultCurve", .type = "CurvePort"},
    {.script = PlumeEngineScriptSubUVAnimationId, .pin = "DefaultScaleCurve", .type = "CurvePort"},
};

// script 호출 노드의 입력 핀 서술 inputs 끝에 그 모듈의 포트 핀을 더한다(BenchPortPins — 없으면
// 그대로).
inline void BenchAppendPortPins(Array<PlumeGraphPinSpec>& inputs, AssetId script) noexcept {
    for (const BenchPortPin& port : BenchPortPins) {
        if (port.script == script) {
            plume_compiler_test::Need(
                inputs.TryPushBack(PlumeGraphPinSpec{port.pin, port.type}).IsOk(),
                "port pin failed");
        }
    }
}

// 모듈 호출의 static bool 핀 이름과 저장 값이다(BenchModuleCall).
struct BenchStaticBool {
    StringView pin;
    bool value = false;
};

// 모듈 호출의 static 핀 이름·타입·저장 값이다(enum은 항목 값, bool은 VmTrue·0 —
// BenchModuleCallStatics). stored가 거짓이면 핀만 두고 저장 값을 넣지 않는다(피호출 static
// 기본값을 쓴다 — 핀이 없으면 선택자가 0이다).
struct BenchStaticValue {
    StringView pin;
    StringView type;
    int32 value = 0;
    bool stored = true;
};

// 저장소 Engine 폴더 아래 relative 파일 경로다(시험 소스 위치 기준). __FILE__가 뿌리 기준 상대
// 경로면(-fmacro-prefix-map) 앞부분이 "Engine/"이 된다(작업 디렉터리 = 저장소 뿌리).
inline bool BenchEnginePath(StringView relative, String& out) noexcept {
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < BenchLevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    return out.TryAssign(StringView(source.Data(), cut)).IsOk() && out.TryAppend(relative).IsOk();
}

// 저장소 Engine 폴더 아래 파일을 읽는다. 없거나 읽지 못하면 거짓이다(시험은 실패로 다룬다 —
// 건너뛰지 않는다).
inline bool BenchReadEngineFile(StringView relative, Allocator& allocator,
                                Array<uint8>& out) noexcept {
    String path(allocator);
    bool existed = false;
    return BenchEnginePath(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), BenchMaxSourceBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

// 저장소 Engine 폴더 아래 relative 폴더(하위 폴더 포함)에서 이름이 extension으로 끝나는(대소문자
// 구분 — Core ListDirectoryFiles 규칙) 파일의 Engine 기준 상대 경로(`/` 구분)를 out에 모은다. 폴더
// 하나씩 Core ListDirectoryFiles·ListDirectoryFolders로 훑는다 — 폴더 link·junction도 따라간다
// (Core 규칙). 자기 위를 가리키는 link가 끝없이 돌지 않게 방문 폴더 수가 BenchMaxFolders를 넘으면
// 실패한다. 시작 폴더가 없거나 열거하지 못하면 거짓이다(시험은 실패로 다룬다). 차례는 정하지
// 않는다.
inline bool BenchListEngineFiles(StringView relative, StringView extension, Allocator& allocator,
                                 Array<String>& out) noexcept {
    Array<String> folders(allocator);
    String start(allocator);
    if (!start.TryAssign(relative).IsOk() || !folders.TryPushBack(Move(start)).IsOk()) {
        return false;
    }

    usize visited = 0;
    while (!folders.IsEmpty()) {
        if (++visited > BenchMaxFolders) {
            return false;
        }

        auto popped = folders.TryPopBack();
        if (!popped) {
            return false;
        }

        const String folder = Move(popped.Value());
        String path(allocator);
        Array<String> files(allocator);
        Array<String> names(allocator);
        bool exists = false;
        if (!BenchEnginePath(folder.View(), path) ||
            !ListDirectoryFiles(platform::PhysicalFileSystem(), path.View(), extension, files,
                                exists) ||
            !exists ||
            !ListDirectoryFolders(platform::PhysicalFileSystem(), path.View(), names, exists) ||
            !exists) {
            return false;
        }

        // ListDirectoryFiles 경로는 path와 이름을 '/'로 잇는다 — 이름만 떼어 Engine 기준으로 다시
        // 잇는다.
        for (const String& file : files) {
            const StringView full = file.View();
            const usize skip = path.ByteCount() + 1;
            String joined(allocator);
            if (full.ByteCount() <= skip || !joined.TryAssign(folder.View()).IsOk() ||
                !joined.TryAppend("/").IsOk() ||
                !joined.TryAppend(StringView(full.Data() + skip, full.ByteCount() - skip)).IsOk() ||
                !out.TryPushBack(Move(joined)).IsOk()) {
                return false;
            }
        }

        for (const String& name : names) {
            String child(allocator);
            if (!child.TryAssign(folder.View()).IsOk() || !child.TryAppend("/").IsOk() ||
                !child.TryAppend(name.View()).IsOk() || !folders.TryPushBack(Move(child)).IsOk()) {
                return false;
            }
        }
    }

    return true;
}

// 텍스트 원문이 source인가(가져온 버전의 category·description·changeNote 등).
inline bool BenchTextIs(const Text& text, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == source;
}

// 고정 id 표에서 id의 줄이다(표에 없으면 준비 실패 — 시험 결함).
inline const PlumeEngineScriptEntry& BenchEntry(AssetId id) noexcept {
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        if (entry.id == id) {
            return entry;
        }
    }

    plume_compiler_test::Need(false, "bench entry is not in the engine script table");
    return PlumeEngineScripts[0];
}

// EnginePlume 포트를 env 멤버보다 먼저 등록한다(ScriptEnv 생성자가 카탈로그 핀 타입 테이블을
// 만들 때 포트 타입이 이미 있어야 한다 — 그래서 멤버가 아닌 첫 기반 클래스다).
struct BenchEnginePortStart {
    BenchEnginePortStart() noexcept {
        plume_compiler_test::Need(RegisterEnginePlumePorts().IsOk(),
                                  "bench engine ports were not registered");
    }
};

// 엔진 스크립트를 가져와 붙잡고 해석기로 내준다. 해석은 id와 버전이 모두 같아야 한다(빈 버전은
// 노출 버전). 메시 표본 원본(09.21.14절)의 포트 기본값·포트 타입이 EnginePlume 포트라 EnginePlume
// 포트와 객체 타입(World 타입 위)도 등록한다.
class ModuleBench final : BenchEnginePortStart, public PlumeScriptResolver {
public:
    ModuleBench() noexcept
        : ready(RegisterPlumeTypes(env.modules).IsOk() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterEnginePlumeTypes(env.modules).IsOk()),
          roots(env.allocator), ids_(env.allocator), versionIds_(env.allocator),
          scripts_(env.allocator), versions_(env.allocator), variables_(env.allocator),
          upgraded_(env.allocator) {
    }

    // entry의 원본을 읽어 가져오고 노출 버전을 빌려 둔다. 원본을 읽지 못하거나 가져오기가
    // 실패하거나 노출 버전이 표의 버전 id와 다르면 거짓이다.
    bool Import(const PlumeEngineScriptEntry& entry) noexcept {
        Array<uint8> bytes(env.allocator);
        if (!ready || !BenchReadEngineFile(entry.sourcePath, env.allocator, bytes)) {
            return false;
        }

        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        SourceImportContext context(env.objects, roots, text, entry.id, {}, entry.sourcePath);
        PlumeScriptSourceImporter importer;
        if (!importer.Import(context)) {
            return false;
        }

        ObjectHandle version{};
        Guid exposed{};
        auto script = env.objects.Resolve<PlumeScript>(env.objects.OwnerAccess(), context.output);
        if (!script) {
            return false;
        }

        {
            auto value = script.Value().Get();
            if (!value || value.Value()->versions.Size() != 1) {
                return false;
            }

            version = value.Value()->versions[0];
            exposed = value.Value()->exposedVersion;
        }

        auto borrowed = env.objects.Resolve<PlumeScriptVersion>(env.objects.OwnerAccess(), version);
        if (!borrowed || exposed != entry.versionId) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value || value.Value()->version.id != entry.versionId) {
            return false;
        }

        // 스크립트 변수 기본값 모드를 컴파일 변수로 풀어 둔다(해석 결과가 빌린다).
        Array<PlumeCompileVariable> variables(env.allocator);
        if (!BuildPlumeCompileVariables(env.names, value.Value()->variables.View(), variables)) {
            return false;
        }

        // 쿠킹 해석기처럼 포트 함수 호출 판을 올린 사본을 해석 결과로 준다(9.7.4절 PUD405 — 올릴
        // 노드가 없으면 빈 사본 포인터, 판 그래프 그대로).
        auto made = UniquePtr<nodegraph::GraphDocument>::TryMake(env.allocator, env.allocator);
        if (!made) {
            return false;
        }

        Array<PlumePortUpgradeEntry> entries(env.allocator);
        auto upgraded = PlumeUpgradePortCallsCopy(value.Value()->graph, env.objects, env.allocator,
                                                  *made.Value(), entries);
        if (!upgraded) {
            return false;
        }

        UniquePtr<nodegraph::GraphDocument> copy;
        if (upgraded.Value()) {
            copy = Move(made.Value());
        }

        return upgraded_.TryPushBack(Move(copy)).IsOk() && ids_.TryPushBack(entry.id).IsOk() &&
               versionIds_.TryPushBack(entry.versionId).IsOk() &&
               scripts_.TryPushBack(Move(script.Value())).IsOk() &&
               versions_.TryPushBack(Move(borrowed.Value())).IsOk() &&
               variables_.TryPushBack(Move(variables)).IsOk();
    }

    // 고정 id 표의 모든 엔진 스크립트를 가져온다.
    bool ImportAll() noexcept {
        for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
            if (!Import(entry)) {
                return false;
            }
        }

        return true;
    }

    // 가져온 스크립트 수다.
    usize Count() const noexcept {
        return versions_.Size();
    }

    // index번째 가져온 스크립트다(역할·버전 목록 칸).
    const PlumeScript& Script(usize index) const noexcept {
        auto value = scripts_[index].Get();
        plume_compiler_test::Need(static_cast<bool>(value), "bench script borrow failed");
        return *value.Value();
    }

    // index번째 가져온 스크립트의 노출 버전이다(그래프·배치·버전 칸).
    const PlumeScriptVersion& Version(usize index) const noexcept {
        auto value = versions_[index].Get();
        plume_compiler_test::Need(static_cast<bool>(value), "bench version borrow failed");
        return *value.Value();
    }

    // 엔진 스크립트 id의 노출 버전이다(테이블 차례로 가져오므로 테이블 줄 번호로 찾는다).
    const PlumeScriptVersion& VersionOf(AssetId id) const noexcept {
        for (usize index = 0; index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]);
             ++index) {
            if (PlumeEngineScripts[index].id == id) {
                return Version(index);
            }
        }

        plume_compiler_test::Need(false, "bench version id is not in the engine script table");
        return Version(0);
    }

    // index번째 가져온 스크립트의 노출 버전 그래프다(저장된 그대로 — 판 올림 전).
    const nodegraph::GraphDocument& Graph(usize index) const noexcept {
        return Version(index).graph;
    }

    // index번째 가져온 스크립트의 컴파일 그래프다(포트 함수 호출 판을 올린 사본이 있으면 그 사본).
    const nodegraph::GraphDocument& CompiledGraph(usize index) const noexcept {
        return upgraded_[index].Get() != nullptr ? *upgraded_[index].Get() : Graph(index);
    }

    // index번째 가져온 스크립트의 컴파일 변수다(노출 버전 variables를 푼 목록).
    Span<const PlumeCompileVariable> Variables(usize index) const noexcept {
        return Span<const PlumeCompileVariable>(variables_[index].Data(), variables_[index].Size());
    }

    Result<PlumeResolvedScript> ResolveScript(AssetId script,
                                              Guid version) const noexcept override {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == script && (version == Guid{} || version == versionIds_[index])) {
                // 폐기 추천은 엔진 표의 패키지 경로다(쿠킹 해석기의 색인 경로와 같다 — PUD393).
                const PlumeScriptVersion& value = Version(index);
                StringView recommendation;
                if (value.deprecated && !value.deprecationRecommendation.IsNull()) {
                    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
                        if (entry.id == value.deprecationRecommendation.asset) {
                            recommendation = entry.packagePath;
                        }
                    }

                    plume_compiler_test::Need(!recommendation.IsEmpty(),
                                              "bench deprecation recommendation is not an engine "
                                              "script");
                }

                return Result<PlumeResolvedScript>::Success(PlumeResolvedScript{
                    &CompiledGraph(index), Variables(index), versionIds_[index], value.deprecated,
                    value.deprecationNote.SourcePattern(), recommendation});
            }
        }

        return Result<PlumeResolvedScript>::Failure(ErrorCode::NotFound);
    }

    plume_compiler_test::ScriptEnv env;
    bool ready = false;
    Array<RootRef<Asset>> roots;

private:
    Array<AssetId> ids_;
    Array<Guid> versionIds_;
    Array<Borrow<PlumeScript>> scripts_;
    Array<Borrow<PlumeScriptVersion>> versions_;
    Array<Array<PlumeCompileVariable>> variables_;
    Array<UniquePtr<nodegraph::GraphDocument>> upgraded_;
};

// 엔진 모듈 호출 노드다(Source 맵 입력·Dest 맵 출력, 값 입력 핀은 statics의 static 핀만 — 타입과
// 저장 값을 넣는다. 연결하지 않은 모듈 입력은 즉시 상수 Constants.<이미터>.<name>.<입력>이다).
//
// 사용 예:
//   const BenchStaticValue statics[] = {{"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, 1}};
//   BenchModuleCallStatics(doc, "EmitterState", BenchEntry(PlumeEngineScriptEmitterStateId),
//                          Span<const BenchStaticValue>(statics));
inline Guid BenchModuleCallStatics(plume_compiler_test::ScriptDoc& doc, StringView name,
                                   const PlumeEngineScriptEntry& entry,
                                   Span<const BenchStaticValue> statics) noexcept {
    Array<PlumeGraphPinSpec> inputs(doc.env.allocator);
    for (const BenchStaticValue& input : statics) {
        plume_compiler_test::Need(
            inputs.TryPushBack(PlumeGraphPinSpec{input.pin, input.type, true}).IsOk(),
            "static pin failed");
    }

    BenchAppendPortPins(inputs, entry.id);
    const Guid call = plume_compiler_test::ScriptDoc::Made(
        doc.builder.CallModule(name, entry.id, entry.versionId,
                               Span<const PlumeGraphPinSpec>(inputs.Data(), inputs.Size())),
        "module call failed");
    for (const BenchStaticValue& input : statics) {
        if (input.stored) {
            doc.SetValue(call, input.pin, plume_compiler_test::IntBytes({input.value}));
        }
    }

    return call;
}

// static bool 핀만 있는 판이다.
//
// 사용 예:
//   BenchModuleCall(doc, "SpawnRate", BenchEntry(PlumeEngineScriptSpawnRateId),
//                   {{"Use Spawn Probability", true}});
inline Guid BenchModuleCall(plume_compiler_test::ScriptDoc& doc, StringView name,
                            const PlumeEngineScriptEntry& entry,
                            std::initializer_list<BenchStaticBool> statics = {}) noexcept {
    BenchStaticValue values[BenchMaxStatics];
    plume_compiler_test::Need(statics.size() <= BenchMaxStatics, "bench call has too many statics");
    usize count = 0;
    for (const BenchStaticBool& input : statics) {
        values[count++] = BenchStaticValue{input.pin, "bool", BenchBool(input.value)};
    }

    return BenchModuleCallStatics(doc, name, entry, Span<const BenchStaticValue>(values, count));
}

// 단계 맵 사슬이다: 노드를 차례로 잇고 마지막 맵을 출력 노드에 넣는다. 잇기는 PlumeTools
// PlumeGraphChain이 한다(PUD452 — 실패는 시험 준비 실패). 지금 맵(node·pin)은 시험이 직접 읽고 바꿀
// 수 있다.
struct BenchChain {
    BenchChain(plume_compiler_test::ScriptDoc& docIn, Guid map) noexcept
        : doc(docIn), node(map), pin("Output") {
    }

    // next의 Source에 지금 맵을 넣고 next의 Dest를 다음 맵으로 둔다.
    void Then(Guid next) noexcept {
        Step([&](PlumeGraphChain& chain) noexcept { return chain.Then(next).IsOk(); });
    }

    // name(타입 type)에 저장 값 bytes를 쓴다.
    void Write(StringView name, StringView type, const Array<uint8>& bytes) noexcept {
        Step([&](PlumeGraphChain& chain) noexcept {
            return static_cast<bool>(chain.Write(name, type, bytes.View()));
        });
    }

    // static 맵 쓰기다: name(static 타입 type)에 저장 값 bytes를 쓴다(뒤 모듈의 static 읽기가
    // 받는다 — 6.12.7절 static 값 전파, 예: Particles.RotationalVelocityEnabled).
    void WriteStatic(StringView name, StringView type, const Array<uint8>& bytes) noexcept {
        Step([&](PlumeGraphChain& chain) noexcept {
            return static_cast<bool>(chain.Write(name, type, bytes.View(), true));
        });
    }

    // value 노드의 pin 출력을 target(타입 type)에 쓴다.
    void Store(Guid value, StringView valuePin, StringView target, StringView type) noexcept {
        Step([&](PlumeGraphChain& chain) noexcept {
            return static_cast<bool>(chain.Store(value, valuePin, target, type));
        });
    }

    // 지금 맵에서 from을 읽어 to(같은 타입)에 쓴다.
    void Copy(StringView from, StringView to, StringView type) noexcept {
        Step([&](PlumeGraphChain& chain) noexcept { return chain.Copy(from, to, type).IsOk(); });
    }

    void End(Guid output) noexcept {
        Step([&](PlumeGraphChain& chain) noexcept { return chain.End(output).IsOk(); });
    }

    plume_compiler_test::ScriptDoc& doc;
    Guid node;
    StringView pin;

private:
    // 지금 맵에서 사슬 한 걸음을 돌리고 새 앞을 받는다.
    template <class Fn>
    void Step(Fn&& fn) noexcept {
        PlumeGraphChain chain(doc.builder, node, pin);
        plume_compiler_test::Need(fn(chain), "bench chain step failed");
        node = chain.Front();
        pin = chain.FrontPin();
    }
};

// 모듈 입력 덮기다: value가 기본값 base와 bit로 다를 때만 chain에 name(float)으로 쓴다(같으면
// 피호출 기본값이 그대로 쓰인다).
inline void BenchWriteFloatIfChanged(BenchChain& chain, StringView name, float value,
                                     float base) noexcept {
    if (plume_compiler_test::FloatBits(value) != plume_compiler_test::FloatBits(base)) {
        chain.Write(name, "float", plume_compiler_test::FloatBytes({value}));
    }
}

// 정수형(int·bool·enum — type) 입력 덮기다: value가 base와 다를 때만 쓴다.
inline void BenchWriteIntIfChanged(BenchChain& chain, StringView name, StringView type, int32 value,
                                   int32 base) noexcept {
    if (value != base) {
        chain.Write(name, type, plume_compiler_test::IntBytes({value}));
    }
}

inline void BenchWriteBoolIfChanged(BenchChain& chain, StringView name, bool value,
                                    bool base) noexcept {
    BenchWriteIntIfChanged(chain, name, "bool", BenchBool(value), BenchBool(base));
}

// run의 인스턴스 float 열 name이 expected와 bit로 같은가. 다르면 stderr에 "label name frame"으로
// 적는다(label은 시험 이름, 예: "emitter state").
inline bool BenchInstanceFloatIs(plume_compiler_test::VmRun& run, StringView label, StringView name,
                                 float expected, usize frame) noexcept {
    const float value = run.OutFloat(name, 0, plume_compiler_test::DataRunInstanceRow);
    const bool same =
        plume_compiler_test::FloatBits(value) == plume_compiler_test::FloatBits(expected);
    if (!same) {
        fprintf(stderr, "%.*s %.*s frame %u: %.9g expected %.9g\n",
                static_cast<int>(label.ByteCount()), label.Data(),
                static_cast<int>(name.ByteCount()), name.Data(), static_cast<uint32>(frame), value,
                expected);
    }

    return same;
}

// run의 인스턴스 정수형 열(int·bool·enum) name이 expected인가(bool은 BenchBool 값으로 비교).
inline bool BenchInstanceIntIs(plume_compiler_test::VmRun& run, StringView label, StringView name,
                               int32 expected, usize frame) noexcept {
    const int32 value = run.OutInt(name, 0, plume_compiler_test::DataRunInstanceRow);
    const bool same = value == expected;
    if (!same) {
        fprintf(stderr, "%.*s %.*s frame %u: %d expected %d\n", static_cast<int>(label.ByteCount()),
                label.Data(), static_cast<int>(name.ByteCount()), name.Data(),
                static_cast<uint32>(frame), value, expected);
    }

    return same;
}

// run의 layout에 열 name이 있는가. 없고 required면 stderr에 "label name: column missing"을 적는다.
inline bool BenchHasColumn(plume_compiler_test::VmRun& run, StringView label, StringView name,
                           bool required) noexcept {
    const bool present = static_cast<bool>(run.layout.FindVariable(name));
    if (!present && required) {
        fprintf(stderr, "%.*s %.*s: column missing\n", static_cast<int>(label.ByteCount()),
                label.Data(), static_cast<int>(name.ByteCount()), name.Data());
    }

    return present;
}

// 인스턴스 float 열 name이 expected와 bit로 같은가. 열이 없으면 required일 때만 실패다(모듈이 쓰지
// 않는 길 — 있으면 비교한다). 예: BenchColumnFloatIs(run, "system state", "System.Age", 0.5f, 3).
inline bool BenchColumnFloatIs(plume_compiler_test::VmRun& run, StringView label, StringView name,
                               float expected, usize frame, bool required = true) noexcept {
    if (!BenchHasColumn(run, label, name, required)) {
        return !required;
    }

    return BenchInstanceFloatIs(run, label, name, expected, frame);
}

// 인스턴스 정수형 열(int·bool·enum) name이 expected인가. 열이 없으면 실패다.
inline bool BenchColumnIntIs(plume_compiler_test::VmRun& run, StringView label, StringView name,
                             int32 expected, usize frame) noexcept {
    return BenchHasColumn(run, label, name, true) &&
           BenchInstanceIntIs(run, label, name, expected, frame);
}

// 엔진 값 함수다: Engine.DeltaTime만 BenchDeltaTime, 나머지 엔진·User 값은 0이다.
inline uint32 BenchValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine && name == "Engine.DeltaTime" && component == 0) {
        return plume_compiler_test::FloatBits(BenchDeltaTime);
    }

    return 0;
}

// message의 callPath 첫 원소다(비면 0).
inline Guid BenchCallHead(const PlumeCompileMessage& message) noexcept {
    return message.callPath.IsEmpty() ? Guid{} : message.callPath[0];
}

// 시스템을 합성하고 결과 형식을 쓴 뒤(values가 있으면 즉시 상수 값을 입힘) 다시 읽는다. 메시지는
// 컴파일 다음 값 입히기 차례의 code다.
struct BenchCompile {
    BenchCompile(ModuleBench& bench, plume_compiler_test::SystemDoc& system,
                 Span<const PlumeSystemCompileEmitter> emitters,
                 Span<const PlumeCompileConstant> values = {}) noexcept
        : BenchCompile(bench, BenchRequest(bench, system, emitters), values) {
    }

    // 요청을 그대로 컴파일한다(해석기는 요청 scripts — 시험 시스템 문서가 SystemDoc이 아닐 때).
    BenchCompile(ModuleBench& bench, const PlumeSystemCompileRequest& request,
                 Span<const PlumeCompileConstant> values = {}) noexcept
        : bytes(bench.env.allocator), messages(bench.env.allocator), subjects(bench.env.allocator),
          nodes(bench.env.allocator), callHeads(bench.env.allocator),
          particleUpdateTags(bench.env.allocator), places(bench.env.allocator) {
        // 컴파일·형식 쓰기·값 입히기·읽기는 시험 대상이다 — 실패는 CHECK로 그 시험의 실패가 되고
        // succeeded가 거짓으로 끝난다(시험은 REQUIRE(succeeded)로 멈춘다).
        auto compiled = CompilePlumeSystem(request);
        CHECK(static_cast<bool>(compiled));
        if (!compiled) {
            return;
        }

        succeeded = compiled.Value().succeeded;
        // 시험은 code만 비교하고, subject는 깨끗해야 할 컴파일이 깨끗하지 않을 때 원인 진단에 쓴다
        // (PrintMessages).
        for (const PlumeCompileMessage& message : compiled.Value().messages) {
            String subject(bench.env.allocator);
            plume_compiler_test::Need(subject.TryAssign(message.subject.View()).IsOk() &&
                                          messages.TryPushBack(message.code).IsOk() &&
                                          subjects.TryPushBack(Move(subject)).IsOk() &&
                                          nodes.TryPushBack(message.node).IsOk() &&
                                          callHeads.TryPushBack(BenchCallHead(message)).IsOk() &&
                                          places.TryPushBack(BenchPlace(bench, message)).IsOk(),
                                      "bench messages failed");
        }

        if (!succeeded) {
            return;
        }

        succeeded = false;
        const bool written =
            static_cast<bool>(WritePlumeCompiledSystemData(compiled.Value(), bytes));
        CHECK(written);
        if (!written) {
            return;
        }

        Array<PlumeCompileMessage> applied(bench.env.allocator);
        const bool appliedOk =
            static_cast<bool>(ApplyPlumeLiveConstantValues(bytes.View(), values, applied));
        CHECK(appliedOk);
        if (!appliedOk) {
            return;
        }

        for (const PlumeCompileMessage& message : applied) {
            String subject(bench.env.allocator);
            plume_compiler_test::Need(subject.TryAssign(message.subject.View()).IsOk() &&
                                          messages.TryPushBack(message.code).IsOk() &&
                                          subjects.TryPushBack(Move(subject)).IsOk() &&
                                          nodes.TryPushBack(message.node).IsOk() &&
                                          callHeads.TryPushBack(BenchCallHead(message)).IsOk() &&
                                          places.TryPushBack(BenchPlace(bench, message)).IsOk(),
                                      "bench messages failed");
        }

        const bool read = static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data));
        CHECK(read);
        CHECK(!read || data.emitters.Size() > 0);
        succeeded = read && data.emitters.Size() > 0;
        // 컴파일 태그는 결과 형식에 아직 담기지 않는다(PUO19) — 합성 결과에서 보관한다.
        if (succeeded && !compiled.Value().emitters.IsEmpty()) {
            particleUpdateTags = Move(compiled.Value().emitters[0].particleUpdate.compileTags);
        }
    }

    // system의 해석기를 bench로 둔 요청이다.
    static PlumeSystemCompileRequest
    BenchRequest(ModuleBench& bench, plume_compiler_test::SystemDoc& system,
                 Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        system.scripts = &bench;
        return system.Request(bench.env, emitters);
    }

    // 메시지에 code가 있는가.
    bool Has(PlumeCompileMessageCode code) const noexcept {
        for (const PlumeCompileMessageCode message : messages) {
            if (message == code) {
                return true;
            }
        }

        return false;
    }

    // 메시지마다 code와 subject를 stderr에 찍는다(깨끗해야 할 컴파일이 실패한 원인 진단용).
    void PrintMessages() const noexcept {
        for (usize index = 0; index < messages.Size(); ++index) {
            const StringView subject = subjects[index].View();
            const StringView place = places[index].View();
            fprintf(stderr, "bench message %u \"%.*s\" %.*s\n",
                    static_cast<uint32>(messages[index]), static_cast<int>(subject.ByteCount()),
                    subject.Data(), static_cast<int>(place.ByteCount()), place.Data());
        }
    }

    // 메시지 자리 글이다(노드·핀·단계 역할·호출 경로 — 원인 진단에 쓴다).
    static String BenchPlace(ModuleBench& bench, const PlumeCompileMessage& message) noexcept {
        auto lease = bench.env.names.Acquire(message.pin);
        const StringView pin = lease ? lease.Value().View() : StringView("?");
        auto text = TryFormat(bench.env.allocator, "node {} pin \"{}\" role {} path", message.node,
                              pin, static_cast<uint32>(message.role));
        plume_compiler_test::Need(static_cast<bool>(text), "bench message place failed");
        String place = Move(text.Value());
        for (const Guid& call : message.callPath) {
            auto step = TryFormat(bench.env.allocator, " {}", call);
            plume_compiler_test::Need(step && place.TryAppend(step.Value().View()).IsOk(),
                                      "bench message place failed");
        }

        return place;
    }

    bool succeeded = false;
    Array<uint8> bytes;
    Array<PlumeCompileMessageCode> messages;
    // messages와 같은 차례의 subject다.
    Array<String> subjects;
    // messages와 같은 차례의 메시지 노드다(그 노드가 있는 그래프의 id — 호출 안 노드는 피호출
    // 그래프 노드).
    Array<Guid> nodes;
    // messages와 같은 차례의 callPath 첫 원소다(단계 틀의 모듈 호출 노드 — 어느 모듈에서 났는지,
    // callPath가 비면 0).
    Array<Guid> callHeads;
    // 첫 이미터 입자 갱신 단계의 컴파일 태그다(06.12.20 PUD118 — 합성이 성공했을 때).
    Array<PlumeCompileTag> particleUpdateTags;
    // messages와 같은 차례의 자리 글이다(BenchPlace).
    Array<String> places;
    PlumeCompiledSystemData data;
};

// 읽은 시스템의 첫 이미터다(BenchCompile이 이미터가 있는지 판정한 뒤에만 부른다 — 없으면 준비
// 실패).
inline const PlumeCompiledEmitterData&
BenchFirstEmitter(const PlumeCompiledSystemData& data) noexcept {
    plume_compiler_test::Need(data.emitters.Size() > 0, "bench system has no emitter");
    return data.emitters[0];
}

// 읽은 시스템의 시스템 생성 → 갱신 → 첫 이미터의 입자 생성 → 갱신을 돌린다(생성은 BenchRows행).
// values는 DataRunFill 값 함수다(없으면 BenchValues).
struct BenchExecution {
    explicit BenchExecution(const PlumeCompiledSystemData& data) noexcept
        : BenchExecution(data, BenchValues) {
    }

    template <typename Values>
    BenchExecution(const PlumeCompiledSystemData& data, const Values& values) noexcept
        : systemSpawn(data.systemSpawn, data.instanceLayout, BenchInstanceRows),
          systemUpdate(data.systemUpdate, data.instanceLayout, BenchInstanceRows),
          particleSpawn(BenchFirstEmitter(data).particleSpawn,
                        BenchFirstEmitter(data).particleLayout, BenchRows),
          particleUpdate(BenchFirstEmitter(data).particleUpdate,
                         BenchFirstEmitter(data).particleLayout, BenchRows) {
        const PlumeDataSetLayout& particles = BenchFirstEmitter(data).particleLayout;
        plume_compiler_test::DataRunFill(systemSpawn, data, nullptr, values);
        systemSpawn.Execute();
        plume_compiler_test::VmRunCarry(systemSpawn, systemUpdate, data.instanceLayout,
                                        BenchInstanceRows);
        plume_compiler_test::DataRunFill(systemUpdate, data, nullptr, values);
        systemUpdate.Execute();
        plume_compiler_test::DataRunFill(particleSpawn, data, &systemUpdate, values);
        particleSpawn.Execute();
        plume_compiler_test::VmRunCarry(particleSpawn, particleUpdate, particles, BenchRows);
        plume_compiler_test::DataRunFill(particleUpdate, data, &systemUpdate, values);
        particleUpdate.Execute();
    }

    plume_compiler_test::DataRun systemSpawn;
    plume_compiler_test::DataRun systemUpdate;
    plume_compiler_test::DataRun particleSpawn;
    plume_compiler_test::DataRun particleUpdate;
};

// 시스템 생성 사슬에 호출을 넣는 시스템 문서다(SystemDoc과 같은 모양: 실행 상태 쓰기 → 시험 사슬 →
// EmitterRef → 출력, 갱신은 EmitterRef만).
struct BenchStageSystemDoc {
    explicit BenchStageSystemDoc(plume_compiler_test::ScriptEnv& env) noexcept
        : doc(env), map(doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter)),
          spawn(doc.Output(PlumeScriptRole::SystemSpawn)), chain(doc, map) {
        chain.Write("System.ExecutionState", PlumeExecutionStateTypeName,
                    plume_compiler_test::IntBytes({0}));
    }

    // 이미터 하나 또는 둘(emitters 수 — StageEmitterId 0·1)의 EmitterRef를 사슬에 잇는다.
    PlumeSystemCompileRequest Request(ModuleBench& bench,
                                      Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        const Guid spawnFirst = plume_compiler_test::StageEmitterRef(
            doc, plume_compiler_test::StageEmitterId(0), PlumeScriptRole::EmitterSpawn);
        const Guid updateFirst = plume_compiler_test::StageEmitterRef(
            doc, plume_compiler_test::StageEmitterId(0), PlumeScriptRole::EmitterUpdate);
        Guid update;
        if (emitters.Size() > 1) {
            const Guid spawnSecond = plume_compiler_test::StageEmitterRef(
                doc, plume_compiler_test::StageEmitterId(1), PlumeScriptRole::EmitterSpawn);
            const Guid updateSecond = plume_compiler_test::StageEmitterRef(
                doc, plume_compiler_test::StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
            plume_compiler_test::StageChain(doc, chain.node, chain.pin, {spawnFirst, spawnSecond},
                                            spawn);
            update = plume_compiler_test::StageSystem(doc, PlumeScriptRole::SystemUpdate,
                                                      {updateFirst, updateSecond});
        } else {
            plume_compiler_test::StageChain(doc, chain.node, chain.pin, {spawnFirst}, spawn);
            update =
                plume_compiler_test::StageSystem(doc, PlumeScriptRole::SystemUpdate, {updateFirst});
        }
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, bench.env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.scripts = &bench;
        return request;
    }

    plume_compiler_test::ScriptDoc doc;
    Guid map;
    Guid spawn;
    BenchChain chain;
};

// 시스템 생성·갱신을 한 번 돌린 실행이다(입자 단계 uniform의 인스턴스 근원 — engine은
// DataRunFill 값 함수).
struct BenchSystemRun {
    template <typename Values>
    BenchSystemRun(const PlumeCompiledSystemData& data, const Values& engine) noexcept
        : spawn(data.systemSpawn, data.instanceLayout, BenchInstanceRows),
          update(data.systemUpdate, data.instanceLayout, BenchInstanceRows) {
        plume_compiler_test::DataRunFill(spawn, data, nullptr, engine);
        spawn.Execute();
        plume_compiler_test::VmRunCarry(spawn, update, data.instanceLayout, BenchInstanceRows);
        plume_compiler_test::DataRunFill(update, data, nullptr, engine);
        update.Execute();
    }

    plume_compiler_test::DataRun spawn;
    plume_compiler_test::DataRun update;
};

// 시스템 갱신 실행 instance의 인스턴스 속성 열(행 하나)을 value로 둔다: 첫 이미터 입자 갱신
// uniform uniformName의 근원 열이다(예: "Emitter.ExecutionState"). 그 uniform이 없거나 근원이 int
// 인스턴스 속성이 아니면 거짓이다.
inline bool BenchSetInstanceInt(const PlumeCompiledSystemData& data,
                                plume_compiler_test::VmRun& instance, StringView uniformName,
                                int32 value) noexcept {
    for (const PlumeCompiledUniformData& uniform :
         BenchFirstEmitter(data).particleUpdate.uniforms) {
        if (uniform.name.View() != uniformName) {
            continue;
        }

        if (uniform.source.kind != PlumeUniformSourceKind::InstanceAttribute) {
            return false;
        }

        const PlumeDataSetVariable variable = data.instanceLayout.Variable(uniform.source.index);
        if (variable.int32Count == 0) {
            return false;
        }

        instance.data.intOut[variable.int32Start][plume_compiler_test::DataRunInstanceRow] =
            static_cast<uint32>(value);
        return true;
    }

    return false;
}

// 실행 run의 프로그램이 출력 data set 0의 kind 열 count개를 모두 쓰는가. 프로그램의 그 kind 출력
// 수가 count와 다르면 거짓이다(WritesOutput은 범위를 보지 않으므로 먼저 맞춘다).
inline bool BenchWritesColumns(const plume_compiler_test::VmRun& run, PlumeVmComponentKind kind,
                               uint32 count) noexcept {
    if (run.program.DataSetCount() == 0 ||
        run.program.DataSet(0).outputs[static_cast<uint32>(kind)] != count) {
        return false;
    }

    for (uint32 component = 0; component < count; ++component) {
        if (!run.program.WritesOutput(0, kind, component)) {
            return false;
        }
    }

    return true;
}

// 입자 갱신 실행 run이 입자 layout 열을 모두 쓰는가(여러 프레임 bench의 가정 — VM은 쓰는 열만
// 남은 행 쪽으로 당기므로, 쓰지 않는 열이 있으면 지운 행 뒤 그 열이 어긋난다).
inline bool BenchWritesEveryColumn(const plume_compiler_test::VmRun& run,
                                   const PlumeDataSetLayout& layout) noexcept {
    return BenchWritesColumns(run, PlumeVmComponentKind::Float, layout.FloatComponentCount()) &&
           BenchWritesColumns(run, PlumeVmComponentKind::Int32, layout.Int32ComponentCount()) &&
           BenchWritesColumns(run, PlumeVmComponentKind::Half, layout.HalfComponentCount());
}

// 여러 프레임 실행의 한 프레임이다(BenchFrames가 부른다): prepare(frame, 시스템 갱신 실행)로
// 인스턴스 값을 고치고, previous의 앞 rows행을 새 입자 갱신 실행으로 옮겨 돌리고 visit(frame,
// 실행, 살아 남은 행 수)을 부른 뒤 다음 프레임으로 간다.
template <typename Values, typename Prepare, typename Visit>
void BenchFrame(const PlumeCompiledSystemData& data, const Values& values,
                plume_compiler_test::VmRun& instance, plume_compiler_test::VmRun& previous,
                usize rows, usize frame, usize frames, const Prepare& prepare,
                const Visit& visit) noexcept {
    if (frame == frames || rows == 0) {
        return;
    }

    const PlumeCompiledEmitterData& emitter = BenchFirstEmitter(data);
    prepare(frame, instance);
    plume_compiler_test::DataRun run(emitter.particleUpdate, emitter.particleLayout, rows);
    plume_compiler_test::Need(BenchWritesEveryColumn(run, emitter.particleLayout),
                              "bench frame update leaves a particle column unwritten");
    plume_compiler_test::VmRunCarry(previous, run, emitter.particleLayout, rows);
    plume_compiler_test::DataRunFill(run, data, &instance, values);
    const int32 alive = run.Execute().outputCount[0];
    plume_compiler_test::Need(alive >= 0 && static_cast<usize>(alive) <= rows,
                              "bench frame kept more rows than it ran");
    visit(frame, run, static_cast<usize>(alive));
    BenchFrame(data, values, instance, run, static_cast<usize>(alive), frame + 1, frames, prepare,
               visit);
}

// 여러 프레임 실행이다(06.12.20-UpdateForceModules.ko.md "여러 프레임 bench"): 시스템 생성·갱신을
// 한 번 돌리고 입자 생성(BenchRows행)을 한 번, 입자 갱신을 frames번 돈다. prepare(frame, 시스템
// 갱신 실행)는 입자 갱신 프레임마다 그 프레임을 돌기 전에 불려 인스턴스 값을 고친다(프레임 사이에
// 실행 상태가 바뀌는 경우 — 입자 생성은 고치지 않은 값을 읽는다). VM은 죽은 행(DataInstance.Alive
// 거짓)을 지우고 남은 행을 차례대로 앞으로 모은다 — 다음 프레임은 남은 행만 옮긴다. 그래서 입자
// 갱신이 입자 열을 모두 써야 한다(아니면 Need로 멈춘다). visit(frame, 실행, 살아 남은 행 수)은
// 프레임마다(0부터) 불리고, 남은 행이 없으면 거기서 멈춘다. values는 DataRunFill 값 함수다.
//
// 사용 예:
//   BenchFrames(compiled.data, BenchValues, 8, [](usize, VmRun&) {}, [&](usize frame, VmRun& run,
//   usize alive) { ... });
//
// spawned(입자 생성 실행, 생성된 행 수)를 받는 판은 첫 프레임 전에 그것을 부른다(사슬 시험이
// 비결정 생성 값을 읽는다 — 06.12.20절 "PU4f3e 사슬 golden" bench).
template <typename Values, typename Prepare, typename Spawned, typename Visit>
void BenchFrames(const PlumeCompiledSystemData& data, const Values& values, usize frames,
                 const Prepare& prepare, const Spawned& spawned, const Visit& visit) noexcept {
    BenchSystemRun system(data, values);
    const PlumeCompiledEmitterData& emitter = BenchFirstEmitter(data);
    plume_compiler_test::DataRun spawn(emitter.particleSpawn, emitter.particleLayout, BenchRows);
    plume_compiler_test::DataRunFill(spawn, data, &system.update, values);
    const int32 born = spawn.Execute().outputCount[0];
    plume_compiler_test::Need(born >= 0 && static_cast<usize>(born) <= BenchRows,
                              "bench spawn kept more rows than it ran");
    spawned(spawn, static_cast<usize>(born));
    BenchFrame(data, values, system.update, spawn, static_cast<usize>(born), 0, frames, prepare,
               visit);
}

template <typename Values, typename Prepare, typename Visit>
void BenchFrames(const PlumeCompiledSystemData& data, const Values& values, usize frames,
                 const Prepare& prepare, const Visit& visit) noexcept {
    BenchFrames(
        data, values, frames, prepare, [](plume_compiler_test::VmRun&, usize) noexcept {}, visit);
}

// 시스템 여러 프레임 실행이다(06.12.23-EmitterSpawnModules.ko.md "시스템 여러 프레임 bench"):
// 시스템 생성을 한 번 돌리고 시스템 갱신을 frames번 돈다. 프레임마다 앞 실행의 인스턴스 행을 새
// 갱신 실행의 입력으로 옮기고(VmRunCarry) prepare(frame, 실행)를 불러 그 프레임 입력 열과 값 함수가
// 읽는 프레임 값을 고친 뒤, values로 uniform을 채워 돌리고 visit(frame, 실행)을 부른다(frame은
// 0부터). 입자 단계는 돌리지 않는다(생성 수 소비는 PU5 런타임). values는 DataRunFill 값
// 함수다(시스템 생성은 prepare 전 값으로 채운다). 짝·홀 프레임이 실행 둘을 번갈아 다시 쓰므로
// 시스템 갱신이 인스턴스 열을 모두 써야 한다(아니면 Need로 멈춘다 — 쓰지 않은 열은 두 프레임 앞
// 값이 남는다).
//
// 사용 예:
//   usize current = 0;
//   BenchSystemFrames(compiled.data, values, 5, [&](usize frame, VmRun&) { current = frame; },
//                     [&](usize frame, VmRun& run) { ... run.OutInt("A.Info", 0, 0) ... });
template <typename Values, typename Prepare, typename Visit>
void BenchSystemFrames(const PlumeCompiledSystemData& data, const Values& values, usize frames,
                       const Prepare& prepare, const Visit& visit) noexcept {
    plume_compiler_test::DataRun spawn(data.systemSpawn, data.instanceLayout, BenchInstanceRows);
    plume_compiler_test::DataRunFill(spawn, data, nullptr, values);
    spawn.Execute();
    plume_compiler_test::DataRun even(data.systemUpdate, data.instanceLayout, BenchInstanceRows);
    plume_compiler_test::DataRun odd(data.systemUpdate, data.instanceLayout, BenchInstanceRows);
    plume_compiler_test::Need(BenchWritesEveryColumn(even, data.instanceLayout),
                              "bench system update leaves an instance column unwritten");
    plume_compiler_test::VmRun* previous = &spawn;
    for (usize frame = 0; frame < frames; ++frame) {
        plume_compiler_test::DataRun& run = frame % 2 == 0 ? even : odd;
        plume_compiler_test::VmRunCarry(*previous, run, data.instanceLayout, BenchInstanceRows);
        prepare(frame, static_cast<plume_compiler_test::VmRun&>(run));
        plume_compiler_test::DataRunFill(run, data, nullptr, values);
        run.Execute();
        visit(frame, static_cast<plume_compiler_test::VmRun&>(run));
        previous = &run;
    }
}

} // namespace rocks::plume_cook_test
