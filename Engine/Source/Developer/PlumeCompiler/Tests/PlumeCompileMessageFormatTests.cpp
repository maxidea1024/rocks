#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Localization/TextContext.h>
#include <PlumeCompiler/PlumeCompileMessageFormat.h>
#include <TestSupport/Test.h>

// PU4e5b 메시지 문구 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e5 구현 결정, 시험 목록 06.12.12절): code마다 Loc 문구가 있고 {Name} 자리에 subject가 글자
// 그대로 들어가며, 따옴표로 싼 자리는 따옴표 하나로 보인다. 모르는 code는 빈 Text다.
namespace rocks::plume_compiler_test {

namespace {

constexpr StringView FormatSubject = "Subject";
constexpr StringView FormatNameArgument = "{Name}";

// code·subject 메시지를 원문 문맥으로 푼 글이다(풀지 못하면 빈 글).
String FormatResolved(PlumeCompileMessageCode code, StringView subject, StringView detail = {},
                      StringView suggestion = {}) noexcept {
    PlumeCompileMessage message(TestAllocator());
    message.code = code;
    message.severity = PlumeCompileMessageSeverity(code);
    Need(message.subject.TryAppend(subject).IsOk() && message.detail.TryAppend(detail).IsOk() &&
             message.suggestion.TryAppend(suggestion).IsOk(),
         "subject failed");
    SourceTextContextProvider source;
    auto resolved = ResolveText(FormatPlumeCompileMessage(message), source.Acquire());
    String text(TestAllocator());
    if (resolved) {
        Need(text.TryAppend(resolved.Value().value.View()).IsOk(), "text failed");
    }

    return text;
}

} // namespace

TEST(PlumeCompiler_CompileMessageFormatAllCodes) {
    // code마다 문구가 있고, 틀에 {Name}이 있으면 subject가 들어가며 푼 글에 서식 자리가 남지
    // 않는다.
    for (uint32 index = 0; index < PlumeCompileMessageCodeCount; ++index) {
        const auto code = static_cast<PlumeCompileMessageCode>(index);
        const String text = FormatResolved(code, FormatSubject);
        CHECK(!text.IsEmpty());
        CHECK(!text.View().Contains(FormatNameArgument, StringComparison::CaseSensitive));
        const bool named = PlumeCompileMessageText(code).Contains(FormatNameArgument,
                                                                  StringComparison::CaseSensitive);
        CHECK(text.View().Contains(FormatSubject, StringComparison::CaseSensitive) == named);
    }
}

TEST(PlumeCompiler_CompileMessageFormatText) {
    // 따옴표로 싼 자리(''{Name}'')는 따옴표 하나로 보이고, subject의 중괄호·따옴표는 글자 그대로다.
    // 인자 없는 틀은 원문 그대로, 모르는 code는 빈 Text다.
    using Code = PlumeCompileMessageCode;
    CHECK(PlumeCompileMessageText(Code::CodeSyntax) == "Plume code syntax error near ''{Name}''");
    CHECK(FormatResolved(Code::CodeSyntax, "+").View() == "Plume code syntax error near '+'");
    CHECK(FormatResolved(Code::CodeUnknownName, "a{b}'c").View() ==
          "Unknown name 'a{b}'c' in Plume code");
    CHECK(FormatResolved(Code::UnsupportedNode, "Foo").View() == "Node Foo can't be compiled yet");
    CHECK(FormatResolved(Code::GraphCycle, "Ignored").View() == "The graph contains a cycle");
    CHECK(FormatResolved(Code::PersistentIdsRequired, "Ignored")
              .View()
              .Contains("the 'Requires persistent IDs' option", StringComparison::CaseSensitive));
    PlumeCompileMessage unknown(TestAllocator());
    unknown.code = static_cast<PlumeCompileMessageCode>(PlumeCompileMessageCodeCount);
    CHECK(FormatPlumeCompileMessage(unknown).IsEmpty());
}

TEST(PlumeCompiler_CompileMessageFormatScriptDeprecated) {
    // 폐기 호출 문구는 UE GetFormattedDeprecationMessage 넷과 같다(09.21.14절 PUD393 — 이유만 있을
    // 때 UE 끝 빈칸은 뺀다, 이유·추천의 중괄호는 글자 그대로). Warning이다.
    using Code = PlumeCompileMessageCode;
    CHECK(PlumeCompileMessageSeverity(Code::ScriptDeprecated) == PlumeCompileSeverity::Warning);
    CHECK(FormatResolved(Code::ScriptDeprecated, "Old").View() ==
          "Function call \"Old\" is deprecated. No recommendation was provided.");
    CHECK(FormatResolved(Code::ScriptDeprecated, "Old", "Too slow").View() ==
          "Function call \"Old\" is deprecated. Reason:\nToo slow");
    CHECK(FormatResolved(Code::ScriptDeprecated, "Old", "", "/Engine/Plume/New").View() ==
          "Function call \"Old\" is deprecated. Please use /Engine/Plume/New instead.");
    CHECK(FormatResolved(Code::ScriptDeprecated, "Old", "Use {New}", "/Engine/Plume/New").View() ==
          "Function call \"Old\" is deprecated. Reason:\nUse {New}.\nPlease use /Engine/Plume/New "
          "instead.");

    // 영어 원문 틀(쿠킹 로그가 쓴다)도 이유·추천 유무로 같은 넷 중 하나를 고른다.
    PlumeCompileMessage message(TestAllocator());
    message.code = Code::ScriptDeprecated;
    CHECK(PlumeCompileMessageSourceText(message) ==
          PlumeCompileMessageText(Code::ScriptDeprecated));
    Need(message.suggestion.TryAppend("/Engine/Plume/New").IsOk(), "suggestion failed");
    CHECK(PlumeCompileMessageSourceText(message) ==
          "Function call \"{Name}\" is deprecated. Please use {Suggestion} instead.");
    Need(message.detail.TryAppend("Why").IsOk(), "detail failed");
    CHECK(PlumeCompileMessageSourceText(message) ==
          "Function call \"{Name}\" is deprecated. Reason:\n{Detail}.\nPlease use {Suggestion} "
          "instead.");
    message.suggestion.Clear();
    CHECK(PlumeCompileMessageSourceText(message) ==
          "Function call \"{Name}\" is deprecated. Reason:\n{Detail}");
    message.code = Code::CodeSyntax;
    CHECK(PlumeCompileMessageSourceText(message) == PlumeCompileMessageText(Code::CodeSyntax));
}

TEST(PlumeCompiler_CompileMessageFormatPortText) {
    // PU8b1 포트 메시지 열 개의 문구 golden이다(9.8.10절 —
    // Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md).
    using Code = PlumeCompileMessageCode;
    struct PortText {
        Code code;
        StringView subject;
        StringView text;
    };

    const PortText expected[] = {
        {Code::PortTypeUnknown, "PlumeNoSuchPort",
         "Port type PlumeNoSuchPort is not a registered data port type"},
        {Code::PortFunctionUnknown, "scale",
         "Port function scale does not exist on this port type"},
        {Code::PortFunctionVersionMismatch, "Scale",
         "Port function Scale is out of date; upgrade the call before compiling"},
        {Code::PortFunctionVersionNewer, "Scale",
         "Port function Scale was made by a newer version of the port; this engine cannot "
         "compile it"},
        {Code::PortFunctionTargetUnsupported, "GpuOnly",
         "Port function GpuOnly is not available on this simulation target"},
        {Code::PortFunctionRoleUnsupported, "Emit",
         "Port function Emit cannot be called in this script stage"},
        {Code::PortSpecifierInvalid, "Mode",
         "Port function specifier Mode is unknown or set more than once"},
        {Code::PortCallUnbound, "Fixture",
         "Port function call pin Fixture is not connected to a port"},
        {Code::PortValueMissing, "Local.Fx",
         "No port value is available for Local.Fx; connect or write a port before using it"},
        {Code::PortParameterUnbound, "User.Fx",
         "Port parameter User.Fx is not declared by the system"},
    };

    for (const PortText& entry : expected) {
        CHECK(FormatResolved(entry.code, entry.subject).View() == entry.text);
        CHECK(PlumeCompileMessageSeverity(entry.code) == PlumeCompileSeverity::Error);
    }
}

TEST(PlumeCompiler_CompileMessageFormatPortSourceText) {
    // PU8c1 포트 근원 풀이 메시지 셋의 문구 golden이다(9.9.7절 —
    // Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md).
    using Code = PlumeCompileMessageCode;
    struct PortText {
        Code code;
        StringView subject;
        StringView text;
    };

    const PortText expected[] = {
        {Code::PortParameterUnwritten, "System.Fx",
         "Port parameter System.Fx is read but nothing writes it"},
        {Code::PortParameterAssignedTwice, "System.Fx",
         "Port parameter System.Fx is given two different port values"},
        {Code::PortParameterBindingCycle, "System.A",
         "Port parameter System.A is part of a binding cycle"},
        {Code::PortUserParameterNotAllowed, "User.Info",
         "User parameter User.Info has a port type that cannot be a user parameter"},
        {Code::PortNamespaceNotAllowed, "System.Info",
         "Port parameter System.Info has a port type that cannot be in the System namespace"},
        {Code::PortCompileTagPrefixMissing, "DrawLinePersistent",
         "Port function DrawLinePersistent needs a non-empty Identifier to name its compile tags"},
    };

    for (const PortText& entry : expected) {
        CHECK(FormatResolved(entry.code, entry.subject).View() == entry.text);
        CHECK(PlumeCompileMessageSeverity(entry.code) == PlumeCompileSeverity::Error);
    }

    // 포트 code 뒤에는 폐기 호출 경고(ScriptDeprecated — 09.21.14절 PUD393), GPU 실행 전 경고
    // (GpuSimulationNotAvailable — 08.27.1절), 시뮬레이션 단계 요청 code 다섯(08.32.4절)과 단계
    // 결과 정보 code 셋(08.32.6절), 매개변수 컬렉션 code 둘(12.11.5절)만 있다.
    CHECK(PlumeCompileMessageCodeCount == 118);
    CHECK(PlumeCompileMessageCodeCount ==
          static_cast<uint32>(Code::ParameterCollectionParameterMissing) + 1);
    CHECK(static_cast<uint32>(Code::ParameterCollectionParameterMissing) ==
          static_cast<uint32>(Code::ParameterCollectionNotFound) + 1);
    CHECK(static_cast<uint32>(Code::ParameterCollectionNotFound) ==
          static_cast<uint32>(Code::ParticleStateAttributeMissing) + 1);
    CHECK(static_cast<uint32>(Code::ParticleStateAttributeMissing) ==
          static_cast<uint32>(Code::ParticleStateIterationInvalid) + 1);
    CHECK(static_cast<uint32>(Code::ParticleStateIterationInvalid) ==
          static_cast<uint32>(Code::StageStaticBindingNotFound) + 1);
    CHECK(static_cast<uint32>(Code::StageStaticBindingNotFound) ==
          static_cast<uint32>(Code::InvalidSimStageLoop) + 1);
    CHECK(static_cast<uint32>(Code::InvalidSimStageLoop) ==
          static_cast<uint32>(Code::IterationPortUnsupported) + 1);
    CHECK(static_cast<uint32>(Code::IterationPortUnsupported) ==
          static_cast<uint32>(Code::IterationPortMissing) + 1);
    CHECK(static_cast<uint32>(Code::IterationPortMissing) ==
          static_cast<uint32>(Code::TooManySimulationStages) + 1);
    CHECK(static_cast<uint32>(Code::TooManySimulationStages) ==
          static_cast<uint32>(Code::SimulationStagesNotSupportedOnCpu) + 1);
    CHECK(static_cast<uint32>(Code::SimulationStagesNotSupportedOnCpu) ==
          static_cast<uint32>(Code::GpuSimulationNotAvailable) + 1);
    CHECK(static_cast<uint32>(Code::GpuSimulationNotAvailable) ==
          static_cast<uint32>(Code::ScriptDeprecated) + 1);
    CHECK(static_cast<uint32>(Code::ScriptDeprecated) ==
          static_cast<uint32>(Code::PortCompileTagPrefixMissing) + 1);
}

TEST(PlumeCompiler_CompileMessageFormatGpuSimulationNotAvailable) {
    // GPU 실행 전 경고 문구 golden이다(08.27.1절 8항 — Warning, subject 이미터 이름).
    using Code = PlumeCompileMessageCode;
    CHECK(PlumeCompileMessageSeverity(Code::GpuSimulationNotAvailable) ==
          PlumeCompileSeverity::Warning);
    CHECK(FormatResolved(Code::GpuSimulationNotAvailable, "Sparks").View() ==
          "Emitter Sparks uses GPU simulation, which does not run yet; the emitter is disabled at "
          "run time");
}

TEST(PlumeCompiler_CompileMessageFormatSimStages) {
    // 시뮬레이션 단계 code 여덟의 문구 golden이다(08.32.4절·8.32.6절 — 모두 Error). 묶음 오류는
    // {Detail}에 이유가 들어간다.
    using Code = PlumeCompileMessageCode;
    struct StageText {
        Code code;
        StringView subject;
        StringView text;
    };

    constexpr StageText expected[] = {
        {Code::SimulationStagesNotSupportedOnCpu, "Pressure",
         "Simulation stages are not supported on CPU; disable simulation stage Pressure or use "
         "GPU simulation"},
        {Code::TooManySimulationStages, "Fluid",
         "Emitter Fluid has more than 100 enabled simulation stages"},
        {Code::IterationPortMissing, "Pressure",
         "Simulation stage Pressure iterates over a data port, but no data port is bound"},
        {Code::IterationPortUnsupported, "Grid",
         "Data port Grid can't be iterated by a simulation stage"},
        {Code::StageStaticBindingNotFound, "Fluid.GridThreads",
         "Simulation stage thread count is bound to static variable Fluid.GridThreads, which no "
         "system or emitter script writes"},
        {Code::ParticleStateIterationInvalid, "Pressure",
         "Simulation stage Pressure can't use particle state iteration because it doesn't update "
         "its particles in place"},
        {Code::ParticleStateAttributeMissing, "Particles.StateIndex",
         "Particle state attribute Particles.StateIndex is not an int attribute of this emitter"},
    };

    for (const StageText& entry : expected) {
        CHECK(FormatResolved(entry.code, entry.subject).View() == entry.text);
        CHECK(PlumeCompileMessageSeverity(entry.code) == PlumeCompileSeverity::Error);
    }

    CHECK(PlumeCompileMessageSeverity(Code::InvalidSimStageLoop) == PlumeCompileSeverity::Error);
    CHECK(FormatResolved(Code::InvalidSimStageLoop, "Pressure", "end before start").View() ==
          "Simulation stage loop starting at Pressure is invalid: end before start");
}

TEST(PlumeCompiler_CompileMessageFormatParameterCollection) {
    // 매개변수 컬렉션 code 둘의 문구와 수준이다(12.11.5절 PUD525 — 둘 다 Error). 못 찾음은 detail이
    // 이유 글, 매개변수 없음은 detail이 컬렉션 namespace이고 suggestion이 읽은 타입이다(UE
    // "Parameter named {0} of type {1} was not found in Parameter Collection {2}").
    using Code = PlumeCompileMessageCode;
    CHECK(PlumeCompileMessageSeverity(Code::ParameterCollectionNotFound) ==
          PlumeCompileSeverity::Error);
    CHECK(PlumeCompileMessageSeverity(Code::ParameterCollectionParameterMissing) ==
          PlumeCompileSeverity::Error);
    CHECK(FormatResolved(Code::ParameterCollectionNotFound, "NPC.Wind.Speed",
                         "no parameter collection has this namespace")
              .View() == "Parameter NPC.Wind.Speed can't be read from a parameter collection: no "
                         "parameter collection has this namespace");
    CHECK(
        FormatResolved(Code::ParameterCollectionParameterMissing, "NPC.Wind.Speed", "Wind", "float")
            .View() == "Parameter named NPC.Wind.Speed of type float was not found in "
                       "parameter collection Wind");
}

} // namespace rocks::plume_compiler_test
