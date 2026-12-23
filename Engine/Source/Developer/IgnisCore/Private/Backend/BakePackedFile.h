#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>

// 고정 크기 헤더, zstd로 압축한 본문, 해시로 된 굽기 파일(.rigu·.rigl)의 공통 부분이다. 헤더의
// 마지막 8 byte는 압축한 본문의 크기다. zstd 판에 따라 달라지므로 해시에서 뺀다. 그래서 해시는 압축
// 전 내용만으로 정해진다.
namespace rocks::ignis {

// body를 압축한다.
Result<Array<uint8>> PackBakeBody(Span<const uint8> body, Allocator& allocator) noexcept;

// 헤더(마지막 8 byte 제외)와 압축 전 본문의 해시다. header는 크기 칸까지 담은 전체 헤더다.
ContentHash HashBakePackedFile(Span<const uint8> header, Span<const uint8> body) noexcept;

// 파일의 본문을 풀어 out에 두고 해시를 검사해 돌려준다. packedBytes·bodyBytes는 헤더에 적힌 값이고
// maxBodyBytes보다 큰 본문은 풀지 않는다. 손상된 크기로 큰 메모리를 잡지 않게 한다.
//
// 실패: CorruptData, OutOfMemory.
Result<ContentHash> UnpackBakeFile(Span<const uint8> file, usize headerBytes, uint64 packedBytes,
                                   uint64 bodyBytes, uint64 maxBodyBytes,
                                   Array<uint8>& out) noexcept;

// 본문이 maxBodyBytes 이하인 파일의 최대 크기다.
uint64 MaxBakePackedFileBytes(usize headerBytes, uint64 maxBodyBytes) noexcept;

} // namespace rocks::ignis
