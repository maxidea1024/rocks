#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <TextLayout/FontFaceSource.h>

// 글꼴 원본 파일이다(Docs/Design/Font 4.5·13.4절, UE FFontFaceData). 내용은 바뀌지 않으며 공유
// 포인터로 글꼴 cache와 face가 함께 붙잡는다.
//
// 사용 예:
//   auto data = text::FontFaceData::TryCreate(allocator, fileBytes);
//   if (!data) { return data.Error(); }
//   backend.OpenFace({.data = data.Value()});
//
//   // 필요한 부분만 읽는 글꼴이다. 소스의 주인이 끝나기 전에 닫는다.
//   auto streamed = text::FontFaceData::TryCreateStream(allocator, Move(source));
//   …
//   (void)streamed.Value()->Close();
namespace rocks::text {

// 원본을 메모리에 두는 방식이다.
enum class FontFaceDataKind : uint8 {
    // 만들 때 복사한 byte를 쥔다.
    Memory,
    // 처음 쓸 때 소스에서 전체를 읽고 소스를 닫는다.
    Deferred,
    // 필요한 범위만 소스에서 읽는다.
    Stream,
    // 원본이 없다(서버 쿠킹). 열면 Unsupported다.
    Absent,
};

// 다시 시도하면 성공할 수 있어 기억하지 않는 글꼴 읽기·열기 오류인지다(OutOfMemory·Cancelled·
// ShuttingDown, 그리고 비동기로 읽는 중인 NotReady).
constexpr bool IsRetryableFontError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Cancelled ||
           error == ErrorCode::ShuttingDown || error == ErrorCode::NotReady;
}

// 비동기 읽기가 끝났음을 알리는 함수다(예: platform::WakeMessageWait — 기다리는 게임 lane을
// 깨운다). 아무 스레드에서나 온다.
using FontLoadWake = void (*)() noexcept;

// Memory·Absent는 여러 스레드에서 읽어도 된다. Deferred·Stream은 만든 스레드에서만 읽고 닫는다(다른
// 스레드는 WrongThread) — 읽은 byte와 cache가 상태이기 때문이다. 소스를 쥔 자료는 마지막 참조도 그
// 스레드에서 놓는다.
class ROCKS_TEXTLAYOUT_API FontFaceData {
public:
    // 원본의 최대 byte 수다(글꼴 라이브러리의 파일 크기가 부호 있는 32 bit다).
    static constexpr uint64 MaxByteCount = NumericLimits<int32>::Max();
    // 스트림이 쥐는 블록 수의 기본값이다.
    static constexpr usize DefaultStreamCacheBlocks = 16;
    // 소스에 한 번에 부탁하는 크기의 기준이다(블록 경계에 맞추므로 조금 넘을 수 있다).
    static constexpr usize ReadChunkBytes = usize{1} << 20;

