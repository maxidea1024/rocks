#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeUnitFileHeader.h>
#include <IgnisCore/Lightmap/BakedAllocationKey.h>
#include <IgnisCore/Volume/BakedVolumeKey.h>
#include <IgnisCore/Worker/BakeNumberedFileMatch.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>
#include <Platform/File.h>

#include "FinishedAllocation.h"
#include "StoredBakeUnit.h"

namespace rocks::ignis {

// 결과 폴더를 읽고 쓴다(Docs/Design/Ignis 14.10.12절).
//
// 스레드: Load·Read·Write는 단위나 할당이 다르면 함께 부른다.
class BakeUnitStore {
public:
    BakeUnitStore(platform::FileSystem& files, StringView directory) noexcept
        : files_(files), directory_(directory) {
    }

    // 폴더를 만들고 옛 result.rigr과 diagnostics.json, 그 둘과 볼륨 파일을 쓰다 만 임시 파일을
    // 지운다.
    ErrorCode Open(Allocator& scratch) noexcept;

    // 장면에 없는 번호의 단위 파일과 할당 파일·texel 상태 파일, 쓰다 만 임시 파일을 지운다. 우리가
    // 만들지 않은 이름의 파일은 그대로 둔다.
    ErrorCode RemoveStale(uint32 unitCount, uint32 allocationCount, Allocator& scratch) noexcept;

    // expected와 조건이 같은 단위 파일을 찾는다. lightCount는 장면의 광원 수다. 메모리가 모자란
    // 때만 실패한다. 읽을 수 없는 파일은 손상된 것으로 본다.
    ErrorCode Load(const BakeUnitFileHeader& expected, uint32 lightCount, StoredBakeUnit& out,
                   Allocator& scratch) noexcept;

    // 단위 파일을 통째로 읽는다. 파일이 없거나 읽을 수 없거나 maxBytes보다 크면 CorruptData다.
    ErrorCode ReadUnit(uint32 unit, uint64 maxBytes, Array<uint8>& bytes,
                       Allocator& scratch) noexcept;

    // 조건이 key와 같고 내용이 온전한 할당 파일이 있으면 isReusable을 참으로 하고 out을 채운다.
    // 메모리가 모자란 때만 실패한다.
    ErrorCode LoadAllocation(const BakedAllocationKey& key, uint32 lightCount,
                             FinishedAllocation& out, bool& isReusable,
                             Allocator& scratch) noexcept;
    ErrorCode WriteAllocation(uint32 allocation, Span<const uint8> bytes,
                              Allocator& scratch) noexcept;

    // 할당의 texel 상태 파일을 쓴다.
    ErrorCode WriteTexelMarks(uint32 allocation, Span<const uint8> bytes,
                              Allocator& scratch) noexcept;

    // 조건이 key와 같고 내용이 온전한 볼륨 파일이 있으면 out에 그 해시를 넣는다. maxBricks는 표본을
    // 뽑은 벽돌 수다. 메모리가 모자란 때만 실패한다.
    ErrorCode LoadVolume(const BakedVolumeKey& key, uint32 maxBricks, Optional<ContentHash>& out,
                         Allocator& scratch) noexcept;
    ErrorCode WriteVolume(Span<const uint8> bytes, Allocator& scratch) noexcept;
    // WriteVolume이 쓴 파일을 통째로 읽는다. 없거나 읽을 수 없으면 CorruptData다.
    ErrorCode ReadVolume(uint32 maxBricks, Array<uint8>& bytes, Allocator& scratch) noexcept;
    // 볼륨이 없는 장면이면 옛 볼륨 파일을 지운다.
    ErrorCode RemoveVolume(Allocator& scratch) noexcept;

    // 미리보기 폴더(Docs/Design/Ignis 14.20.5절)의 파일을 모두 지운다. 폴더가 없으면 아무 일도 하지
    // 않는다. 폴더는 첫 WritePreview가 만든다. name은 BakePreviewTilesFileName이나
    // BakePreviewVolumeFileName이다.
    ErrorCode ClearPreviews(Allocator& scratch) noexcept;
    ErrorCode WritePreview(StringView name, Span<const uint8> bytes, Allocator& scratch) noexcept;
    // 부모가 아직 지우지 않았는지다. 알 수 없으면 참이다.
    bool HasPreview(StringView name, Allocator& scratch) noexcept;

    ErrorCode WriteUnit(uint32 unit, Span<const uint8> bytes, Allocator& scratch) noexcept;
    ErrorCode WriteResult(Span<const uint8> bytes, Allocator& scratch) noexcept;
    ErrorCode WriteDiagnostics(Span<const BakeRunDiagnostic> diagnostics,
                               Allocator& scratch) noexcept;

private:
    // 상한보다 커서 통째로 읽지 않은 파일이 expected와 어긋난 항목이다. 앞부분만 읽는다.
    BakeUnitFileField MismatchOfLarge(StringView path, const BakeUnitFileHeader& expected) noexcept;
    ErrorCode Remove(StringView path) noexcept;
    ErrorCode MakeFolder(StringView folder, Allocator& scratch) noexcept;
    // folder에서 match가 아는 이름 가운데 번호가 count 이상이거나 임시인 파일을 지운다.
    ErrorCode RemoveStaleIn(StringView folder, BakeNumberedFileMatch (*match)(StringView) noexcept,
                            uint32 count, Allocator& scratch) noexcept;
    ErrorCode RemoveNamed(StringView name, Allocator& scratch) noexcept;
    // directory 바로 안의 임시 파일(IsBakeOutputTemporary)을 지운다.
    ErrorCode RemoveTemporaryOutputs(StringView directory, Allocator& scratch) noexcept;
    Result<String> VolumePath(Allocator& scratch) const noexcept;

    platform::FileSystem& files_;
    StringView directory_;
};

} // namespace rocks::ignis
