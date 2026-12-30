// 글꼴 라이브러리의 프로세스 전역 상태다(Docs/Design/Font 6.8·8.2절): ICU 할당 hook과 데이터 등록,
// HarfBuzz 할당 hook(hb_*_impl = RocksHarfBuzz*). 둘 다 Core LibraryHeap(프로세스 수명 Rocks
// 할당기, 크기 머리를 둔 malloc 호환 블록)을 쓴다. u_cleanup은 부르지 않는다.
#include "TextLibraries.h"

#include <Core/Encoding/ByteReader.h>
#include <Core/Memory/LibraryHeap.h>
#include <Core/Text/StringView.h>
#include <Platform/Sync.h>
#include <Base/PlacementNew.h>
#include <string.h>
#include <unicode/uclean.h>
#include <unicode/udata.h>
#include <unicode/umachine.h>

namespace rocks::text::detail {

namespace {

void* U_CALLCONV IcuAlloc(const void*, size_t size) {
    return LibraryHeapAllocate(size);
}

void* U_CALLCONV IcuRealloc(const void*, void* memory, size_t size) {
    return LibraryHeapReallocate(memory, size);
}

void U_CALLCONV IcuFree(const void*, void* memory) {
    LibraryHeapFree(memory);
}

struct LibraryState {
    platform::Mutex mutex;
    // LibraryHeap에 복사한 자료다. ICU가 계속 읽으므로 풀지 않는다.
    void* icuData = nullptr;
    usize icuDataSize = 0;
    bool ready = false;
};

LibraryState& State() noexcept {
    alignas(LibraryState) static unsigned char storage[sizeof(LibraryState)];
    static LibraryState* state = ::new (static_cast<void*>(storage)) LibraryState();
    return *state;
}

// ICU 공용 자료 머리의 고정 부분이다(ucmndata.h MappedData·UDataInfo): 머리 크기 uint16, 매직 둘,
// UDataInfo 앞 8 byte, 형식 네 글자.
constexpr uint8 IcuMagic1 = 0xDA;
constexpr uint8 IcuMagic2 = 0x27;
constexpr usize IcuInfoPrefixSize = 8;
constexpr StringView IcuCommonDataFormat = "CmnD";
// 항목 이름의 앞부분이다. 이름은 "icudt79l/brkitr/char.brk"처럼 패키지 이름으로 시작한다.
constexpr StringView IcuEntryPrefix = U_ICUDATA_NAME "/";

StringView TextOf(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

} // namespace

bool MatchesLinkedIcu(Span<const uint8> icuData) noexcept {
    ByteReader header(icuData);
    const usize headerSize = header.ReadU16LE();
    const bool magic = header.ReadU8() == IcuMagic1 && header.ReadU8() == IcuMagic2;
    (void)header.Take(IcuInfoPrefixSize);
    const Span<const uint8> format = header.Take(IcuCommonDataFormat.ByteCount());
    if (header.Failed() || !magic || TextOf(format) != IcuCommonDataFormat ||
        headerSize > icuData.Size()) {
        return false;
    }

    // 목록은 머리 바로 뒤다: 항목 수, 이어서 항목마다 이름과 자료의 위치(목록의 시작부터 센다).
    const Span<const uint8> toc = icuData.Mid(headerSize);
    ByteReader entries(toc);
    const uint32 count = entries.ReadU32LE();
    if (count == 0) {
        return false;
    }

    // 항목 수는 믿지 않는다. 자료보다 크면 읽기가 실패해 끝난다.
    for (uint32 index = 0; index < count; ++index) {
        const usize nameOffset = entries.ReadU32LE();
        const usize dataOffset = entries.ReadU32LE();
        if (entries.Failed() || nameOffset >= toc.Size() || dataOffset >= toc.Size() ||
            !TextOf(toc.Mid(nameOffset))
                 .StartsWith(IcuEntryPrefix, StringComparison::CaseSensitive)) {
            return false;
        }
    }

    return true;
}

Result<void> Initialize(Span<const uint8> icuData) noexcept {
    if (icuData.Size() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LibraryState& state = State();
    platform::LockGuard lock(state.mutex);
    if (state.ready) {
        const bool same = state.icuDataSize == icuData.Size() &&
                          memcmp(state.icuData, icuData.Data(), icuData.Size()) == 0;
        return same ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!MatchesLinkedIcu(icuData)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    UErrorCode status = U_ZERO_ERROR;
    u_setMemoryFunctions(nullptr, IcuAlloc, IcuRealloc, IcuFree, &status);
    if (U_FAILURE(status)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // LibraryHeap의 정렬(16 byte 이상)은 ICU 자료가 바라는 정렬을 만족한다.
    void* const owned = LibraryHeapAllocate(icuData.Size());
    if (owned == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    memcpy(owned, icuData.Data(), icuData.Size());
    udata_setCommonData(owned, &status);
    // 경고(U_USING_DEFAULT_WARNING)도 등록하지 못했다는 뜻이다. 등록하지 못한 자료는 ICU가 쥐지
    // 않으므로 푼다.
    if (status != U_ZERO_ERROR) {
        LibraryHeapFree(owned);
        return Result<void>::Failure(status == U_MEMORY_ALLOCATION_ERROR
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    state.icuData = owned;
    state.icuDataSize = icuData.Size();
    state.ready = true;
    return Result<void>::Success();
}

bool IsInitialized() noexcept {
    LibraryState& state = State();
    platform::LockGuard lock(state.mutex);
    return state.ready;
}

} // namespace rocks::text::detail

// HarfBuzz 할당 hook이다(ThirdParty.json defines의 hb_*_impl — HarfBuzz를 링크하는 모듈이
// 정의한다).
extern "C" void* RocksHarfBuzzMalloc(size_t size) {
    return rocks::LibraryHeapAllocate(size);
}

extern "C" void* RocksHarfBuzzCalloc(size_t count, size_t size) {
    return rocks::LibraryHeapAllocateZeroed(count, size);
}

extern "C" void* RocksHarfBuzzRealloc(void* memory, size_t size) {
    return rocks::LibraryHeapReallocate(memory, size);
}

extern "C" void RocksHarfBuzzFree(void* memory) {
    rocks::LibraryHeapFree(memory);
}
