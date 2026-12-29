#pragma once

#include <Base/Types.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ShaderToolLoader/ShaderToolLoader.h>

// 형식 처리기가 함께 쓰는 도구 호출이다(Docs/Design/ShaderSystem 11.1절 SH1e E2). 여러 형식이 같은
// 도구 단계(HLSL → SPIR-V, SPIR-V 검증, SPIRV-Cross 변환, FXC)를 쓰므로 도구를 여는 이 계층에 둔다
// (정책 shader-tool-binary-load 안 — 형식 처리기와 워커만 부른다).
//
// 결과 분류(ShaderToolOutcome):
// - Success: 결과가 out에 있다. 도구가 낸 경고는 diagnostics에 남는다(경고를 오류로 다루지 않는
//   요청 — warningsAsErrors false — 이 돌려받는다, ShaderSystem 16.4절 SSD79).
// - CompileError: 원문 때문의 실패다(DXC·FXC 컴파일 오류·경고 오류, SPIRV-Cross가 받지 않는 구성).
// - ToolError: 도구 호출 실패(함수 표가 비었음, COM 실패, 원문 진단 없는 HRESULT 실패, spirv-val
//   거부, 메모리 부족)다.
// - UnsupportedHost: 이 호스트에 그 도구 구현이 없다(Windows 밖의 DXC·FXC).
// 실패하면 diagnostics에 영어 진단(도구 원문 포함)이 있다. 결과·진단은 먼저 비운다.
//
// 사용 예(형식 처리기):
//   SpirvCompileRequest request;
//   request.source = job.source.View();
//   request.entry = job.entry.View();
//   request.profile = "ps_6_0";
//   Array<uint8> spirv(allocator);
//   String diagnostics(allocator);
//   if (CompileHlslToSpirv(*tools, request, spirv, diagnostics) != ShaderToolOutcome::Success) {
//       ...
//   }
namespace rocks::shader {

enum class ShaderToolOutcome : uint8 {
    Success,
    CompileError,
    ToolError,
    UnsupportedHost
};

// DXC 최적화 인자 수(O0–O3)다.
inline constexpr uint32 ShaderOptimizationLevels = 4;

// 원문이 직접 적은 u register(space 0)를 자동 배정과 구분하려고 SPIR-V binding에 더하는 값이다
// (SpirvCompileRequest::markExplicitUavs, ShaderSystem 7.2절 13항).
inline constexpr uint32 ExplicitUavBindingShift = 4096;

// HLSL → SPIR-V(DXC) 입력이다. view는 호출 동안 살아 있어야 한다.
struct SpirvCompileRequest {
    StringView source;
    StringView entry;
    // DXC 프로필(예: "ps_6_0" — SPIR-V 경로는 셰이더 모델 6.0 이상)이다.
    StringView profile;
    bool hlsl2021 = false;
    // 0–3(O0–O3)이다.
    uint32 optimization = ShaderOptimizationLevels - 1;
    // -fvk-use-dx-position-w(7.2절 8항)다.
    bool dxPositionW = false;
    // -fspv-reflect(시맨틱·user type 장식 — 셰이더 워커 VULKAN_SM5가 리플렉션에 쓰고 고쳐 쓰기에서
    // 지운다, ShaderSystem 16.1절 SSD29)다.
    bool reflect = false;
    // -Zi(OpSource·OpString·OpLine 디버그 정보 — 값 3 SPIR-V debug module, ShaderSystem 16.3절
    // SSD73)다.
    bool debugInfo = false;
    // -fvk-u-shift다. 원문이 register(uN)을 적은 자원의 binding을 N + ExplicitUavBindingShift로
    // 낸다. 자동 배정은 그대로다. D3D11 대체 경로가 쓴다(SpirvCrossRequest::hlslAssignRegisters).
    bool markExplicitUavs = false;
    // -WX(경고는 오류 — ShaderSystem 16.4절 SSD79)다.
    bool warningsAsErrors = true;
};

// DXC로 SPIR-V(-spirv -fspv-target-env=vulkan1.1, -Zpr, warningsAsErrors면 -WX)를 만들고
// spirv-val(Vulkan 1.1)로 검증한다. 검증 거부는 ToolError다(DXC 출력이 검증을 통과하지 못하면
// 도구 쪽 결함이다). 성공하면 diagnostics는 DXC 경고(없으면 빈 값)다.
ROCKS_SHADERTOOLLOADER_API ShaderToolOutcome CompileHlslToSpirv(const ShaderToolSet& tools,
                                                                const SpirvCompileRequest& request,
                                                                Array<uint8>& spirv,
                                                                String& diagnostics) noexcept;

// spirv-val(Vulkan 1.1 환경)이다. 실패하면 false와 diagnostics(검증기 문구)다.
ROCKS_SHADERTOOLLOADER_API bool ValidateSpirv(const SpirvToolsFunctions& tools,
                                              Span<const uint8> spirv,
                                              String& diagnostics) noexcept;

// SPIRV-Cross 출력 언어다.
enum class SpirvCrossTarget : uint8 {
    // HLSL 셰이더 모델 5.0(D3D11 대체 경로 — 엔트리 이름은 main이 된다).
    Hlsl50,
    // ESSL(GLSL ES).
    Essl,
    // MSL.
    Msl
};

// MSL 자원 배정 하나다(SPIRV-Cross spvc_msl_resource_binding_2 — set이 SpirvMslPushConstantSet이면
// push constant, 배정 없는 공간은 SpirvMslNoIndex).
struct SpirvMslBinding {
    uint32 set = 0;
    uint32 binding = 0;
    uint32 buffer = 0;
    uint32 texture = 0;
    uint32 sampler = 0;
};

inline constexpr uint32 SpirvMslNoIndex = NumericLimits<uint32>::Max();
inline constexpr uint32 SpirvMslPushConstantSet = NumericLimits<uint32>::Max();

// ESSL 자원 binding 하나다(SPIR-V (set, binding) → GLES binding — storage block·image·typed
// buffer). name이 null이 아니면 그 변수 이름도 바꾼다(NUL 종료 C 문자열 — SPIRV-Cross set_name이
// 그대로 받는다. typed buffer의 `<단계>s<순번>`, ShaderSystem 16.1절 SSD102).
struct SpirvGlslBinding {
    uint32 set = 0;
    uint32 binding = 0;
    uint32 glBinding = 0;
    const char* name = nullptr;
};

// ESSL 결합 sampler 하나의 이름과 텍스처 유닛이다((텍스처, 샘플러) 변수 이름으로 찾는다).
struct SpirvGlslCombined {
    StringView texture;
    StringView sampler;
    StringView name;
    uint32 unit = 0;
};

struct SpirvCrossRequest {
    Span<const uint8> spirv;
    SpirvCrossTarget target = SpirvCrossTarget::Essl;
    // ESSL #version 숫자(예: 320)다.
    uint32 esslVersion = 0;
    // SPIRV-Cross fixup_clipspace·flip_vert_y(7.2절 좌표 행)다.
    bool fixupClipSpace = false;
    bool flipVertexY = false;
    // MSL 버전(major.minor)이다.
    uint32 mslMajor = 0;
    uint32 mslMinor = 0;
    // MSL 대상 플랫폼이다(false = macOS, true = iOS — 기기·시뮬레이터가 같은 MSL이다).
    bool mslIos = false;
    // ShaderStageBits 한 비트(자원 배정의 실행 모델)다. HLSL 배정·MSL 배정에만 쓴다.
    uint32 stage = 0;
    // HLSL 5.0: register를 종류의 공간(b·t·u·s)마다 0부터 (set, binding) 순으로 정하고 이름이
    // RootConstants로 끝나는 cbuffer는 b13, 정점 입력 location n은 시맨틱 ATTRIBUTEn이다(SPIR-V를
    // 먼저 RewriteSpirv로 고쳐 써 location = n이어야 한다 — D3D11 대체 경로, ShaderSystem 16.1절
    // SSD38). 픽셀 단계의 u는 가장 큰 SV_Target 다음부터다. markExplicitUavs로 만든 SPIR-V에서
    // 직접 적은 u 번호는 그대로 두고, 나머지는 그 번호를 건너뛴다(7.2절 13항).
    bool hlslAssignRegisters = false;
    // MSL: 자원 인덱스 배정(SSD39)과 구조화 버퍼 크기 side table buffer 인덱스(없으면
    // SpirvMslNoIndex)다.
    Span<const SpirvMslBinding> mslBindings;
    uint32 mslBufferSizeIndex = SpirvMslNoIndex;
    // ESSL: 상수 버퍼를 plain uniform 구조체로 낸다(GLES 에뮬레이션 재작성의 입력 — 16.1절 SSD42).
    bool glslPlainUniforms = false;
    // ESSL: 자원 binding과 결합 sampler 이름·유닛(SSD42)이다.
    Span<const SpirvGlslBinding> glslBindings;
    Span<const SpirvGlslCombined> glslCombined;
    // ESSL: 샘플러 없는 읽기(texelFetch·textureSize)를 위해 dummy 샘플러를 만든다
    // (build_dummy_sampler_for_combined_images, 16.1절 SH2e2 메모·SSD101). glslCombined의 sampler가
    // 빈 항목이 그 텍스처와 dummy 샘플러 결합의 이름·유닛이다 — Load만 쓰는 텍스처와 sampler와
    // 짝지은 텍스처의 sampler 없는 읽기 둘이다(ShaderCompilerCommon GlesPlan::queries). GLSL 결합
    // 짝이 glslCombined의 어느 항목과도 맞지 않거나, 비교 sampler와 결합한 텍스처를 sampler 없이도
    // 읽으면 CompileError다(텍스처·sampler 이름 진단).
    bool glslDummySampler = false;
};

// SPIRV-Cross C API로 spirv를 target 원문으로 바꾼다. ESSL은 결합 sampler를 만들고 기본 float
// 정밀도를 highp로 둔다. MSL은 macOS platform이고 typed buffer를 texture_buffer로 낸다(측정 S13).
// SPIRV-Cross가 받지 않는 구성은 CompileError(진단에 SPIRV-Cross 문구)다.
ROCKS_SHADERTOOLLOADER_API ShaderToolOutcome CrossCompileSpirv(const SpirvCrossFunctions& cross,
                                                               const SpirvCrossRequest& request,
                                                               String& text,
                                                               String& diagnostics) noexcept;

// (텍스처, 샘플러) 사용 쌍 하나다(이름은 SPIR-V OpName — 변수 이름).
struct SpirvSamplerUse {
    explicit SpirvSamplerUse(Allocator& allocator) noexcept
        : texture(allocator), sampler(allocator) {
    }

