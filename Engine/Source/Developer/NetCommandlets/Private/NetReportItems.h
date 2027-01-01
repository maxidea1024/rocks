#pragma once

#include "NetReportNotes.h"

#include <NetCommandlets/NetReportCommandlet.h>

namespace rocks::net {

// 쪽지의 항목 하나를 한 줄의 글로 쓴다. 값은 그것을 담은 조각이 이것일 때만 있다. 줄과 따옴표를
// 깨는 문자는 없다.
//
// 사용 예:
//   NetStateNoteReader items(frames.note, frames.contentBits);
//   for (NetStateNote item; items.Next(item);) { DescribeNoteItem(names, frames, item, text); }
void DescribeNoteItem(const NetSchemaNames* names, const NetReportFrames& frames,
                      const NetStateNote& item, ReportText& out) noexcept;

// 같은 것을 JSON 객체 하나로 쓴다. 값을 만들다 난 오류는 report에 남는다.
void WriteNoteItem(const NetSchemaNames* names, const NetReportFrames& frames,
                   const NetStateNote& item, JsonWriter& json, TextReport& report) noexcept;

const char* NoteKindName(NetNoteKind kind) noexcept;

// 쪽지가 도중에 깨졌음을 알리는 글이다.
inline constexpr const char* DamagedNotesText = "the rest of the notes is unreadable";

// 객체 하나의 레코드와 RPC를 연결마다 시각 차례로 쓰고 월드가 바뀌면
// 나눈다(Docs/Design/GameNetworking 7.67절). 오류: 그 객체의 쪽지가 없으면 NotFound, OutOfMemory.
Result<void> WriteObject(const NetReportModel& model, const NetReportOptions& options,
                         StringBuilderBase& out) noexcept;

} // namespace rocks::net
