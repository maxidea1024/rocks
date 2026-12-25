#pragma once

#include <AnimationGraph/AnimationProgramTables.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

// 프로그램의 byte 형식이다(Docs/Design/AnimationGraph 13.9절).
namespace rocks {

// 표의 모양을 바꾸면 올린다. 쿠킹 처리기의 버전도 함께 올린다.
inline constexpr uint32 AnimationProgramFormatVersion = 3;

// 표를 바이트로 적는다. 같은 표는 같은 바이트다. out은 먼저 비운다.
//
// 오류: 범위가 표를 벗어남 InvalidArgument, names에 없는 이름은 NamePool::Acquire의 오류, 할당
// 실패.
ROCKS_ANIMATIONGRAPH_API Result<void> WriteAnimationProgram(const AnimationProgramTables& tables,
                                                            NamePool& names,
                                                            Array<uint8>& out) noexcept;

// 바이트에서 표를 읽는다. 모양만 본다: 앞 글자, 형식 번호, 길이, 개수의 상한, 바른 글자, 유한한 수.
// 표끼리 맞는지는 LinkAnimationProgram이 본다. nodeTypes의 글자는 bytes를 가리킨다. out은 먼저
// 비운다.
//
// 오류: 형식 번호가 다름 Unsupported, 그 밖의 잘못된 바이트 CorruptData, 이름이나 할당의 오류.
ROCKS_ANIMATIONGRAPH_API Result<void>
ReadAnimationProgramTables(Span<const uint8> bytes, NamePool& names,
                           AnimationProgramTables& out) noexcept;

} // namespace rocks
