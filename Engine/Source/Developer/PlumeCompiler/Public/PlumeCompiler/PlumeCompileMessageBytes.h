#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <PlumeCompiler/PlumeCompileMessage.h>

// 컴파일 메시지 byte다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e4b — 캐시 원소의 messages). 결과 형식과 같은 기본 꼴(little-endian uint32, 문자열은
// uint32 길이 + UTF-8, 4 byte 정렬)로 판·수·메시지마다 {severity, code, subject, node, pin, line,
// column, emitter, role, callPath 수, callPath Guid들, detail, suggestion}을 쓴다(판 2 — PU4e5
// 위치, 판 3 — detail·suggestion, 09.21.14절 PUD397). pin은 이름 pool 글로 쓰고 읽을 때 같은
// pool에 넣는다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   auto written = WritePlumeCompileMessages(compiled.messages, registry.Names(), bytes);
//   if (!written) { return written; }
//   Array<PlumeCompileMessage> messages(allocator);
//   if (auto read = ReadPlumeCompileMessages(bytes, registry.Names(), messages); !read) { ... }
//
// 판: 칸이 바뀌면 PlumeCompileMessagesVersion과 PlumeCompilerVersion을 함께 올린다.
namespace rocks {

inline constexpr uint32 PlumeCompileMessagesVersion = 3;

// messages를 out에 쓴다(out은 비우고 쓴다). names는 메시지 pin 이름의 pool이다.
// 오류: pin 이름이 names에 없음 InvalidArgument(Error 로그), 할당 실패 OutOfMemory. 실패하면 out
// 내용은 정하지 않는다.
ROCKS_PLUMECOMPILER_API Result<void>
WritePlumeCompileMessages(Span<const PlumeCompileMessage> messages, NamePool& names,
                          Array<uint8>& out) noexcept;

// bytes를 읽어 out에 메시지를 채운다(out은 비우고 채운다 — 원소 할당자는 out의 할당자다). pin
// 이름은 names에 넣는다.
// 오류: 판 다름·모르는 severity·code·role·severity가 code 수준과 다름·길이가 byte 밖·채움 byte가 0
// 아님·UTF-8 아님·남는 byte는 원인을 담은 Error 로그와 CorruptData, 할당 실패 OutOfMemory다.
// 실패하면 out은 그대로다.
ROCKS_PLUMECOMPILER_API Result<void>
ReadPlumeCompileMessages(Span<const uint8> bytes, NamePool& names,
                         Array<PlumeCompileMessage>& out) noexcept;

} // namespace rocks
