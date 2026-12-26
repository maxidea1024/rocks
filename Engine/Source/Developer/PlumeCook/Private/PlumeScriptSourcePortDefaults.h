#pragma once

#include <Base/Compiler.h>

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Object/ObjectHandle.h>

#include "PlumeScriptSourcePortDefault.h"

namespace rocks {

class AssetImportContext;

#if ROCKS_WITH_EDITOR_DATA
// 스크립트 원본 version.portDefaults(없으면 무효 값 — 빈 테이블)를 out에 읽는다(Docs/Design/Plume/
// 09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.8절). Registry를 바꾸기 전에 원소 모양·class·같은
// 노드·lut 키를 모두 검사한다. firstDetail은 첫 원소의 detail 번호다(속성 수 + 버전 속성 수 + 1).
// 사용 예:
//   Array<PlumeScriptSourcePortDefault> defaults(allocator);
//   if (auto read = PlumeScriptSourceReadPortDefaults(context, version.Find("portDefaults"),
//                                                     firstDetail, defaults);
//       !read) { return read; }
// 오류: 형식 오류는 InvalidSource 진단(InvalidArgument — detail은 그 원소, 배열이 아니면 0),
// OutOfMemory. 수명: out 원소의 properties는 entries의 문서를 가리킨다.
Result<void> PlumeScriptSourceReadPortDefaults(AssetImportContext& context,
                                               const JsonValue& entries, uint64 firstDetail,
                                               Array<PlumeScriptSourcePortDefault>& out) noexcept;

// version(그래프를 이미 쓴 스크립트 판)의 portDefaults를 entries로 바꾼다(9.11.8절 임포트 차례
// 1–4). 테이블을 비우고 판 holder 아래 옛 객체를 모두 Discard한 뒤, 원소마다 객체를 만들어
// 속성을 대입하고 테이블에 더한 다음 PlumeCheckPortDefaults를 돌린다.
// created: 이 호출이 만든 객체를 더한다. 이 호출이나 그 뒤 가져오기 단계가 실패하면 호출자가
// PlumeScriptSourceDiscardPorts로 테이블을 비우고 created를 지운다(지운 옛 객체는 되살리지 않는다 —
// 다시 가져온 판은 빈 테이블로 남는다, 06.12.13절 제자리 갱신).
// 사용 예:
//   Array<ObjectHandle> created(allocator);
//   auto applied = PlumeScriptSourceApplyPortDefaults(context, version, defaults, created);
//   if (applied) { applied = NextStep(); }
//   if (!applied) { PlumeScriptSourceDiscardPorts(context, version, created.View()); }
// 오류: 대입 실패(칸·종류·구조체 검증 hook)·테이블 진단은 InvalidSource(InvalidArgument — detail은
// 그 원소), Registry 단계 오류(StaleHandle·AlreadyExists 등)와 OutOfMemory. 스레드: registry 소유
// 스레드다. 수명: created의 handle은 Discard할 때까지 version 아래 holder의 Inner다.
Result<void> PlumeScriptSourceApplyPortDefaults(AssetImportContext& context, ObjectHandle version,
                                                Span<const PlumeScriptSourcePortDefault> entries,
                                                Array<ObjectHandle>& created) noexcept;

// 실패한 가져오기를 정리한다: version의 portDefaults 테이블을 비우고 created의 객체와 holder 아래
// 남은 객체(옛 객체 지우기가 중간에 실패한 경우)를 지운다(PlumeScriptSourceApplyPortDefaults를 부른
// 뒤 실패한 경우에만 부른다 — 돌아오면 빈 테이블·빈 holder다). 비우거나 지우지 못하면
// 영어 Error 로그만 남긴다(context.Fail을 부르지 않으니 처음 진단이 남는다).
// 사용 예: PlumeScriptSourceApplyPortDefaults 참고.
// 수명: 돌아온 뒤 created의 handle은 Destroyed다(version은 그대로다 — 새 판이면 호출자가 지운다).
void PlumeScriptSourceDiscardPorts(AssetImportContext& context, ObjectHandle version,
                                   Span<const ObjectHandle> created) noexcept;
#endif

} // namespace rocks