    // bytes를 복사해 만든다. 빈 byte는 InvalidArgument, MaxByteCount를 넘으면 CapacityExceeded,
    // 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<const FontFaceData>> TryCreate(Allocator& allocator,
                                                           Span<const uint8> bytes) noexcept;

    // 처음 Load할 때 source 전체를 읽는 자료다. 오류는 TryCreate와 같고(빈 source도
    // InvalidArgument), 실패하면 source를 닫고 부순다.
    static Result<SharedPtr<FontFaceData>>
    TryCreateDeferred(Allocator& allocator, UniquePtr<FontFaceSource> source) noexcept;

    // Read할 때마다 필요한 블록만 읽고 cacheBlocks개까지 쥐는 자료다. 오류는
    // TryCreateDeferred와 같다(cacheBlocks 0도 InvalidArgument).
    static Result<SharedPtr<FontFaceData>>
    TryCreateStream(Allocator& allocator, UniquePtr<FontFaceSource> source,
                    usize cacheBlocks = DefaultStreamCacheBlocks) noexcept;

    // 원본이 없는 자료다. 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<FontFaceData>> TryCreateAbsent(Allocator& allocator) noexcept;

    // 위의 만들기 함수가 쓴다.
    explicit FontFaceData(Allocator& allocator) noexcept;
    ~FontFaceData() noexcept;

    FontFaceData(const FontFaceData&) = delete;
    FontFaceData& operator=(const FontFaceData&) = delete;

    FontFaceDataKind Kind() const noexcept {
        return kind_;
    }

    // 원본 byte 수다(Absent는 0). 읽지 않고 안다.
    uint64 ByteCount() const noexcept {
        return byteCount_;
    }

    // 원본 전체다. 돌려준 범위는 객체가 사는 동안 유효하고 바뀌지 않는다. Deferred는 처음에 읽고
    // 소스를 닫는다. BeginLoad의 읽기가 진행 중이면 다시 읽지 않고 그것이 끝나기를 기다린다.
    // 다시 시도할 수 없는 읽기 실패는 기억해 다시 읽지 않고 같은 오류를 준다. 오류:
    // Stream·Absent Unsupported, 다른 스레드 WrongThread, 읽기 전에 닫혔으면 ShuttingDown, 그 밖은
    // 소스 오류다.
    Result<Span<const uint8>> Load() const noexcept;

    // Load가 기다리지 않게 Deferred의 원본을 미리 읽기 시작한다. 참이면 Load가 바로 돌아온다(다
    // 읽었거나, 기억한 실패가 있거나, 읽어 둘 것이 없는 종류다). 거짓이면 읽는 중이다 — 다시 불러도
    // 읽기는 하나이고, 끝나면 wake를 한 번 부른다(null이면 안 부른다). 이미 읽는 중이면 처음 받은
    // wake만 쓴다. 다시 시도할 수 있는 실패로 끝난 읽기는 이 호출이나 Load가 그 오류를 한 번 주고,
    // 다음 호출이 처음부터 읽는다. 오류: 다른 스레드 WrongThread, 닫힌 뒤 ShuttingDown, 할당 실패
    // OutOfMemory, 그 밖은 다시 시도할 수 있는 소스 오류다.
    //
    // 사용 예:
    //   auto ready = data->BeginLoad(&platform::WakeMessageWait);
    //   if (ready && !ready.Value()) { … 다음 프레임에 다시 본다 … }
    Result<bool> BeginLoad(FontLoadWake wake) const noexcept;

    // BeginLoad의 읽기가 아직 끝나지 않았는지다. 만든 스레드에서만 부른다.
    bool IsLoading() const noexcept;

    // BeginLoad의 읽기가 끝날 때까지 기다린다(없으면 바로 돌아온다). 결과는 다음 BeginLoad나 Load가
    // 준다. 만든 스레드에서만 부른다.
    void WaitForLoad() const noexcept;

    // Stream의 [offset, offset + destination.Size())를 채운다. 오류: 다른 종류 Unsupported, 다른
    // 스레드 WrongThread, 닫힌 뒤 ShuttingDown, 원본 밖 InvalidArgument, 그 밖은 소스 오류다. 소스
    // 오류는 다음 BeginReads까지 ReadError에 남고, 그동안 Read는 소스를 부르지 않고 같은 오류를
    // 준다.
    Result<void> Read(uint64 offset, Span<uint8> destination) const noexcept;

    // 읽기 묶음(글꼴 라이브러리 호출 하나)의 시작이다. 남은 ReadError를 지운다. 라이브러리가 읽기
    // 오류를 알리지 않고 성공할 수 있으므로 호출 뒤에 ReadError를 본다. Stream이 아니면 하는 일이
    // 없다. 오류: 다른 스레드 WrongThread, 닫힌 뒤 ShuttingDown.
    //
    // 사용 예:
    //   if (auto began = data.BeginReads(); !began) { return began; }
    //   library.Call();
    //   if (data.ReadError() != ErrorCode::None) { … 호출의 결과를 버린다 … }
    Result<void> BeginReads() const noexcept;

    // 마지막 BeginReads 뒤의 첫 읽기 오류다(없으면 None).
    ErrorCode ReadError() const noexcept {
        return readError_;
    }

    // 소스를 닫고 부순다. 이미 읽은 Memory·Deferred의 byte는 그대로 쓸 수 있고, 아직 읽지 않은
    // Deferred와 Stream은 이 뒤로 ShuttingDown이다. 진행 중인 읽기는 취소하고 끝나기를 기다린다.
    // 여러 번 불러도 된다. 다른 스레드는 WrongThread다.
    Result<void> Close() noexcept;

