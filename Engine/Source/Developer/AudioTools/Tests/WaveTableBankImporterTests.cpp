#include "SoundClipImportTestSupport.h"

#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <AudioTools/SoundClipImporter.h>
#include <AudioTools/WaveTableBankImporter.h>
#include <Base/InitializerList.h>
#include <Platform/Memory.h>

// AU10f10c WaveTable bank 원본 임포터 시험이다(Docs/Design/AudioSystem 3.57.47절 f10c): 등록(기본
// 확장자 없음 — SoundClip 옆), 16비트 WAV(s/32768)·float WAV(줄이지 않음), 표본률·경로·curve File,
// 채널 고르기·감기(재임포트), 재임포트가 사용자 설정을 지킴, 여러 entry·사이 기본 entry, 역할 오류,
// frame 0·유한하지 않은 표본, 실패하면 bank 그대로, 임포트 뒤 RebuildTables 표.
using namespace rocks;
namespace wave_table_bank_importer_tests_file {

namespace {

using FakeBankImportContext = sound_import_test::FakeAudioImportContext<WaveTableBank>;

constexpr uint32 BankFloatWavFormat = 3;
constexpr uint32 BankFloatWavBits = 32;
constexpr uint32 BankTestRate = 44100;
// 16비트 표본 값 하나의 float 배율이다(디코더 규칙 — s/32768).
constexpr float BankPcm16Scale = 1.0f / 32768.0f;

struct BankImportRun {
    BankImportRun(sound_import_test::SoundEnv& env, Span<const AssetImportSource> sources,
                  ObjectHandle existing = {}) noexcept
        : context(env, sources, nullptr, existing) {
        result = WaveTableBankImporter().Import(context);
    }

    FakeBankImportContext context;
    Result<void> result = Result<void>::Success();
};

// interleaved 16비트 WAV다.
void Pcm16Wav(sound_import_test::Bytes& file, uint32 channels, uint32 rate,
              Span<const int32> interleaved, Allocator& allocator) noexcept {
    sound_import_test::Bytes samples(allocator);
    for (const int32 value : interleaved) {
        samples.Le16(static_cast<uint32>(value));
    }

    sound_import_test::WavSpec spec;
    spec.channels = channels;
    spec.sampleRate = rate;
    sound_import_test::BuildWav(file, spec, samples.View());
}

// interleaved float WAV다.
void FloatWav(sound_import_test::Bytes& file, uint32 channels, uint32 rate,
              Span<const float> interleaved, Allocator& allocator) noexcept {
    sound_import_test::Bytes samples(allocator);
    for (const float value : interleaved) {
        uint32 raw = 0;
        platform::MemoryCopy(&raw, &value, sizeof(raw));
        samples.Le32(raw);
    }

    sound_import_test::WavSpec spec;
    spec.formatTag = BankFloatWavFormat;
    spec.bitsPerSample = BankFloatWavBits;
    spec.channels = channels;
    spec.sampleRate = rate;
    sound_import_test::BuildWav(file, spec, samples.View());
}

float StoredBankFloat(const Array<uint8>& bulk, usize index) noexcept {
    const uint8* at = bulk.Data() + index * 4;
    const uint32 raw = static_cast<uint32>(at[0]) | static_cast<uint32>(at[1]) << 8 |
                       static_cast<uint32>(at[2]) << 16 | static_cast<uint32>(at[3]) << 24;
    float value = 0.0f;
    platform::MemoryCopy(&value, &raw, sizeof(value));
    return value;
}

// bulk byte가 기대 표본과 정확히 같은지다.
bool SameBankSamples(const Array<uint8>& bulk, Span<const float> expected) noexcept {
    if (bulk.Size() != expected.Size() * 4) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (StoredBankFloat(bulk, index) != expected[index]) {
            return false;
        }
    }

    return true;
}

// 가짜 문맥이 모은 bulk를 bulkId(1부터)로 읽는다.
Result<Span<const uint8>> ReadImportedBulk(void* context, const BulkDataRef& ref) noexcept {
    const auto& fake = *static_cast<const FakeBankImportContext*>(context);
    if (ref.bulkId == 0 || ref.bulkId > fake.bulks.Size()) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return Result<Span<const uint8>>::Success(fake.bulks[ref.bulkId - 1].View());
}

} // namespace