    String texture;
    String sampler;
};

// SPIRV-Cross build_combined_image_samplers로 spirv의 (텍스처, 샘플러) 사용 쌍을 out에
// 둔다(ShaderSystem 16.1절 SSD36 — 같은 쌍은 한 번). 실패는 ToolError(진단)다.
ROCKS_SHADERTOOLLOADER_API ShaderToolOutcome QuerySpirvSamplerUses(const SpirvCrossFunctions& cross,
                                                                   Span<const uint8> spirv,
                                                                   Array<SpirvSamplerUse>& out,
                                                                   String& diagnostics) noexcept;

// FXC(D3DCompile) 입력이다.
struct FxcCompileRequest {
    StringView source;
    StringView entry;
    // FXC 프로필(예: "vs_5_0")이다.
    StringView profile;
    // 0–3(D3DCOMPILE_OPTIMIZATION_LEVEL0–3)이다.
    uint32 optimization = ShaderOptimizationLevels - 1;
    // D3DCOMPILE_DEBUG | D3DCOMPILE_DEBUG_NAME_FOR_BINARY로 컴파일해 PDB를 떼어 낸다(ShaderSystem
    // 16.3절 SSD73). symbols가 null이면 무시한다.
    bool debugSymbols = false;
    // D3DCOMPILE_WARNINGS_ARE_ERRORS(ShaderSystem 16.4절 SSD79)다.
    bool warningsAsErrors = true;
};

// FXC 디버그 심볼이다: D3DGetBlobPart(D3D_BLOB_PDB)와 D3D_BLOB_DEBUG_NAME part의 파일 이름.
struct FxcSymbols {
    explicit FxcSymbols(Allocator& allocator) noexcept : pdb(allocator), name(allocator) {
    }