private:
    // 스트림 cache의 블록 하나다(비었으면 bytes가 비어 있다).
    struct CachedBlock {
        explicit CachedBlock(Allocator& allocator) noexcept : bytes(allocator) {
        }

        uint64 offset = 0;
        uint64 lastUse = 0;
        Array<uint8> bytes;
    };

    // BeginLoad가 시작한 읽기다. 조각들의 done이 아무 스레드에서나 갱신한다.
    struct PendingLoad {
        explicit PendingLoad(Allocator& allocator) noexcept : bytes(allocator) {
        }

        // 조각 하나가 끝났다(FontReadDone).
        static void OnRead(void* context, ErrorCode error) noexcept;
        void Fail(ErrorCode failure) noexcept;
        bool IsDone() const noexcept;

        Array<uint8> bytes;
        FontLoadWake wake = nullptr;
        // 끝나지 않은 조각 수다(부탁하는 동안에는 1이 더 있다). 0이 되면 만든 스레드가 이 객체를
        // 없앨 수 있다.
        uint32 remaining = 1;
        // 처음 적힌 읽기 오류다.
        ErrorCode error = ErrorCode::None;
    };

    static Result<SharedPtr<FontFaceData>> TryCreateFromSource(Allocator& allocator,
                                                               UniquePtr<FontFaceSource>&& source,
                                                               FontFaceDataKind kind) noexcept;

    Result<void> CheckSource() const noexcept;
    void CloseSource() const noexcept;
    // offset을 담은 소스의 블록이다. 소스가 잘못된 범위를 주면 InvalidArgument다.
    Result<FontByteRange> BlockAt(uint64 offset) const noexcept;
    // offset에서 시작하는 읽기 조각의 끝이다. 블록 경계에서 끊는다.
    Result<uint64> ChunkEnd(uint64 offset) const noexcept;
    Result<void> LoadAll(Array<uint8>& bytes) const noexcept;
    Result<void> StartLoad(FontLoadWake wake) const noexcept;
    // 끝난 읽기를 거둔다.
    Result<void> CollectLoad() const noexcept;
    // 읽은 결과를 자료로 삼는다. 다시 시도할 수 없는 실패는 기억한다.
    Result<void> SettleLoad(Result<void> loaded, Array<uint8>&& bytes) const noexcept;
    CachedBlock* FindCached(uint64 blockOffset) const noexcept;
    Result<CachedBlock*> FillCache(const FontByteRange& block) const noexcept;
    Result<void> ReadBlocks(uint64 offset, Span<uint8> destination) const noexcept;

    Allocator& allocator_;
    FontFaceDataKind kind_ = FontFaceDataKind::Memory;
    uint64 byteCount_ = 0;
    uint64 ownerThread_ = 0;
    usize cacheBlocks_ = 0;
    // 아래는 읽으면서 바뀐다. 원본의 내용은 그대로라 읽는 함수가 const다.
    mutable Array<uint8> bytes_;
    mutable UniquePtr<FontFaceSource> source_;
    // 소스가 있을 때만 있다.
    mutable UniquePtr<PendingLoad> loading_;
    mutable Array<CachedBlock> cache_;
    mutable uint64 useCounter_ = 0;
    // Deferred가 기억한 읽기 실패다.
    mutable ErrorCode loadError_ = ErrorCode::None;
    mutable ErrorCode readError_ = ErrorCode::None;
};

} // namespace rocks::text
