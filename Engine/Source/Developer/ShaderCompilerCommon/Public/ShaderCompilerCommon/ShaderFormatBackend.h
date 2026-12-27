#pragma once

#include <ShaderCompilerCommon/ShaderDebugSymbols.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <ShaderCompilerCommon/ShaderStatistics.h>
#include <ShaderCompilerCommon/ShaderWorkerProtocol.h>
#include <ShaderCore/ShaderParameterLayout.h>

// 형식 컴파일 인터페이스다(Docs/Design/ShaderSystem 11.1절 SC1, UE IShaderFormat 대응). 워커
// (ShaderWorker)가 형식 정의의 처리기(module)마다 구현(ShaderFormatD3D·ShaderFormatVulkan …)을 골라
// job을 맡긴다. 도구 묶음(ShaderToolSet)은 워커 쪽 모듈만 정의를 본다 — 이 헤더는 이름만
// 쓴다(도구를 여는 것은 워커 쪽뿐이다, 정책 shader-tool-binary-load).
//
// 구현 규칙:
// - 결과는 result에 둔다: 성공이면 값(ValueId 오름차순, 값 0 Code는 늘 있다), 실패면 상태와 진단
//   (영어, 도구 원문). 실패한 job은 값을 두지 않는다.
// - 경고는 job 옵션 warningsAsErrors(기본 true — 결정 7, 16.4절 SSD79)대로 오류로 다루고, false면
//   AddShaderJobWarnings로 결과 진단에 남긴다. 같은 입력은 같은 byte를 낸다(10절 결정성).
// - 스레드: 한 워커가 한 job씩 부른다.
namespace rocks::shader {

class ShaderToolSet;
struct MetalToolchain;

// 처리기 호출 문맥이다(11.1절 SH1e E1). 포인터·view는 Compile 동안 살아 있어야 한다.
struct ShaderBackendContext {
    // 열린 저장소 도구 묶음이다(열지 못했으면 null — 처리기는 ToolError를 둔다).
    const ShaderToolSet* tools = nullptr;
    // 찾은 Metal 도구(system 도구)다. 찾지 못했으면 null이거나 found가 false다.
    const MetalToolchain* metal = nullptr;
    // 처리기 임시 디렉터리(UTF-8 절대 경로, 이미 있음)다. 외부 프로그램과 파일을 주고받는 처리기만
    // 쓰고, job마다 같은 이름을 다시 쓴다(한 워커가 한 job씩 부른다).
    StringView scratchDirectory;
};

// 셰이더 프로필 이름의 최대 byte 수(NUL 포함, 예: "cs_6_6")다.
inline constexpr usize MaxShaderProfileBytes = 16;

// DXC·FXC 프로필 이름("vs_6_6"·"ps_5_0"·"cs_6_0")을 out에 쓴다. stage가 ShaderStageBits 한 비트가
// 아니면 false다.
ROCKS_SHADERCOMPILERCOMMON_API bool MakeShaderProfile(uint32 stage, ShaderVersion model,
                                                      char (&out)[MaxShaderProfileBytes]) noexcept;

// 결과에 실패를 둔다(값을 비우고 상태·진단 — 진단은 message 뒤에 detail).
ROCKS_SHADERCOMPILERCOMMON_API void FailShaderJob(ShaderWorkerJobResult& result,
                                                  ShaderWorkerJobStatus status, StringView message,
                                                  StringView detail = StringView()) noexcept;

// job의 레이아웃 표 정규 byte(SSD31)를 읽는다. 손상이면 result에 CompileError를 두고 false다.
ROCKS_SHADERCOMPILERCOMMON_API bool DecodeShaderJobLayouts(const ShaderWorkerJob& job,
                                                           ShaderParameterLayoutSet& out,
                                                           ShaderWorkerJobResult& result) noexcept;

// 결과에 값 0(Code)과, bindingLayout이 비지 않으면 값 1(BindingLayout)을 둔다(byte를 옮긴다). 할당
// 실패는 ToolError다.
ROCKS_SHADERCOMPILERCOMMON_API void SucceedShaderJob(ShaderWorkerJobResult& result,
                                                     Array<uint8>& code,
                                                     Array<uint8>& bindingLayout) noexcept;

// 위와 같되 glesHeader가 비지 않으면 값 2(GlesCopyTable)도 둔다(OpenGL ES 처리기 — 16.1절 SSD42).
ROCKS_SHADERCOMPILERCOMMON_API void SucceedShaderJob(ShaderWorkerJobResult& result,
                                                     Array<uint8>& code,
                                                     Array<uint8>& bindingLayout,
                                                     Array<uint8>& glesHeader) noexcept;

// 성공한 result 끝에 값 3(DebugSymbols — ShaderSystem 16.3절 SSD73, 배치 ShaderDebugSymbols.h)을
// 더한다(SucceedShaderJob 뒤에 부른다 — 값 id 오름차순). result가 성공이 아니면 아무 일도 하지
// 않는다. 이름 규칙 위반·할당 실패는 ToolError로 job을 실패시킨다.
ROCKS_SHADERCOMPILERCOMMON_API void AddShaderJobDebugSymbols(ShaderWorkerJobResult& result,
                                                             ShaderDebugSymbolKind kind,
                                                             StringView name,
                                                             Span<const uint8> contents) noexcept;

// 성공한 result 끝에 값 4(Statistics — ShaderSystem 16.3절 SSD103)를 더한다. 값 0–3을 모두 둔 뒤에
// 부른다. result가 성공이 아니면 아무 일도 하지 않는다. 할당 실패는 ToolError로 job을 실패시킨다.
ROCKS_SHADERCOMPILERCOMMON_API void
AddShaderJobStatistics(ShaderWorkerJobResult& result, const ShaderStatistics& statistics) noexcept;

// 위와 같되 SPIR-V 모듈을 세어 둔다. 셀 수 없는 모듈은 ToolError로 job을 실패시킨다.
//
// 사용 예:
//   SucceedShaderJob(result, code, binding);
//   if (job.statistics) { AddShaderJobStatistics(result, rewritten.View()); }
ROCKS_SHADERCOMPILERCOMMON_API void AddShaderJobStatistics(ShaderWorkerJobResult& result,
                                                           Span<const uint32> module) noexcept;

// 성공한 result의 진단에 한 도구 단계의 경고를 더한다(ShaderSystem 16.4절 SSD79 — `<stage>:
// <warnings>`, 줄 끝 개행). 결과 값 뒤에 부른다(SucceedShaderJob이 진단을 비운다). warnings가
// 비었거나 result가 성공이 아니면 아무 일도 하지 않는다. 할당 실패는 경고를 조용히 버리지 않고
// ToolError로 job을 실패시킨다.
//
// 사용 예:
//   SucceedShaderJob(result, code, binding);
//   AddShaderJobWarnings(result, "DXC", compiled.diagnostics.View());
ROCKS_SHADERCOMPILERCOMMON_API void
AddShaderJobWarnings(ShaderWorkerJobResult& result, StringView stage, StringView warnings) noexcept;

class ShaderFormatBackend {
public:
    virtual ~ShaderFormatBackend() = default;

    // 이 구현이 맡는 처리기다(형식 정의 processor.module).
    virtual ShaderFormatModule Module() const noexcept = 0;

    // 처리기 버전이다(형식 정의 processor.version과 같아야 한다 — 다르면 워커는 BadFormatVersion).
    virtual uint32 ProcessorVersion() const noexcept = 0;

    // format의 job을 컴파일한다. context는 도구·임시 디렉터리다(위 ShaderBackendContext). 결과
    // 버퍼는 result.values의 할당자에서 나온다.
    virtual void Compile(const ShaderFormatDefinition& format, const ShaderWorkerJob& job,
                         const ShaderBackendContext& context,
                         ShaderWorkerJobResult& result) noexcept = 0;
};

} // namespace rocks::shader
