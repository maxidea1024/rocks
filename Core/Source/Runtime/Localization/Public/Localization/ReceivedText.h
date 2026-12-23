#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Localization/Text.h>

// 네트워크 상대가 보낸 문구를 읽는다(Docs/Design/Localization 4.9절 "LZ7 구현 규칙" — LZ7c).
//
// 결과와 오류는 저장된 문구를 읽는 Text::CodeLiteral·ReadTextHistory와 같고, 없는 키를 만났을 때만
// 다르다. 저장된 문구에 없는 키는 코드에서 지운 문구라 한 번 알리지만, 네트워크에서 온 키는 상대가
// 지어낼 수 있고 두 빌드가 달라도 생긴다. 그래서 로그를 남기지 않고 알린 키 기록(1024개)에도 넣지
// 않는다. 넣으면 상대가 로그를 채우고 이 프로세스의 진짜 빠진 키 알림을 가릴 수 있다.
//
// 세이브 파일·에셋처럼 이 게임이 쓴 데이터를 읽을 때는 이 함수들을 쓰지 않는다(빠진 키가 조용히
// 숨는다).
//
// 받은 문구를 Text::Format의 pattern으로 쓰지 않는다. 상대가 이 프로세스의 Loc 키를 고르면 인자가
// 맞지 않을 때 Format의 계약 Fatal에 닿는다. 조합 문구는 이력으로 받는다. 받은 글자를 그대로
// 보이는 잎(Invariant)은 크기와 UTF-8을 먼저 검사한 뒤 Text::FromValue에 넘긴다(어긴 글자는
// Fatal이다).
namespace rocks {

// 받은 코드 문구 참조(키와 상대가 함께 보낸 원문)로 Text를 만든다. 이 프로세스에 그 키가 있으면
// 지금 원문을, 없으면 receivedSource를 보인다. 결과는 언제나 코드 문구다(TryGetPersistentForm이
// CodeLiteral). 두 인자는 호출 동안만 빌린다.
// 오류: key가 키 문법(IsValidTextKey) 밖이면 InvalidArgument, receivedSource가 TextCreateLimits의
// 기본 원문 한도를 넘으면 CapacityExceeded, 잘못된 UTF-8은 그 검사 오류, 할당 실패(시험 override)는
// 그 오류다.
//
// 사용 예:
//   auto label = ReadReceivedCodeText(key, source);
//   if (!label) { return Result<void>::Failure(label.Error()); }
ROCKS_LOCALIZATION_API Result<Text> ReadReceivedCodeText(StringView key,
                                                         StringView receivedSource) noexcept;

// 받은 조합 문구의 이력(WriteTextHistory의 byte)으로 Text를 만든다. bytes는 호출 동안만 빌린다.
// 이력 안 코드 문구는 ReadReceivedCodeText처럼 읽는다. 형식 한도(1 MiB)보다 작게 받으려면 부르기
// 전에 bytes의 크기를 본다. 오류: ReadTextHistory와 같다(문법 위반 CorruptData, 한도 초과
// CapacityExceeded, 할당 실패는 그 오류).
//
// 사용 예:
//   if (bytes.Size() > MaxReplicatedTextBytes) { return TooLarge(); }
//   auto line = ReadReceivedTextHistory(bytes);
ROCKS_LOCALIZATION_API Result<Text> ReadReceivedTextHistory(Span<const uint8> bytes) noexcept;

} // namespace rocks
