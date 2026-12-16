#pragma once

#include <Localization/Catalog.h>
#include <Core/Containers/Array.h>

// 쿠킹한 이진 catalog(`<언어>.textcat`, 표지 "RTXC")의 쓰기다(Docs/Design/Localization 7.6절
// "LZ5b1a 구현 규칙"). 읽기는 CatalogSnapshot::FromBinary다. 출시 빌드는 이 형식만 읽고, 개발 중
// 에디터·Sandbox는 JSON5를 읽어 CatalogSnapshot::Create로 같은 snapshot을 만든다.
namespace rocks {

// 머리 byte 수다(표지·판·표지 비트·항목 수·세 묶음 길이·예약·BLAKE3-256 내용 해시).
inline constexpr usize CatalogBinaryHeaderBytes = 64;
// 이 판이 쓰고 읽는 형식 판이다. 다른 판은 FromBinary가 Unsupported로 거부한다.
inline constexpr uint32 CatalogBinaryVersion = 1;
// 표지 비트 0: 코드 문구 키 표가 있다(키 칸 배열과 키 묶음 — LZ5b1b). 나머지 비트는 0이다.
inline constexpr uint32 CatalogBinaryHasCodeKeys = 1u;

// snapshot을 이진 catalog 판 1로 out에 쓴다. out은 먼저 비우며 실패해도 비어 있다. 결정적이다
// (같은 snapshot → 같은 byte). 키 표는 쓰지 않는다(HasCodeKeys는 LZ5b1b).
//
// 오류: invalid snapshot, culture가 BCP 47 정규화 표기(CultureTag::Parse 결과)가 아닌 snapshot,
// 확정 전 번역(CatalogEntry::unaccepted)이나 빈 번역이 든 snapshot은 InvalidArgument(쿠킹은
// 확정한 비지 않은 번역만 넣는다 — 7.6절·7.8절), out 할당 실패는 OutOfMemory다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteCatalogBinary(catalog, bytes); !written) { return written; }
//   // bytes를 Localization/<언어>.textcat으로 저장한다
//
// 수명: snapshot과 out은 호출 동안만 빌린다. out의 allocator는 caller 것이다.
ROCKS_LOCALIZATION_API Result<void> WriteCatalogBinary(const CatalogSnapshot& snapshot,
                                                       Array<uint8>& out) noexcept;

} // namespace rocks
