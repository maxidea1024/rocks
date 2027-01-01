#include "SoundClipImportTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AudioTools/SoundClipImporter.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// AU9a1 임포트 채널 순서 시험이다(Docs/Design/AudioSystem 3.50.5절): WAV 채널 마스크(없거나 수가
// 다르면 표준 마스크)로 파일 칸의 위치를 정해 내부 순서(FL FR FC LFE SL SR BL BR, Quad FL FR SL
// SR)로 바꾼다. 표준 7.1(0x63F — BL BR SL SR)의 BL은 내부 BL 칸, 5.1·Quad의 BL·BR은 SL·SR 칸이다.
// 채널 수는 1·2·4·6·8이고(mono로 줄이면 상관없다) 배치 밖 마스크 위치는 거부한다.
using namespace rocks;
namespace sound_clip_import_channel_tests_file {

using namespace rocks::sound_import_test;

namespace {

constexpr uint32 Frames = 4;
constexpr uint16 ExtensibleTag = 0xFFFE;
constexpr uint16 PcmTag = 1;
constexpr uint32 Bits16 = 16;
constexpr uint32 Rate = 48000;

// 칸 c의 모든 frame이 (c + 1) × 1000인 16비트 WAV다. mask가 0이 아니면 extensible + 마스크다.
void BuildChannelWav(Bytes& file, uint32 channels, uint32 mask) noexcept {
    Bytes body(file.data.GetAllocator());
    const bool extensible = mask != 0;
    body.Tag("WAVE");
    body.Tag("fmt ");
    body.Le32(extensible ? 40 : 16);
    body.Le16(extensible ? ExtensibleTag : PcmTag);
    body.Le16(channels);
    body.Le32(Rate);
    const uint32 block = channels * Bits16 / 8;
    body.Le32(Rate * block);
    body.Le16(block);
    body.Le16(Bits16);
    if (extensible) {
        // cbSize, valid bits, 마스크, subformat {00000001-0000-0010-8000-00AA00389B71}.
        const uint8 guidTail[] = {0x00, 0x00, 0x10, 0x00, 0x80, 0x00,
                                  0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
        body.Le16(22);
        body.Le16(Bits16);
        body.Le32(mask);
        body.Le32(PcmTag);
        for (const uint8 value : guidTail) {
            body.U8(value);
        }
    }

    body.Tag("data");
    body.Le32(Frames * block);
    for (uint32 frame = 0; frame < Frames; ++frame) {
        for (uint32 channel = 0; channel < channels; ++channel) {
            body.Le16((channel + 1) * 1000);
        }
    }

    file.Tag("RIFF");
    file.Le32(static_cast<uint32>(body.data.Size()));
    file.Append(body.View());
}

struct ChannelImport {
    ChannelImport(SoundEnv& env, Span<const uint8> bytes,
                  const SoundClipImportOptions* options = nullptr) noexcept
        : sources{{DefaultImportSourceRole, StringView("multi.wav"), bytes}},
          context(env, Span<const AssetImportSource>(sources, 1), options, ObjectHandle{}) {
        result = SoundClipImporter().Import(context);
    }

    // 내부 칸 slot의 첫 표본(Int16 planar bulk)이다.
    int32 SlotValue(uint32 slot) const noexcept {
        const usize at = static_cast<usize>(slot) * Frames * 2;
        if (at + 1 >= context.bulk.Size()) {
            return -1;
        }

        return static_cast<int16>(static_cast<uint16>(context.bulk[at]) |
                                  static_cast<uint16>(context.bulk[at + 1]) << 8);
    }

    AssetImportSource sources[1];
    FakeSoundImportContext context;
    Result<void> result = Result<void>::Success();
};

} // namespace

// 표준 7.1(마스크 0x63F와 마스크 없는 8채널): 파일 FL FR FC LFE BL BR SL SR → 내부 SL 칸 = 파일
// 칸 6, 내부 BL 칸 = 파일 칸 4.
TEST(SoundClipImport_Channel71Order) {
    SoundEnv env;
    REQUIRE(env.ready);
    for (const uint32 mask : {0x63Fu, 0u}) {
        Bytes file(env.allocator);
        BuildChannelWav(file, 8, mask);
        ChannelImport run(env, file.View());
        REQUIRE(run.result);
        REQUIRE(run.context.Imported() != nullptr);
        CHECK(run.context.Imported()->channelCount == 8);
        const int32 expected[] = {1000, 2000, 3000, 4000, 7000, 8000, 5000, 6000};
        for (uint32 slot = 0; slot < 8; ++slot) {
            CHECK(run.SlotValue(slot) == expected[slot]);
        }
    }
}

// 5.1 back 마스크(0x3F)와 side 마스크(0x60F)는 둘 다 파일 칸 4·5를 SL·SR 칸에 둔다. Quad(0x33 FL FR
// BL BR)는 BL·BR을 SL·SR 칸에 둔다(그대로 순서).
TEST(SoundClipImport_Channel51AndQuad) {
    SoundEnv env;
    REQUIRE(env.ready);
    for (const uint32 mask : {0x3Fu, 0x60Fu}) {
        Bytes file(env.allocator);
        BuildChannelWav(file, 6, mask);
        ChannelImport run(env, file.View());
        REQUIRE(run.result);
        for (uint32 slot = 0; slot < 6; ++slot) {
            CHECK(run.SlotValue(slot) == static_cast<int32>((slot + 1) * 1000));
        }
    }

    Bytes quad(env.allocator);
    BuildChannelWav(quad, 4, 0x33);
    ChannelImport run(env, quad.View());
    REQUIRE(run.result);
    for (uint32 slot = 0; slot < 4; ++slot) {
        CHECK(run.SlotValue(slot) == static_cast<int32>((slot + 1) * 1000));
    }
}

// 거부: 3·5채널. 배치 밖 마스크 위치는 표준 순서로 받고 경고한다. mono로
// 줄이면 3채널도 받는다(채널 수 규칙은 결과 clip에 적용된다).
TEST(SoundClipImport_ChannelRejects) {
    SoundEnv env;
    REQUIRE(env.ready);
    for (const uint32 channels : {3u, 5u}) {
        Bytes file(env.allocator);
        BuildChannelWav(file, channels, 0);
        ChannelImport run(env, file.View());
        CHECK(run.context.failCode == AssetDiagnosticCode::UnsupportedSourceFormat);
    }

    // 배치 밖 위치의 마스크(6채널 0x30F — BC 포함, 옛 7.1 wide 0xFF — FLC·FRC)는 표준 순서로 받고
    // 원래 마스크를 경고로 남긴다(3.50.5절).
    struct Fallback {
        uint32 channels;
        uint32 mask;
    };
    const Fallback fallbacks[] = {{6, 0x30F}, {8, 0xFF}};
    for (const Fallback& item : fallbacks) {
        Bytes file(env.allocator);
        BuildChannelWav(file, item.channels, item.mask);
        ChannelImport run(env, file.View());
        REQUIRE(run.result);
        bool warned = false;
        for (const SeenWarning& warning : run.context.warnings) {
            warned = warned || (warning.code == AssetDiagnosticCode::UnsupportedSourceFormat &&
                                warning.detail == item.mask);
        }

        CHECK(warned);
        // 8채널 표준 순서: 파일 칸 6 → 내부 SL 칸.
        if (item.channels == 8) {
            CHECK(run.SlotValue(4) == 7000 && run.SlotValue(6) == 5000);
        }
    }

    Bytes three(env.allocator);
    BuildChannelWav(three, 3, 0);
    SoundClipImportOptions options;
    options.channelHandling = SoundImportChannelHandling::DownmixToMono;
    ChannelImport mono(env, three.View(), &options);
    REQUIRE(mono.result);
    CHECK(mono.context.Imported()->channelCount == 1);
}

} // namespace sound_clip_import_channel_tests_file
