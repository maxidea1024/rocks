#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Hash/Sha256.h>
#include <Core/Result.h>
#include <Platform/File.h>

// 엔진 콘텐츠 해시 계산기다(Docs/Design/ContentHash.ko.md CH2). 엔진이 기록하는 콘텐츠 주소와
// 동일성 판정(에셋 원본 해시·너겟 키·쿠킹 결과 대조·셰이더 job 키 등)은 모두 이것으로 계산한다
// (CH6). 알고리즘은 이 타입이 정한다: 전환 일괄 A(CH-B3a) 동안은 SHA-256이라 기존 형식과 byte가
// 같고, 일괄 B(CH-B3b)에서 BLAKE3-256(Blake3Hasher)로 바뀐다. 쓰는 쪽은 알고리즘을 가정하지 않는다.
//
// 사용 예:
//   ContentHasher hasher;
//   hasher.Update(header);
//   hasher.Update(payload);
//   const ContentHash hash = hasher.Finish();           // 이후 hasher는 처음 상태로 돌아간다
//   const ContentHash same = ContentHasher::Hash(bytes); // 한 번에 계산
//
// 한 객체를 여러 스레드가 동시에 쓰지 않는다.
namespace rocks {

class ROCKS_CONTENTHASHING_API ContentHasher {
public:
    ContentHasher() noexcept = default;

    void Reset() noexcept;

    // 입력을 더한다. 여러 번에 나눠 넣어도 한 번에 넣은 결과와 같다.
    void Update(Span<const uint8> data) noexcept;

    // 32 byte 해시를 돌려주고 처음 상태로 돌아간다.
    ContentHash Finish() noexcept;

    static ContentHash Hash(Span<const uint8> data) noexcept {
        ContentHasher hasher;
        hasher.Update(data);
        return hasher.Finish();
    }

private:
    Sha256 algorithm_;
};

// file의 현재 위치부터 끝까지 buffer 단위로 읽어 콘텐츠 해시를 계산한다. hash에 결과를, bytes에
// 읽은 byte 수를 쓴다. 오류: buffer가 비면 InvalidArgument, 읽기 실패는 그 파일
// 오류(FileErrorCode). 실패하면 hash는 바뀌지 않고 bytes는 실패 전까지 읽은 양이다.
//
// 사용 예:
//   uint8 buffer[64 * 1024];
//   ContentHash hash;
//   uint64 bytes = 0;
//   if (auto hashed = HashFileContent(file, Span<uint8>(buffer), hash, bytes); !hashed) { ... }
ROCKS_CONTENTHASHING_API Result<void> HashFileContent(platform::File& file, Span<uint8> buffer,
                                                      ContentHash& hash, uint64& bytes) noexcept;

} // namespace rocks
