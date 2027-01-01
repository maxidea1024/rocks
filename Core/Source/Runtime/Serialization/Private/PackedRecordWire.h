#pragma once

#include <Serialization/PackedRecordLayout.h>

// PackedRecords 머리의 배치다(reader·writer 공통). 공개 헤더가 아니다.
namespace rocks::detail {

// 형식 번호다. 머리나 값의 배치를 바꾸면 올린다.
inline constexpr uint8 PackedRecordsFormat = 1;

// 노드 앞까지의 byte 수다(형식 번호 1 + 원소 수 4 + 노드 수 4 + 원소 struct ID 16 + 버전 4 + 자식
// 수 4).
inline constexpr usize PackedRecordsRootBytes = 33;

// 잎 노드의 byte 수다(필드 ID 16 + wire tag 4).
inline constexpr usize PackedRecordLeafNodeBytes = 20;

// struct 노드의 byte 수다(잎 노드 + struct ID 16 + 버전 4 + 자식 수 4).
inline constexpr usize PackedRecordStructNodeBytes = 44;

} // namespace rocks::detail
