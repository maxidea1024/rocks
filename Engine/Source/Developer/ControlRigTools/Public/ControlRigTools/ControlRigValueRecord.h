#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigValue.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

// 문서의 핀에 적은 값(ControlRigValue Record)을 읽고 쓴다. 객체 Registry 없이 한다.
namespace rocks {

// 수와 이름을 Record로 쓴다. 같은 값은 같은 바이트다. 오류: 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<Array<uint8>>
WriteControlRigValueRecord(Span<const double> numbers, Span<const StringView> names,
                           Allocator& allocator) noexcept;

// Record를 읽어 numbers와 names의 끝에 더한다. names는 record의 바이트를 가리킨다. 타입에 맞는지는
// 보지 않는다.
//
// 오류: 읽을 수 없으면 CorruptData, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<void> ReadControlRigValueRecord(Span<const uint8> record,
                                                                 Allocator& scratch,
                                                                 Array<double>& numbers,
                                                                 Array<StringView>& names) noexcept;

// 위와 같고 이름을 pool에 넣어 out을 채운다. out은 먼저 비운다.
ROCKS_CONTROLRIGTOOLS_API Result<void> ReadControlRigValueRecord(Span<const uint8> record,
                                                                 NamePool& pool, Allocator& scratch,
                                                                 ControlRigValue& out) noexcept;

} // namespace rocks
