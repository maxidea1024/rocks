#include <Audio/WavFloatWriter.h>
#include <Base/Endian.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// AU10f7f float32 WAV 쓰기 시험이다(Docs/Design/AudioSystem 3.49.4·3.57.44절): 머리 칸 byte(일반
// 2채널 58 byte·확장 6채널 80 byte — 형식·채널·rate·byte rate·마스크·fact·data 크기), 이어 쓰기 중
// UpdateHeader 뒤 파일이 쓴 만큼의 유효한 WAV, Close가 크기를 마저 고침, 잘못된 인자, 한 번에 쓰기.
using namespace rocks;
namespace wav_float_writer_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Rate = 48000;
constexpr usize PlainHeaderBytes = 58;
constexpr usize ExtensibleHeaderBytes = 80;
constexpr usize MaxReadBytes = 1 << 20;
constexpr const char* StreamPath = "WavFloatWriterStream.wav";
constexpr const char* WholePath = "WavFloatWriterWhole.wav";
// 일반 fmt 머리 칸 안 위치다(RIFF 크기·형식·채널·rate·byte rate·block align·fact frame·data 크기).
constexpr usize RiffSizeAt = 4;
constexpr usize FormatAt = 20;
constexpr usize ChannelsAt = 22;
constexpr usize RateAt = 24;
constexpr usize ByteRateAt = 28;
constexpr usize BlockAlignAt = 32;
constexpr usize PlainFactFramesAt = 46;
constexpr usize PlainDataSizeAt = 54;
constexpr usize ExtensibleMaskAt = 40;
constexpr usize ExtensibleDataSizeAt = 76;

bool Tagged(const uint8* at, const char (&tag)[5]) noexcept {
    for (usize index = 0; index < 4; ++index) {
        if (at[index] != static_cast<uint8>(tag[index])) {
            return false;
        }
    }

    return true;
}

bool ReadBack(const char* path, Array<uint8>& bytes) noexcept {
    bool existed = false;
    return ReadWholeFile(platform::PhysicalFileSystem(), StringView(path), MaxReadBytes, bytes,
                         existed) &&
           existed;
}

void Remove(const char* path) noexcept {
    (void)platform::PhysicalFileSystem().Delete(path, StringView(path).ByteCount());
}

} // namespace

// 머리 칸: 2채널은 일반 fmt 58 byte, 6채널은 확장 fmt 80 byte(5.1 마스크)다.
TEST(Audio_WavFloatHeader) {
    uint8 header[MaxWavFloatHeaderBytes];
    REQUIRE(BuildWavFloatHeader(header, 2, Rate, 10, NoWavChannelMask) == PlainHeaderBytes);
    CHECK(Tagged(header, "RIFF"));
    CHECK(Tagged(header + 8, "WAVE"));
    CHECK(LoadLittleEndian<uint32>(header + RiffSizeAt) == PlainHeaderBytes - 8 + 10 * 2 * 4);
    CHECK(LoadLittleEndian<uint16>(header + FormatAt) == 3);
    CHECK(LoadLittleEndian<uint16>(header + ChannelsAt) == 2);
    CHECK(LoadLittleEndian<uint32>(header + RateAt) == Rate);
    CHECK(LoadLittleEndian<uint32>(header + ByteRateAt) == Rate * 2 * 4);
    CHECK(LoadLittleEndian<uint16>(header + BlockAlignAt) == 8);
    CHECK(Tagged(header + PlainFactFramesAt - 8, "fact"));
    CHECK(LoadLittleEndian<uint32>(header + PlainFactFramesAt) == 10);
    CHECK(Tagged(header + PlainDataSizeAt - 4, "data"));
    CHECK(LoadLittleEndian<uint32>(header + PlainDataSizeAt) == 10 * 2 * 4);

    REQUIRE(BuildWavFloatHeader(header, 6, Rate, 4, StandardWavChannelMask(6)) ==
            ExtensibleHeaderBytes);
    CHECK(LoadLittleEndian<uint16>(header + FormatAt) == 0xFFFE);
    CHECK(LoadLittleEndian<uint32>(header + ExtensibleMaskAt) == 0x60F);
    CHECK(LoadLittleEndian<uint32>(header + ExtensibleDataSizeAt) == 4 * 6 * 4);
    CHECK(StandardWavChannelMask(3) == NoWavChannelMask);
    CHECK(StandardWavChannelMask(8) == 0x63F);
}

// 이어 쓰기: UpdateHeader 뒤 파일은 쓴 frame까지의 WAV이고, Close가 남은 frame을 반영한다.
// 잘못된 인자(채널 0·이미 열림·채널 배수 아님)는 InvalidArgument다.
TEST(Audio_WavFloatStream) {
    SystemAllocator allocator;
    Remove(StreamPath);
    {
        WavFloatFileWriter writer;
        CHECK(writer.Open(StreamPath, 0, Rate).Error() == ErrorCode::InvalidArgument);
        REQUIRE(writer.Open(StreamPath, 2, Rate));
        CHECK(writer.Open(StreamPath, 2, Rate).Error() == ErrorCode::InvalidArgument);
        const float first[] = {0.25f, -0.25f, 0.5f, -0.5f};
        const float odd[] = {1.0f};
        CHECK(writer.Write(Span<const float>(odd, 1)).Error() == ErrorCode::InvalidArgument);
        REQUIRE(writer.Write(Span<const float>(first, 4)));
        REQUIRE(writer.UpdateHeader());
        Array<uint8> bytes(allocator);
        REQUIRE(ReadBack(StreamPath, bytes));
        REQUIRE(bytes.Size() == PlainHeaderBytes + sizeof(first));
        CHECK(LoadLittleEndian<uint32>(bytes.Data() + PlainFactFramesAt) == 2);
        CHECK(LoadLittleEndian<uint32>(bytes.Data() + PlainDataSizeAt) == sizeof(first));

        const float second[] = {0.75f, -0.75f};
        REQUIRE(writer.Write(Span<const float>(second, 2)));
        CHECK(writer.Frames() == 3);
        REQUIRE(writer.Close());
        CHECK(!writer.IsOpen());
        Array<uint8> closed(allocator);
        REQUIRE(ReadBack(StreamPath, closed));
        REQUIRE(closed.Size() == PlainHeaderBytes + sizeof(first) + sizeof(second));
        CHECK(LoadLittleEndian<uint32>(closed.Data() + PlainFactFramesAt) == 3);
        float last = 0.0f;
        platform::MemoryCopy(&last, closed.Data() + closed.Size() - sizeof(float), sizeof(float));
        CHECK(last == -0.75f);
    }

    Remove(StreamPath);
}

// 한 번에 쓰기(audio.capture 경로): 4채널은 확장 fmt·Quad 마스크다.
TEST(Audio_WavFloatWholeFile) {
    SystemAllocator allocator;
    Remove(WholePath);
    const float samples[] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f};
    REQUIRE(WriteWavFloatFile(WholePath, Span<const float>(samples, 8), 4, Rate,
                              StandardWavChannelMask(4)));
    Array<uint8> bytes(allocator);
    REQUIRE(ReadBack(WholePath, bytes));
    REQUIRE(bytes.Size() == ExtensibleHeaderBytes + sizeof(samples));
    CHECK(LoadLittleEndian<uint32>(bytes.Data() + ExtensibleMaskAt) == 0x33);
    CHECK(LoadLittleEndian<uint32>(bytes.Data() + ExtensibleDataSizeAt) == sizeof(samples));
    Remove(WholePath);
}

} // namespace wav_float_writer_tests_file