// 등록: SoundClip 임포터와 같은 표에 오른다(기본 확장자가 없어 wav의 기본은 SoundClip). null
// state는 InvalidArgument다.
TEST(WaveTableBankImport_RegistersBesideSoundClip) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    AssetImporterTable table(env.allocator, env.types);
    SoundClipImporter sound;
    WaveTableBankImporter bank;
    Array<AssetImporterRegistration> tokens(env.allocator);
    REQUIRE(RegisterSoundClipImporter(&sound, table, tokens));
    REQUIRE(RegisterWaveTableBankImporter(&bank, table, tokens));
    CHECK(tokens.Size() == 2);
    CHECK(table.FindByExtension("wav") == &sound);
    CHECK(table.FindByName(WaveTableBankImporterName) == &bank);
    CHECK(bank.Info().variableSourcesOnly);
    CHECK(RegisterWaveTableBankImporter(nullptr, table, tokens).Error() ==
          ErrorCode::InvalidArgument);
}

// 16비트 stereo WAV: 새 entry는 curve File·bitDepth 기본이고 channelIndex 0 채널(s/32768)·표본률·
// 경로를 쓴다. 재임포트는 channelIndex(1, 3 = 감김)를 따르고 curve·처리 설정을 지킨다.
TEST(WaveTableBankImport_Pcm16Channels) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    const int32 interleaved[] = {16384, -32768, -4096, 4096, 0, 32767};
    sound_import_test::Bytes file(env.allocator);
    Pcm16Wav(file, 2, BankTestRate, Span<const int32>(interleaved), env.allocator);
    const AssetImportSource sources[] = {{"entry:0", "saw.wav", file.View()}};
    BankImportRun run(env, Span<const AssetImportSource>(sources));
    REQUIRE(run.result);
    WaveTableBank* bank = run.context.Imported();
    REQUIRE(bank != nullptr);
    REQUIRE(bank->entries.Size() == 1);
    WaveTableBankEntry& entry = bank->entries[0];
    CHECK(entry.curve == WaveTableEntryCurve::File);
    CHECK(entry.bitDepth == WaveTableEntryBitDepth::Pcm16);
    CHECK(entry.file.sourceSampleRate == BankTestRate);
    CHECK(entry.file.sourcePath.View() == "saw.wav");
    CHECK(entry.file.source.rawBytes == 3 * 4);
    const float left[] = {0.5f, -4096.0f * BankPcm16Scale, 0.0f};
    CHECK(SameBankSamples(run.context.bulk, Span<const float>(left)));
    CHECK(run.context.warnings.Size() == 0);

    entry.curve = WaveTableEntryCurve::Sin;
    entry.file.channelIndex = 1;
    entry.file.normalize = false;
    entry.file.top = 0.25f;
    BankImportRun again(env, Span<const AssetImportSource>(sources), run.context.output);
    REQUIRE(again.result);
    const float right[] = {-1.0f, 4096.0f * BankPcm16Scale, 32767.0f * BankPcm16Scale};
    CHECK(SameBankSamples(again.context.bulk, Span<const float>(right)));
    CHECK(bank->entries.Size() == 1);
    CHECK(entry.curve == WaveTableEntryCurve::Sin);
    CHECK(!entry.file.normalize);
    CHECK(entry.file.top == 0.25f);
    CHECK(entry.file.channelIndex == 1);

    entry.file.channelIndex = 3;
    BankImportRun wrapped(env, Span<const AssetImportSource>(sources), run.context.output);
    REQUIRE(wrapped.result);
    CHECK(SameBankSamples(wrapped.context.bulk, Span<const float>(right)));
}

// float WAV는 값 그대로다(줄이지 않음). 임포트한 원본으로 RebuildTables가 만든 표(FixedSampleRate·
// 원본과 같은 표본률·Float·normalize 끔)는 원본과 같다.
TEST(WaveTableBankImport_FloatExactAndRebuild) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    const float samples[] = {0.1234567f, -0.987654f, 0.5f, 0.25f};
    sound_import_test::Bytes file(env.allocator);
    FloatWav(file, 1, DefaultWaveTableBankSampleRate, Span<const float>(samples), env.allocator);
    const AssetImportSource sources[] = {{"entry:0", "pad.wav", file.View()}};
    BankImportRun run(env, Span<const AssetImportSource>(sources));
    REQUIRE(run.result);
    CHECK(SameBankSamples(run.context.bulk, Span<const float>(samples)));
    WaveTableBank* bank = run.context.Imported();
    REQUIRE(bank != nullptr);
    bank->sampleMode = WaveTableBankSampleMode::FixedSampleRate;
    bank->entries[0].bitDepth = WaveTableEntryBitDepth::Float;
    bank->entries[0].file.normalize = false;
    REQUIRE(bank->RebuildTables(env.allocator, env.objects, run.context.Access(), &ReadImportedBulk,
                                &run.context));
    REQUIRE(bank->Data());
    const audio::WaveTableView table = bank->Data()->Table(0);
    REQUIRE(table.count == 4);
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(table.Sample(index) == samples[index]);
    }
}

