#include "Mp3TestFixtures.h"
#include "SoundClipImportTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioTools/ImpulseResponseImporter.h>
#include <AudioTools/SoundClipImporter.h>
#include <Platform/Memory.h>

// AU10e2 임펄스 응답 임포터 시험이다(Docs/Design/AudioSystem 3.56.4·3.56.7절): 등록(기본 확장자
// 없음 — SoundClip 임포터와 함께), float planar bulk·필드, 범위 밖 경고, 채널 3 거부, LAME tag 없는
// MP3의 priming 경고, 재임포트가 사용자 설정을 지킴.
using namespace rocks;
namespace impulse_response_importer_tests_file {

namespace {

using FakeImpulseImportContext = sound_import_test::FakeAudioImportContext<ImpulseResponse>;

constexpr uint32 FloatWavFormat = 3;
constexpr uint32 FloatWavBits = 32;
constexpr uint32 ImpulseTestRate = 44100;

struct ImpulseImportRun {
    ImpulseImportRun(sound_import_test::SoundEnv& env, StringView path, Span<const uint8> bytes,
                     ObjectHandle existing = {}) noexcept
        : sources{{DefaultImportSourceRole, path, bytes}},
          context(env, Span<const AssetImportSource>(sources, 1), nullptr, existing) {
        result = ImpulseResponseImporter().Import(context);
    }

    AssetImportSource sources[1];
    FakeImpulseImportContext context;
    Result<void> result = Result<void>::Success();
};

void FloatSamples(sound_import_test::Bytes& out, Span<const float> values) noexcept {
    for (const float value : values) {
        uint32 raw = 0;
        platform::MemoryCopy(&raw, &value, sizeof(raw));
        out.Le32(raw);
    }
}

// interleaved float WAV다.
void FloatWav(sound_import_test::Bytes& file, uint32 channels, Span<const float> interleaved,
              Allocator& allocator) noexcept {
    sound_import_test::Bytes samples(allocator);
    FloatSamples(samples, interleaved);
    sound_import_test::WavSpec spec;
    spec.formatTag = FloatWavFormat;
    spec.bitsPerSample = FloatWavBits;
    spec.channels = channels;
    spec.sampleRate = ImpulseTestRate;
    sound_import_test::BuildWav(file, spec, samples.View());
}

float StoredImpulseFloat(const Array<uint8>& bulk, usize index) noexcept {
    const uint8* at = bulk.Data() + index * 4;
    const uint32 raw = static_cast<uint32>(at[0]) | static_cast<uint32>(at[1]) << 8 |
                       static_cast<uint32>(at[2]) << 16 | static_cast<uint32>(at[3]) << 24;
    float value = 0.0f;
    platform::MemoryCopy(&value, &raw, sizeof(value));
    return value;
}

bool HasWarning(const Array<sound_import_test::SeenWarning>& warnings, AssetDiagnosticCode code,
                uint64* detail = nullptr) noexcept {
    for (const sound_import_test::SeenWarning& warning : warnings) {
        if (warning.code == code) {
            if (detail != nullptr) {
                *detail = warning.detail;
            }

            return true;
        }
    }

    return false;
}

} // namespace

// 등록: SoundClip 임포터와 같은 표에 함께 오른다(기본 확장자가 없어 충돌하지 않는다 — wav의 기본은
// SoundClip). null state는 InvalidArgument다.
TEST(ImpulseResponseImport_RegistersBesideSoundClip) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    AssetImporterTable table(env.allocator, env.types);
    SoundClipImporter sound;
    ImpulseResponseImporter impulse;
    Array<AssetImporterRegistration> tokens(env.allocator);
    REQUIRE(RegisterSoundClipImporter(&sound, table, tokens));
    REQUIRE(RegisterImpulseResponseImporter(&impulse, table, tokens));
    CHECK(tokens.Size() == 2);
    CHECK(table.FindByExtension("wav") == &sound);
    CHECK(table.FindByName(ImpulseResponseImporterName) == &impulse);
    CHECK(RegisterImpulseResponseImporter(nullptr, table, tokens).Error() ==
          ErrorCode::InvalidArgument);
}