    Array<uint8> pdb;
    String name;
};

// FXC로 DXBC를 만든다(행 우선 D3DCOMPILE_PACK_MATRIX_ROW_MAJOR, warningsAsErrors면
// D3DCOMPILE_WARNINGS_ARE_ERRORS, 원문 이름 없음 — 11.1절 E3). 성공하면 diagnostics는 FXC
// 경고다. 실패 분류(ShaderSystem 16.4절 SSD80): E_OUTOFMEMORY는 ToolError, 실패 HRESULT이고 오류
// blob에 원문 진단(FxcHasSourceDiagnostic)이 있으면 CompileError(FXC는 원문 오류를 E_FAIL이 아닌
// HRESULT로도 돌려준다), 그 밖은 ToolError다. 실패 진단 앞에는 HRESULT를 적는다.
// request.debugSymbols이고 symbols가
// null이 아니면 PDB·이름을 symbols에 두고 object는 D3DStripShader(D3DCOMPILER_STRIP_DEBUG_INFO)로
// 디버그 정보를 뗀 DXBC다(디버그 이름 part는 남는다 — 디버거가 PDB를 이름으로 찾는다). PDB를 얻지
// 못하면 ToolError다. Windows 구현만 있다(그 밖은 UnsupportedHost).
// FXC 오류 문구에 원문 진단이 있는가다(ShaderSystem 16.4절 SSD80): FXC 진단 `error X<번호>`
// (위치 `(<줄>,<열>): ` 유무와 무관, 경고 오류 X3129 포함)나 FXC 내부 오류 문구 `internal error:`·
// `Internal Compiler Error:`(UE D3DShaderCompiler.cpp CompileErrorsContainInternalError).
// 대소문자를 가린다. 모든 호스트에서 쓸 수 있다(시험이 직접 대조한다).
ROCKS_SHADERTOOLLOADER_API bool FxcHasSourceDiagnostic(StringView errors) noexcept;

ROCKS_SHADERTOOLLOADER_API ShaderToolOutcome CompileWithFxc(const FxcFunctions& fxc,
                                                            const FxcCompileRequest& request,
                                                            Array<uint8>& object,
                                                            String& diagnostics,
                                                            FxcSymbols* symbols = nullptr) noexcept;

} // namespace rocks::shader
