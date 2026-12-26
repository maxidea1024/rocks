#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 컴파일 키의 해시 전 byte다(06.12.11 PU4e4 구현 결정 — 차례 1–11). ComputePlumeSystemCompileKey가
// 이 byte를 해시하고, 시험은 byte에 무엇이 들어가는지 본다. out은 먼저 비운다. 오류는
// ComputePlumeSystemCompileKey와 같다(실패하면 out은 비어 있다).
namespace rocks::plume_compiler_detail {

ROCKS_PLUMECOMPILER_API Result<void>
WritePlumeSystemCompileKeyBytes(const PlumeSystemCompileRequest& request,
                                Array<uint8>& out) noexcept;

} // namespace rocks::plume_compiler_detail