// stereo float WAV: 필드와 planar LE float bulk(채널마다 이어 담음 — 값이 정확히 같다), 범위 밖
// 표본은 경고(detail = |peak| × 1000), 재임포트는 사용자 설정을 지킨다.
TEST(ImpulseResponseImport_FloatPlanarBulk) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    const float interleaved[] = {1.0f, -0.25f, 0.5f, 0.125f, -0.75f, 0.0f};
    sound_import_test::Bytes file(env.allocator);
    FloatWav(file, 2, Span<const float>(interleaved), env.allocator);
    ImpulseImportRun run(env, "hall.wav", file.View());
    REQUIRE(run.result);
    ImpulseResponse* impulse = run.context.Imported();
    REQUIRE(impulse != nullptr);
    CHECK(impulse->channelCount == 2);
    CHECK(impulse->sampleRate == ImpulseTestRate);
    CHECK(impulse->frameCount == 3);
    CHECK(impulse->samples.rawBytes == 2 * 3 * 4);
    REQUIRE(run.context.bulk.Size() == 2 * 3 * 4);
    const float planar[] = {1.0f, 0.5f, -0.75f, -0.25f, 0.125f, 0.0f};
    bool same = true;
    for (usize index = 0; index < 6; ++index) {
        same = same && StoredImpulseFloat(run.context.bulk, index) == planar[index];
    }

    CHECK(same);
    CHECK(run.context.warnings.Size() == 0);
    CHECK(impulse->normalizationVolumeDb == DefaultImpulseNormalizationDb);
    CHECK(!impulse->trueStereo);

    impulse->normalizationVolumeDb = -12.0f;
    impulse->trueStereo = true;
    const float loud[] = {1.5f, 0.0f, -0.5f, 0.25f};
    sound_import_test::Bytes louder(env.allocator);
    FloatWav(louder, 2, Span<const float>(loud), env.allocator);
    ImpulseImportRun again(env, "hall.wav", louder.View(), run.context.output);
    REQUIRE(again.result);
    CHECK(impulse->frameCount == 2);
    CHECK(impulse->normalizationVolumeDb == -12.0f);
    CHECK(impulse->trueStereo);
    uint64 detail = 0;
    CHECK(
        HasWarning(again.context.warnings, AssetDiagnosticCode::SourceSamplesOutOfRange, &detail));
    CHECK(detail == 1500);
}

// 채널 3은 InvalidSetting(detail = 채널 수)이다. LAME tag 없는 MP3는 priming을 자르지 못해
// 경고하고, tag가 있으면 경고가 없다.
TEST(ImpulseResponseImport_RejectsAndWarns) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    const float three[] = {0.1f, 0.2f, 0.3f};
    sound_import_test::Bytes file(env.allocator);
    FloatWav(file, 3, Span<const float>(three), env.allocator);
    ImpulseImportRun rejected(env, "three.wav", file.View());
    CHECK(rejected.result.Error() == ErrorCode::Unsupported);
    CHECK(rejected.context.failCode == AssetDiagnosticCode::InvalidSetting);
    CHECK(rejected.context.failDetail == 3);

    ImpulseImportRun untagged(env, "plate.mp3",
                              Span<const uint8>(audio::mp3fixtures::Mp3MonoNoTag));
    REQUIRE(untagged.result);
    CHECK(HasWarning(untagged.context.warnings, AssetDiagnosticCode::SourcePrimingUnknown));
    ImpulseImportRun tagged(env, "plate.mp3", Span<const uint8>(audio::mp3fixtures::Mp3MonoLame));
    REQUIRE(tagged.result);
    CHECK(!HasWarning(tagged.context.warnings, AssetDiagnosticCode::SourcePrimingUnknown));
    CHECK(tagged.context.Imported()->channelCount == 1);
}

} // namespace impulse_response_importer_tests_file
