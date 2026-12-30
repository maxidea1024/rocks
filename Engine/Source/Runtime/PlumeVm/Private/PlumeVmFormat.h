#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeVm/PlumeVmProgram.h>

// 바이트코드 쓰기 공용 부분이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.10절). PlumeVmProgram::Save와
// PlumeVmProgramBuilder::Finish가 같은 함수로 써서 byte가 같다.
namespace rocks::detail {

struct PlumeVmExternalPart {
    uint16 portSlot;
    StringView name;
    uint8 inputCount;
    uint8 outputCount;
    uint8 flags;
};

struct PlumeVmProgramParts {
    uint16 registerCount = 0;
    uint16 uniformCount = 0;
    Span<const uint32> literals;
    Span<const PlumeVmDataSetLayout> dataSets;
    Span<const PlumeVmExternalPart> externals;
    Span<const StringView> statScopes;
    Span<const uint16> code;
};

// parts를 out 끝에 덧붙인다. 실패: 개수·이름 길이가 형식 칸(u16)을 넘으면 CapacityExceeded,
// 할당 실패는 OutOfMemory.
Result<void> WritePlumeVmProgram(const PlumeVmProgramParts& parts, Array<uint8>& out) noexcept;

} // namespace rocks::detail
