#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSectionView.h>

namespace rocks {

// 시스템 컴파일 결과(PlumeSystem::compiled bulk)의 byte
// 틀이다(Docs/Design/Plume/04-AssetModel.ko.md 4.11.4절). 머리(magic "PLMC"·형식 버전·구역 수·여백
// 4 byte) → 구역 표(종류 uint32·offset uint64·크기 uint64) → 구역 본문(8 byte 정렬). 모두
// little-endian이다. 구역 내용은 PU4·PU9가 정한다.
inline constexpr uint32 PlumeCompiledFormatVersion = 1;

// sections를 종류 순으로 out에 쓴다(out은 비우고 쓴다). 빈 구역은 표에 넣지 않는다. 같은 입력은
// 같은 byte다(쿠킹 결정성).
//
// 사용 예:
//   const PlumeCompiledSectionView sections[] = {{PlumeCompiledSection::SystemScripts, code}};
//   Array<uint8> bytes(allocator);
//   if (auto written = WritePlumeCompiledSystem(sections, bytes); !written) { ... }
//
// 오류: 모르는 종류·같은 종류 둘 InvalidArgument, 할당 실패.
ROCKS_PLUME_API Result<void> WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView> sections,
                                                      Array<uint8>& out) noexcept;

// bytes를 검사하고 구역 표를 out에 채운다(out의 Span은 bytes 안을 가리킨다).
// 오류(원인을 담은 Warning 로그와 함께): 머리 부족·magic 다름·구역 표가 파일 밖·모르는 종류·같은
// 종류 둘·구역이 표와 겹치거나 서로 겹치거나 파일 밖·정렬 위반 CorruptData, 형식 버전 다름
// Unsupported.
ROCKS_PLUME_API Result<void> ReadPlumeCompiledSystem(Span<const uint8> bytes,
                                                     PlumeCompiledSections& out) noexcept;

} // namespace rocks
