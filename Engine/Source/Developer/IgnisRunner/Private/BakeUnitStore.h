#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>
#include <Platform/File.h>

#include "StoredBakeUnit.h"

namespace rocks::ignis {

// 결과 폴더를 읽고 쓴다(Docs/Design/Ignis 14.10.12절).
//
// 스레드: Load와 Write는 단위가 다르면 함께 부른다.
class BakeUnitStore {
public:
    BakeUnitStore(platform::FileSystem& files, StringView directory) noexcept
        : files_(files), directory_(directory) {
    }

    // 폴더를 만들고 옛 result.rigr과 diagnostics.json, 그 둘을 쓰다 만 임시 파일을 지운다.
    ErrorCode Open(Allocator& scratch) noexcept;

    // 장면에 없는 번호의 단위 파일과 쓰다 만 임시 파일을 지운다. 우리가 만들지 않은 이름의 파일은
    // 그대로 둔다.
    ErrorCode RemoveStale(uint32 unitCount, Allocator& scratch) noexcept;

    // expected와 조건이 같은 단위 파일을 찾는다. lightCount는 장면의 광원 수다. 메모리가 모자란
    // 때만 실패한다. 읽을 수 없는 파일은 손상된 것으로 본다.
    ErrorCode Load(const BakeUnitFileHeader& expected, uint32 lightCount, StoredBakeUnit& out,
                   Allocator& scratch) noexcept;

    ErrorCode WriteUnit(uint32 unit, Span<const uint8> bytes, Allocator& scratch) noexcept;
    ErrorCode WriteResult(Span<const uint8> bytes, Allocator& scratch) noexcept;
    ErrorCode WriteDiagnostics(Span<const BakeRunDiagnostic> diagnostics,
                               Allocator& scratch) noexcept;

private:
    // 상한보다 커서 통째로 읽지 않은 파일이 expected와 어긋난 항목이다. 앞부분만 읽는다.
    BakeUnitFileField MismatchOfLarge(StringView path, const BakeUnitFileHeader& expected) noexcept;
    ErrorCode Remove(StringView path) noexcept;
    ErrorCode RemoveNamed(StringView name, Allocator& scratch) noexcept;
    ErrorCode RemoveTemporaryOutputs(Allocator& scratch) noexcept;

    platform::FileSystem& files_;
    StringView directory_;
};

} // namespace rocks::ignis
