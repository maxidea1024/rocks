#pragma once

#include <Core/Result.h>
#include <Platform/DynamicLibrary.h>
#include <Platform/Sync.h>

#include "IntelXeSSApi.h"

// libxess.dll을 처음 쓸 때 여는 모듈 소유 객체다(Docs/Design/Renderer 50.8절 UP4b·UP4d — Rocks
// 빌드에는 지연 적재가 없어 import 링크 대신 실행 파일 폴더의 DLL을 절대 경로로 연다. UE plugin의
// 지연 적재 DLL과 같은 효과).
//
// 사용 예:
//   IntelXeSSFunctions functions;
//   if (!library.Bind(functions)) { ... }   // 사유는 첫 실패에 Info 한 번
//   functions.getVersion(&version);           // functions.lease가 사는 동안
namespace rocks::xess {

class IntelXeSSLibrary final {
public:
    IntelXeSSLibrary() noexcept = default;

    IntelXeSSLibrary(const IntelXeSSLibrary&) = delete;
    IntelXeSSLibrary& operator=(const IntelXeSSLibrary&) = delete;

    // 처음 부르면 <실행 파일 폴더>/libxess.dll을 열고, out에 함수 표와 새 lease를 채운다. 여러
    // 스레드에서 불러도 된다(Vulkan provider와 렌더 lane 공장). 실패: 실행 파일 경로를 못 읽음
    // IoError, DLL이 없거나 의존 DLL(MSVC 재배포)이 없음 NotFound, 심볼 없음 NotFound, 그 밖의 열기
    // 실패 Unsupported. 첫 실패에 Info 한 번을 남기고 다시 열지 않는다(같은 오류를 돌려준다).
    Result<void> Bind(IntelXeSSFunctions& out) noexcept;

private:
    Result<void> Open() noexcept;

    platform::Mutex mutex_;
    platform::DynamicLibrary library_;
    bool attempted_ = false;
    ErrorCode failure_ = ErrorCode::None;
};

} // namespace rocks::xess
