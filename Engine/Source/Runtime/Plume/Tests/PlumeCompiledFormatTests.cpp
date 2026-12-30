#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledFormat.h>
#include <TestSupport/Test.h>

// PU3a 컴파일 결과 형식 틀 시험이다(Docs/Design/Plume/04-AssetModel.ko.md 4.11.4절): 왕복, 같은
// 입력 같은 byte, 검사 실패 경우마다 하나.
namespace plume_compiled_format_tests_file {

using namespace rocks;

namespace {

constexpr usize HeaderBytes = 16;
constexpr usize TableEntryBytes = 20;
constexpr usize VersionOffset = 4;
constexpr usize CountOffset = 8;
constexpr usize ReservedOffset = 12;

Allocator& FormatAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

const uint8 ScriptBytes[] = {1, 2, 3, 4, 5};
const uint8 LayoutBytes[] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 11};
const uint8 StatsBytes[] = {42};

// 종류 순서가 아닌 입력 셋(빈 구역 하나 포함)으로 쓴다.
Array<uint8> WriteSample() noexcept {
    const PlumeCompiledSectionView sections[] = {
        {PlumeCompiledSection::Stats, Span<const uint8>(StatsBytes, sizeof(StatsBytes))},
        {PlumeCompiledSection::SystemScripts, Span<const uint8>(ScriptBytes, sizeof(ScriptBytes))},
        {PlumeCompiledSection::LiveConstants, Span<const uint8>()},
        {PlumeCompiledSection::ParticleLayouts,
         Span<const uint8>(LayoutBytes, sizeof(LayoutBytes))},
    };
    Array<uint8> bytes(FormatAllocator());
    if (!WritePlumeCompiledSystem(sections, bytes)) {
        bytes.Clear();
    }

    return bytes;
}

void PutU32(Array<uint8>& bytes, usize offset, uint32 value) noexcept {
    platform::MemoryCopy(bytes.Data() + offset, &value, sizeof(value));
}

void PutU64(Array<uint8>& bytes, usize offset, uint64 value) noexcept {
    platform::MemoryCopy(bytes.Data() + offset, &value, sizeof(value));
}

bool Same(Span<const uint8> left, const uint8* right, usize size) noexcept {
    return left.Size() == size && platform::MemoryEquals(left.Data(), right, size);
}

ErrorCode ReadError(const Array<uint8>& bytes) noexcept {
    PlumeCompiledSections sections;
    auto read = ReadPlumeCompiledSystem(bytes.View(), sections);
    return read ? ErrorCode::None : read.Error();
}

} // namespace

TEST(Plume_CompiledFormatRoundTripAndDeterminism) {
    const Array<uint8> bytes = WriteSample();
    REQUIRE(!bytes.IsEmpty());
    CHECK(bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'M' && bytes[3] == 'C');
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bytes.View(), sections)));
    CHECK(
        Same(sections.Get(PlumeCompiledSection::SystemScripts), ScriptBytes, sizeof(ScriptBytes)));
    CHECK(Same(sections.Get(PlumeCompiledSection::ParticleLayouts), LayoutBytes,
               sizeof(LayoutBytes)));
    CHECK(Same(sections.Get(PlumeCompiledSection::Stats), StatsBytes, sizeof(StatsBytes)));
    CHECK(sections.Get(PlumeCompiledSection::LiveConstants).IsEmpty());
    CHECK(sections.Get(PlumeCompiledSection::EmitterScripts).IsEmpty());
    // 구역 셋(빈 구역은 표에 없다)이고 본문은 8 byte 정렬이다.
    uint32 count = 0;
    platform::MemoryCopy(&count, bytes.Data() + CountOffset, sizeof(count));
    CHECK(count == 3);
    const uint8* body = sections.Get(PlumeCompiledSection::ParticleLayouts).Data();
    CHECK(static_cast<usize>(body - bytes.Data()) % 8 == 0);

    const Array<uint8> again = WriteSample();
    REQUIRE(again.Size() == bytes.Size());
    CHECK(platform::MemoryEquals(again.Data(), bytes.Data(), bytes.Size()));

    // 구역이 없으면 머리뿐이다.
    Array<uint8> empty(FormatAllocator());
    REQUIRE(
        static_cast<bool>(WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(), empty)));
    CHECK(empty.Size() == HeaderBytes);
    CHECK(ReadError(empty) == ErrorCode::None);
}

