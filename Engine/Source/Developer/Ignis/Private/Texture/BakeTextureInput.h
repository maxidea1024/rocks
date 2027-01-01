#pragma once

#include "../Bulk/BakeBulk.h"
#include "BakeTextureOptions.h"
#include "BakeTextureSource.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::bake_bulk {

class BakeBulkReader;

} // namespace rocks::bake_bulk

// 굽기 텍스처의 빌드 입력 byte다(Docs/Design/Ignis 14.9.4절 "검사와 빌드를 나눈다", 14.20.9절).
// 게임 스레드가 bulk의 자리를 찾고(LocateBakeTexture), 추출 스레드가 읽는다(ReadBakeTextureInput).
//
// 예:
//   LocateBakeTexture(packages, source, options, bulks);          // 게임 스레드
//   CopyUnsavedBulks(lane, kind, ...);                            // 저장하지 않은 것만 복사
//   ReadBakeTextureInput(reader, source, options, bulks, input, failure);
//   BuildBakeTexture(allocator, source, input, options, texture, failure);
namespace rocks::bake_texture {

struct BakeTextureInput {
    explicit BakeTextureInput(Allocator& allocator) noexcept
        : bytes(allocator), compositeBytes(allocator) {
    }

    BakeTextureInput(BakeTextureInput&&) noexcept = default;
    BakeTextureInput& operator=(BakeTextureInput&&) noexcept = default;

    // 원본 byte다. 쿠킹 데이터면 쓰는 mip의 byte를 상위 mip부터 이어 붙인 것이다.
    Array<uint8> bytes;
    // 합성 원본 byte다(source.composite일 때).
    Array<uint8> compositeBytes;
};

// source(failure가 없는 검사 결과)를 빌드할 때 읽을 bulk의 자리를 찾아 out에 담는다(앞 값은
// 지운다). 닫힌 패키지는 연다. 찾지 못한 까닭은 그 bulk에 남아 ReadBakeTextureInput이 알린다. 오류:
// 할당 실패. 스레드: 게임 스레드.
ROCKS_IGNIS_API Result<void> LocateBakeTexture(EditorPackageSet& packages,
                                               const BakeTextureSource& source,
                                               const BakeTextureOptions& options,
                                               Array<bake_bulk::BakeBulk>& out) noexcept;

// source의 byte를 out에 읽는다(앞 값은 지운다). bulks는 같은 인자로 LocateBakeTexture가 채운
// 것이다. 읽을 수 없으면 failure에 남기고 성공을 돌려준다. 오류: 할당 실패, reader가 돌려준
// Cancelled. 스레드: 아무 스레드.
ROCKS_IGNIS_API Result<void>
ReadBakeTextureInput(bake_bulk::BakeBulkReader& reader, const BakeTextureSource& source,
                     const BakeTextureOptions& options, Span<const bake_bulk::BakeBulk> bulks,
                     BakeTextureInput& out, BakeTextureFailure& failure) noexcept;

} // namespace rocks::bake_texture
