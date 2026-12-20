#pragma once

#include <Base/Types.h>
#include <Config/ConfigContext.h>
#include <Core/Build/EngineVersion.h>
#include <Core/Result.h>

// DLSS 플러그인 설정과 NGX 신원이다(Docs/Design/Renderer 50.7절 UP3d). CVar
// `render.dlss.project_id` (부팅 — NVIDIA가 준 id 또는 GUID)와 엔진 버전·자료 경로를 NGX
// 초기화(Init_with_ProjectID)와 Vulkan 확장 질의(FeatureDiscoveryInfo)가 같이 쓴다.
//
// 사용 예(모듈 Startup — 설정 봉인 뒤, 호스트 서비스의 설정 문맥):
//   NvidiaDlssIdentity identity;
//   const config::ConfigContext* config = services.Find<config::ConfigContext>();
//   if (auto read = ReadNvidiaDlssIdentity(config, identity); !read) { ... }   // 사유는 로그
namespace rocks::dlss {

// NGX 신원 문자열의 칸 크기다(project id는 GUID 36자, 경로는 Windows 긴 경로를 받지 않는 칸).
inline constexpr usize MaxProjectIdBytes = 64;
inline constexpr usize MaxDataPathUnits = 1024;

// NGX에 넘기는 신원이다(모두 NUL 종료).
struct NvidiaDlssIdentity {
    // 비면 DLSS를 쓸 수 없다(ReadNvidiaDlssIdentity가 NotFound).
    char projectId[MaxProjectIdBytes] = {};
    // Rocks 엔진 버전 표기(예: "0.1.0")다.
    char engineVersion[EngineVersion::TextBytes] = {};
    // NGX 자료 경로와 기능(snippet DLL) 경로 — 실행 파일 폴더다(50.7절 개정 510).
    wchar_t dataPath[MaxDataPathUnits] = {};

    bool IsValid() const noexcept {
        return projectId[0] != '\0' && dataPath[0] != L'\0';
    }
};

// 부팅 CVar를 등록한다(모듈 RegisterSettings — 설정 파일을 읽기 전).
Result<void> RegisterNvidiaDlssSettings(config::ConfigContext& context) noexcept;

// 설정과 실행 파일 폴더로 신원을 채운다. 봉인 뒤에 부른다(모듈 Startup). config의 마지막 snapshot을
// 이 호출 동안 스레드에 묶고 읽으므로 설정이 묶이지 않은 스레드에서도 된다. config가 null이면(설정
// 문맥 없이 모듈을 올린 실행 — Sandbox 자체 검사 등) NotFound(Info 로그)다. 그 밖의 실패: project
// id가 비었으면 NotFound, MaxProjectIdBytes 이상이면 InvalidArgument, 실행 파일 경로를 읽거나 바꿀
// 수 없으면 그 오류(Warning 로그). 어느 실패든 DLSS는 쓸 수 없음으로 알리고 out은 빈 신원이다.
Result<void> ReadNvidiaDlssIdentity(const config::ConfigContext* config,
                                    NvidiaDlssIdentity& out) noexcept;

} // namespace rocks::dlss