TEST(Plume_CompiledFormatRejectsBadWrites) {
    Array<uint8> bytes(FormatAllocator());
    const PlumeCompiledSectionView twice[] = {
        {PlumeCompiledSection::Stats, Span<const uint8>(StatsBytes, 1)},
        {PlumeCompiledSection::Stats, Span<const uint8>(StatsBytes, 1)},
    };
    CHECK(WritePlumeCompiledSystem(twice, bytes).Error() == ErrorCode::InvalidArgument);
    const PlumeCompiledSectionView unknown[] = {
        {static_cast<PlumeCompiledSection>(0), Span<const uint8>(StatsBytes, 1)},
    };
    CHECK(WritePlumeCompiledSystem(unknown, bytes).Error() == ErrorCode::InvalidArgument);
    const PlumeCompiledSectionView beyond[] = {
        {static_cast<PlumeCompiledSection>(PlumeCompiledSectionCount + 1),
         Span<const uint8>(StatsBytes, 1)},
    };
    CHECK(WritePlumeCompiledSystem(beyond, bytes).Error() == ErrorCode::InvalidArgument);
}

TEST(Plume_CompiledFormatRejectsCorruptReads) {
    const Array<uint8> good = WriteSample();
    REQUIRE(!good.IsEmpty());
    // 첫 표 항목(SystemScripts)과 둘째 항목(ParticleLayouts)의 위치다.
    const usize firstEntry = HeaderBytes;
    const usize secondEntry = HeaderBytes + TableEntryBytes;
    const auto mutate = [&](auto&& change) noexcept {
        Array<uint8> copy(FormatAllocator());
        (void)copy.TryAppend(good.View());
        change(copy);
        return ReadError(copy);
    };

    CHECK(mutate([](Array<uint8>& bytes) noexcept { (void)bytes.TryResize(HeaderBytes - 1); }) ==
          ErrorCode::CorruptData);
    CHECK(mutate([](Array<uint8>& bytes) noexcept { bytes[0] = 'X'; }) == ErrorCode::CorruptData);
    CHECK(mutate([](Array<uint8>& bytes) noexcept {
              PutU32(bytes, VersionOffset, PlumeCompiledFormatVersion + 1);
          }) == ErrorCode::Unsupported);
    // 앞 판(판 4 — uniform 근원 표지 칸이 없던 판)도 읽지 않는다(이전 판 호환 없음 — 다시 쿠킹).
    CHECK(mutate([](Array<uint8>& bytes) noexcept {
              PutU32(bytes, VersionOffset, PlumeCompiledFormatVersion - 1);
          }) == ErrorCode::Unsupported);
    CHECK(mutate([](Array<uint8>& bytes) noexcept {
              PutU32(bytes, CountOffset, PlumeCompiledSectionCount + 1);
          }) == ErrorCode::CorruptData);
    CHECK(mutate([](Array<uint8>& bytes) noexcept { (void)bytes.TryResize(HeaderBytes + 10); }) ==
          ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept { PutU32(bytes, firstEntry, 0); }) ==
          ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept {
              PutU32(bytes, secondEntry, static_cast<uint32>(PlumeCompiledSection::SystemScripts));
          }) == ErrorCode::CorruptData);
    // 표 안을 가리키는 구역, 파일 밖 구역, 정렬 위반, 겹침.
    CHECK(mutate([&](Array<uint8>& bytes) noexcept {
              PutU64(bytes, firstEntry + 4, HeaderBytes);
          }) == ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept {
              PutU64(bytes, firstEntry + 12, good.Size());
          }) == ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept {
              uint64 offset = 0;
              platform::MemoryCopy(&offset, bytes.Data() + firstEntry + 4, sizeof(offset));
              PutU64(bytes, firstEntry + 4, offset + 1);
          }) == ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept { PutU64(bytes, firstEntry + 12, 9); }) ==
          ErrorCode::CorruptData);
    // 머리의 예약 칸은 0이어야 한다.
    CHECK(mutate([](Array<uint8>& bytes) noexcept { PutU32(bytes, ReservedOffset, 1); }) ==
          ErrorCode::CorruptData);
    // 없는 종류(마지막 종류 다음), 크기 0 항목(빈 구역은 표에 두지 않는다), 파일 끝 뒤 위치.
    CHECK(mutate([&](Array<uint8>& bytes) noexcept {
              PutU32(bytes, secondEntry, PlumeCompiledSectionCount + 1);
          }) == ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept { PutU64(bytes, firstEntry + 12, 0); }) ==
          ErrorCode::CorruptData);
    CHECK(mutate([&](Array<uint8>& bytes) noexcept {
              PutU64(bytes, firstEntry + 4, good.Size() + 8);
          }) == ErrorCode::CorruptData);
}

} // namespace plume_compiled_format_tests_file
