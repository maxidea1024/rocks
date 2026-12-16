#pragma once

#include <Localization/Catalog.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 쿠킹한 이진 catalog(`<언어>.textcat`, 표지 "RTXC")의 쓰기와 원문 언어 catalog로 코드 문구
// 등록부 채우기다(Docs/Design/Localization 7.6절 "LZ5b1a·LZ5b1b 구현 규칙"). 읽기는
// CatalogSnapshot::FromBinary다. 출시 빌드는 이 형식만 읽고, 개발 중 에디터·Sandbox는 JSON5를
// 읽어 CatalogSnapshot::Create로 같은 snapshot을 만든다.
namespace rocks {

// 머리 byte 수다(표지·판·표지 비트·항목 수·세 묶음 길이·예약·BLAKE3-256 내용 해시).
inline constexpr usize CatalogBinaryHeaderBytes = 64;
// 이 판이 쓰고 읽는 형식 판이다. 다른 판은 FromBinary가 Unsupported로 거부한다.
inline constexpr uint32 CatalogBinaryVersion = 1;
// 표지 비트 0: 코드 문구 키 표가 있다(키 칸 배열과 키 묶음 — 원문 언어 catalog). 나머지 비트는
// 0이다.
inline constexpr uint32 CatalogBinaryHasCodeKeys = 1u;
// 항목 하나가 표에 차지하는 가장 큰 byte 수다(id 16 + 칸 16 + 키 칸 8 — 키 표가 있는 파일).
inline constexpr uint64 CatalogBinaryMaxEntryTableBytes = 40;
// 기본 한도(MaxCatalogEntries·MaxCatalogBytes)로 읽을 수 있는 가장 큰 파일의 byte 수다(약 296 MiB).
// 파일을 통째 읽는 쪽이 읽기 상한으로 쓴다(이보다 큰 파일은 FromBinary가 어차피 거부한다).
//
// 사용 예:
//   ReadWholeFile(files, path, MaxCatalogBinaryBytes, bytes, existed);
inline constexpr uint64 MaxCatalogBinaryBytes =
    CatalogBinaryHeaderBytes + uint64{MaxCatalogEntries} * CatalogBinaryMaxEntryTableBytes +
    MaxCatalogBytes;

// snapshot을 이진 catalog 판 1로 out에 쓴다. out은 먼저 비우며 실패해도 비어 있다. 결정적이다
// (같은 snapshot → 같은 byte). 키 표는 쓰지 않는다(원문 언어 catalog는 codeKeys overload).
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

// 원문 언어 catalog를 코드 문구 키 표와 함께 out에 쓴다(표지 비트 HasCodeKeys — codeKeys가 비어도
// 켠다). codeKeys는 snapshot 항목 가운데 코드 문구의 키다: 항목 id는 CodeKeyTextId(key)이고 그
// 항목의 번역은 키의 지금 원문이다(revision은 CodeTextSourceRevision(원문)). 다른 항목은 키 없이
// 쓴다(에셋·메타데이터 문구). 키 순서는 상관없다(파일은 id 순이다).
//
// 오류: 위 WriteCatalogBinary의 오류에 더해 입력 순서대로 키마다 — 키 문법(IsValidTextKey) 위반
// InvalidArgument, 그 id의 항목이 snapshot에 없음 NotFound, 그 항목 번역에 NUL이 있거나
// MaxTextLiteralBytes를 넘거나 revision이 CodeTextSourceRevision(번역)과 다름 InvalidArgument.
// 이 검사를 모두 마친 뒤 임시 키 표를 잡고(실패 OutOfMemory — 같은 키 검사보다 먼저다) 같은 키가
// 두 번이면 AlreadyExists, culture+번역+키 byte가 MaxCatalogBytes를 넘으면 CapacityExceeded(읽기
// 한도와 같은 합 — 어떤 한도로도 읽을 수 없는 파일을 쓰지 않는다)다.
//
// 사용 예:
//   const StringView keys[] = {"Item.DefaultName"};
//   if (auto written = WriteCatalogBinary(sourceCatalog, Span<const StringView>(keys), bytes);
//       !written) { return written; }
//   // bytes를 Localization/<원문 언어>.textcat으로 저장한다
//
// 수명: snapshot·codeKeys·out은 호출 동안만 빌린다. 임시 키 표는 out의 allocator에 잡고 돌아오기
// 전에 푼다.
ROCKS_LOCALIZATION_API Result<void> WriteCatalogBinary(const CatalogSnapshot& snapshot,
                                                       Span<const StringView> codeKeys,
                                                       Array<uint8>& out) noexcept;

// 원문 언어 이진 catalog(HasCodeKeys)의 코드 문구로 코드 문구 등록부를 통째 바꾼다
// (SetCodeTextRegistry — 키가 있는 항목마다 (키, 번역=원문)). 저장된 CodeLiteral을 읽으면 이
// 파일의 원문이 보인다(4.9절). 코드 문구가 0개인 원문 언어 catalog도 등록부를 비운 "채움" 상태로
// 만든다(못 찾은 키는 Error).
//
// 인자: bytes는 파일 전체, sourceCulture는 원문 언어의 정규화 표기(파일의 culture가 이와 byte
// 단위로 같아야 한다 — 다른 언어 파일을 원문으로 올리지 않는다), limits는 파일의 항목 수와
// culture+번역+키 byte 한도다(FromBinary와 같다 — 기본은 상한).
//
// 오류: sourceCulture가 정규화 표기가 아님 InvalidArgument, limits가 상한(MaxCatalogEntries·
// MaxCatalogBytes)을 넘음 InvalidArgument, 파일 오류는 CatalogSnapshot::FromBinary와 같다(판
// Unsupported, 한도 CapacityExceeded, 손상 CorruptData), 파일 culture가 sourceCulture와 다름
// CorruptData, HasCodeKeys가 없는 파일 InvalidArgument(원문 언어 catalog가 아닌 파일). 실패하면
// 등록부는 그대로다. 임시 항목 배열 할당 실패는 Fatal이다(등록부와 같은 문구 allocator — 4.8절).
//
// 사용 예:
//   if (auto filled = SetCodeTextRegistryFromCatalog(Span<const uint8>(fileBytes), "en");
//       !filled) { return filled; }
//
// 수명: bytes·sourceCulture는 호출 동안만 빌린다(등록부가 키·원문을 복사한다).
ROCKS_LOCALIZATION_API Result<void>
SetCodeTextRegistryFromCatalog(Span<const uint8> bytes, StringView sourceCulture,
                               CatalogLimits limits = {}) noexcept;

} // namespace rocks
