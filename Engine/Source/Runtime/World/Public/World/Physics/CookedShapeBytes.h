#pragma once

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <World/Physics/CookedShape.h>

// 쿠킹 형상 하나를 다른 쿠킹 byte 안에 담는 형식이다. 레벨 componentData 행처럼 물리 형상을 자기
// 데이터와 함께 싣는 타입이 쓴다(지형 충돌 — Docs/Design/Terrain 9.7.4절, 휘는 메시의 충돌 —
// Docs/Design/EngineRuntime 46.6절). 형식, 내용 해시, 물리 byte, 머티리얼 슬롯 테이블을 모두 little
// endian으로 쓴다. 판 번호는 없다: 담는 쪽의 판이 이 배치도 가리킨다. 배치를 바꾸면 쓰는 쪽의 판을
// 모두 올린다.
//
// 사용 예:
//   ByteWriter writer(out);
//   if (auto written = WriteCookedShape(writer, *shape); !written) { return written; }
//   ...
//   ByteReader reader(bytes);
//   auto shape = ReadCookedShape(reader, allocator);
//   if (!shape) { return Result<void>::Failure(shape.Error()); }
namespace rocks {

// 쿠킹 형상 하나가 가질 수 있는 머티리얼 슬롯 수의 상한이다. 읽기가 손상된 수로 크게 할당하지 않게
// 한다(물리의 상한은 32다 — MaxCookedTriangleSlots).
inline constexpr usize CookedShapeMaxMaterialSlots = 256;

// shape를 writer 끝에 쓴다. 오류: 물리 byte가 비었거나 슬롯이 상한보다 많음(InvalidArgument), 물리
// byte가 4 GiB 이상(CapacityExceeded), writer 오류. 앞의 둘은 아무것도 쓰지 않는다.
ROCKS_WORLD_API Result<void> WriteCookedShape(ByteWriter& writer,
                                              const CookedShape& shape) noexcept;

// WriteCookedShape가 쓴 형상 하나를 읽어 allocator로 만든다. 물리 byte의 해시는 대조하지 않는다:
// 물리가 복원하기 전에 확인한다. 오류: 잘린 byte·빈 형상·상한보다 많은 슬롯(CorruptData), 할당
// 실패.
ROCKS_WORLD_API Result<SharedPtr<CookedShape>> ReadCookedShape(ByteReader& reader,
                                                               Allocator& allocator) noexcept;

} // namespace rocks