// 여러 entry: entry:0·entry:2는 세 entry(가운데는 기본 Linear·원본 없음)다. 역할 규칙 밖(숫자
// 아님·앞 0·256·빈 색인)은 출력을 만들기 전에 InvalidImportOption·InvalidArgument다.
TEST(WaveTableBankImport_EntriesAndRoles) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    const float first[] = {0.25f, 0.5f};
    const float second[] = {-0.5f};
    sound_import_test::Bytes firstFile(env.allocator);
    sound_import_test::Bytes secondFile(env.allocator);
    FloatWav(firstFile, 1, BankTestRate, Span<const float>(first), env.allocator);
    FloatWav(secondFile, 1, BankTestRate, Span<const float>(second), env.allocator);
    const AssetImportSource sources[] = {{"entry:0", "a.wav", firstFile.View()},
                                         {"entry:2", "b.wav", secondFile.View()}};
    BankImportRun run(env, Span<const AssetImportSource>(sources));
    REQUIRE(run.result);
    WaveTableBank* bank = run.context.Imported();
    REQUIRE(bank != nullptr);
    REQUIRE(bank->entries.Size() == 3);
    CHECK(bank->entries[0].curve == WaveTableEntryCurve::File);
    CHECK(bank->entries[1].curve == WaveTableEntryCurve::Linear);
    CHECK(bank->entries[1].file.source.rawBytes == 0);
    CHECK(bank->entries[2].curve == WaveTableEntryCurve::File);
    CHECK(bank->entries[2].file.sourcePath.View() == "b.wav");
    REQUIRE(run.context.bulks.Size() == 2);
    CHECK(SameBankSamples(run.context.bulks[0], Span<const float>(first)));
    CHECK(SameBankSamples(run.context.bulks[1], Span<const float>(second)));

    for (const StringView role : {StringView("entry:x"), StringView("entry:01"),
                                  StringView("entry:256"), StringView("entry:")}) {
        const AssetImportSource bad[] = {{role, "a.wav", firstFile.View()}};
        BankImportRun rejected(env, Span<const AssetImportSource>(bad));
        CHECK(rejected.result.Error() == ErrorCode::InvalidArgument);
        CHECK(rejected.context.failCode == AssetDiagnosticCode::InvalidImportOption);
        CHECK(rejected.context.output.IsNull());
    }
}

// 원본 오류: frame 0은 InvalidSource, NaN 표본은 InvalidSource·CorruptData(디코더가 막는다)다.
// 재임포트가 실패하면 bank는 그대로다(앞 원본·경로·entry 수).
TEST(WaveTableBankImport_SourceErrorsKeepBank) {
    sound_import_test::SoundEnv env;
    REQUIRE(env.ready);
    sound_import_test::Bytes empty(env.allocator);
    FloatWav(empty, 1, BankTestRate, Span<const float>(), env.allocator);
    const AssetImportSource emptySource[] = {{"entry:0", "empty.wav", empty.View()}};
    BankImportRun rejected(env, Span<const AssetImportSource>(emptySource));
    CHECK(!rejected.result);
    CHECK(rejected.context.failCode == AssetDiagnosticCode::InvalidSource);

    const float good[] = {0.5f, -0.5f};
    sound_import_test::Bytes goodFile(env.allocator);
    FloatWav(goodFile, 1, BankTestRate, Span<const float>(good), env.allocator);
    const AssetImportSource goodSource[] = {{"entry:0", "good.wav", goodFile.View()}};
    BankImportRun run(env, Span<const AssetImportSource>(goodSource));
    REQUIRE(run.result);
    WaveTableBank* bank = run.context.Imported();
    REQUIRE(bank != nullptr);
    const BulkDataRef before = bank->entries[0].file.source;

    float bad[] = {0.25f, 0.0f, 0.75f};
    const uint32 quietNan = 0x7FC00000u;
    platform::MemoryCopy(&bad[1], &quietNan, sizeof(quietNan));
    sound_import_test::Bytes badFile(env.allocator);
    FloatWav(badFile, 1, BankTestRate, Span<const float>(bad), env.allocator);
    const AssetImportSource mixed[] = {{"entry:0", "other.wav", goodFile.View()},
                                       {"entry:1", "bad.wav", badFile.View()}};
    BankImportRun failed(env, Span<const AssetImportSource>(mixed), run.context.output);
    CHECK(failed.result.Error() == ErrorCode::CorruptData);
    CHECK(failed.context.failCode == AssetDiagnosticCode::InvalidSource);
    CHECK(failed.context.bulks.Size() == 0);
    CHECK(bank->entries.Size() == 1);
    CHECK(bank->entries[0].file.source.bulkId == before.bulkId);
    CHECK(bank->entries[0].file.sourcePath.View() == "good.wav");
}

} // namespace wave_table_bank_importer_tests_file
