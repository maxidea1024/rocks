#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// Rocks Strata를 분리 실행으로 다시 띄운다(Docs/Design/RocksStrata 30장 STD119·30.4절 7·8 — UE
// FUnrealEdMisc::RestartEditor). executablePath는 이 실행 파일의 절대 경로, arguments는 새
// 프로세스의 argv[1..]이다. 표준 스트림은 셋 다 Null이다. 자식이 부모 job에 묶이면 Warning을
// 남긴다(그 job 주인이 닫으면 함께 끝난다). 성공하면 새 프로세스 ID다.
//
// 오류: 빈 경로는 InvalidArgument, 실행 실패는 Error 로그(OS 오류 번호 포함)와 FileErrorCode, 할당
// 실패. 셸을 닫는 것은 부른 쪽이 정한다.
Result<uint32> RelaunchStrata(Allocator& allocator, StringView executablePath,
                              Span<const StringView> arguments) noexcept;

// 다른 프로젝트로 다시 띄울 인자를 짓는다(30.4절 8 ST7c2). original 중 `--`로 시작하는 옵션을
// 순서대로 두고(시작 레벨 `--level=`은 지금 프로젝트의 경로라 뺀다 — 38장 세부 8)
// descriptorPath 하나를 끝에 더한다. 원래 위치 인자(지금 프로젝트)는 뺀다. Launch는
// `--`로 시작하지 않는 인자를 프로젝트로 읽고 옵션 값은 `--키=값` 한 칸이기 때문이다. out은 먼저
// 비우고 original·descriptorPath를 빌린다.
//
// 사용 예: {"--d3d12", "D:/Old"} + "D:/New/New.rocksproject" → {"--d3d12",
// "D:/New/New.rocksproject"}
//
// 오류: 빈 descriptorPath·`--`로 시작하는 descriptorPath는 InvalidArgument, 할당 실패.
Result<void> BuildProjectSwitchArguments(Span<const StringView> original, StringView descriptorPath,
                                         Array<StringView>& out) noexcept;

// 같은 프로젝트로 다시 띄울 인자를 짓는다(43장 ST7f2). original에 위치 인자(프로젝트)가 있으면
// 그대로 옮기고, 없으면(자동 로드로 연 프로젝트) descriptorPath를 끝에 더한다 — 그 사이 "Load on
// Startup"이 Home Panel로 바뀌어도 다시 띄운 에디터가 같은 프로젝트를 연다. descriptorPath가 비면
// (프로젝트 없음) original 그대로다. out은 먼저 비우고 original·descriptorPath를 빌린다. 오류: 할당
// 실패.
Result<void> BuildRestartArguments(Span<const StringView> original, StringView descriptorPath,
                                   Array<StringView>& out) noexcept;

} // namespace rocks::editor
