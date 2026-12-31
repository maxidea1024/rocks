#pragma once

#include <Serialization/Archive.h>
#include <Serialization/PackedRecordsReader.h>
#include <Serialization/Record.h>

// 스키마 없이 wire만 보고 저장된 값을 따라가는 도구다(ObjectRecord.cpp의 걷기와
// SameWireValue.cpp의 비교가 쓴다). 입력은 이미 검증한 그래프·수집 결과라 한도는 입력 크기뿐이고
// 손상은 CorruptData로 끝난다.
namespace rocks::wire_walk {

// 저장된 값 안의 읽기 실패다(받지 않는 자리 wire도 손상이다).
ErrorCode WalkError(ErrorCode code) noexcept;

// 입력 크기 안이면 무엇이든 읽는 한도다.
ArchiveLimits WalkLimits(usize bytes) noexcept;

// 스키마 없는 Record 읽기의 필드 수 한도다(Record 하나 — 그래프 누계 기본값과 같다).
inline constexpr uint32 WalkMaxFields = 1024 * 1024;

// Record 하나를 그 Record가 적은 schema와 버전으로 연다.
Result<RecordReader> OpenWalk(Allocator& allocator, Span<const uint8> record) noexcept;

// 묶음 배열(PackedRecords) 필드 값의 머리를 검사하고 연다.
Result<PackedRecordsReader> OpenPackedWalk(Allocator& allocator,
                                           Span<const uint8> payload) noexcept;

// PropertyBag 값 내용(리플렉션 B9n — 버전 + 서술 + 배치 Record, 길이 prefix 없음)의 Record 범위다
// (빈 묶음은 빈 범위). 형식이 맞지 않거나 버전이 다르면 CorruptData, 서술 수 상한을 넘으면
// CapacityExceeded다. schema 없는 걷기가 InstancedStruct 내용처럼 그 Record로 내려간다.
Result<Span<const uint8>> PropertyBagRecordOf(Span<const uint8> content) noexcept;

// reader의 지금 위치부터 자리 값 하나를 읽고 그 byte 범위를 돌려준다(원본 안). Record·
// InstancedStruct·PropertyBag은 원소·Map 값 자리 배치(u64 길이 + 내용)이고 범위는 내용이다.
Result<Span<const uint8>> SliceSlotValue(ArchiveReader& reader, Span<const uint8> source,
                                         uint32 wire) noexcept;

} // namespace rocks::wire_walk
