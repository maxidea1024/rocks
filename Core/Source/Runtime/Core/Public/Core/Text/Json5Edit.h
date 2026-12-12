#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 사람이 고치는 JSON5 파일의 부분 고치기다(Docs/Design/RocksStrata/31-SettingsEditor.ko.md STD133 —
// 설정 화면이 프로젝트 `Config/<Branch>.json5`의 필드 하나를 바꾼다. UE
// `UpdateSinglePropertyInConfigFile`이 ini 한 줄만 바꾸는 것에 대응한다). 경로의 멤버 값만 바꾸거나
// 넣거나 빼고, 나머지 byte(주석·공백·멤버 순서·숫자 표기·따옴표 모양)는 그대로 둔다. 넣는 키와 값은
// 엄격한 JSON으로 쓰고, 여러 줄 값은 멤버 들여쓰기에 맞춰 둘째 줄부터 들여 쓴다. 줄바꿈은 원문이
// CRLF를 쓰면 CRLF, 아니면 LF다. 결과는 JSON5로 다시 읽어 검사한다.
//
// 사용 예(설정 화면 — RenderGraph.maxPasses를 32로):
//   const StringView path[] = {"RenderGraph", "maxPasses"};
//   String edited(allocator);
//   auto changed = Json5SetMember(original, path, "32", edited, {});
//   // 원문 `{ // 렌더 설정\n  RenderGraph: { maxPasses: 8, },\n}`의 `8`만 `32`가 된다.
namespace rocks {

// 부분 고치기 선택이다.
struct Json5EditOptions {
    // 키 비교다(설정 파일은 섹션·필드 키의 ASCII 대소문자를 무시한다 — ConfigSystem 3.2절).
    StringComparison keys = StringComparison::CaseSensitive;
    // 빈 객체에 멤버를 처음 넣을 때 바깥 줄 들여쓰기에 더하는 칸 수다(공백).
    uint32 indentWidth = 2;
};

// text(JSON5 객체 문서 — 공백뿐이면 빈 객체로 본다)의 path 멤버 값을 value(JSON 값 글자)로 바꿔
// out에 쓴다. 중간 객체가 없으면 만든다. 마지막 멤버가 없으면 그 객체 끝에 넣는다(마지막 멤버
// 뒤에 쉼표가 있던 문서는 새 멤버 뒤에도 쉼표를 둔다). 반환: 글자가 바뀌었는지(같은 값 글자면
// false이고 out은 text와 같다). 오류: text가 JSON5 객체가 아님·path가 빔·중간 멤버가 객체가 아님·
// value가 JSON 값이 아님 InvalidArgument, 할당 실패.
ROCKS_CORE_API Result<bool> Json5SetMember(StringView text, Span<const StringView> path,
                                           StringView value, String& out,
                                           const Json5EditOptions& options) noexcept;

// text(JSON5 객체 문서 — 공백뿐이면 빈 객체로 본다)의 path 멤버를 빼서 out에 쓴다. 그 멤버의
// 쉼표와, 멤버만 있던 줄은 줄째 뺀다. 빼서 비게 된 조상 멤버 객체도 뺀다(맨 위 객체는 남는다).
// 단 그 객체 안이나 그 멤버의 키와 값 사이에 주석이 있으면 빈 객체로 남긴다(주석을 지킨다).
// 반환: 뺐는지(없으면 false이고 out은 text와 같다). 오류: text가 JSON5 객체가 아님·path가 빔
// InvalidArgument, 할당 실패.
ROCKS_CORE_API Result<bool> Json5RemoveMember(StringView text, Span<const StringView> path,
                                              String& out,
                                              const Json5EditOptions& options) noexcept;

} // namespace rocks
