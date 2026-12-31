#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioDecoder.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioOpus/OpusAudioDecoder.h>
#include <AudioTools/CookResampler.h>
#include <AudioTools/SoundClipCook.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 사운드 clip 쿠킹·쿠킹 재생 시험이다(Docs/Design/AudioSystem 3.37.5절): codec 해석 경계, 쿠킹 배치
// (위치 환산·짝수 반올림·길이 0 → 1·끝 경계·같은 rate 그대로), PCM16·ADPCM·Opus 쿠킹 → 로드 →
// LoadCookedPcm(허용오차), 44.1 kHz Opus의 48 kHz 필드·머리 loop, 결정성, 너겟(미적중·적중 같은
// 패키지 byte, 키에 드는 설정·안 드는 설정, 손상 값 Reject 뒤 다시 만듦, verify 불일치), 실패와
// 에디터 객체 불변(쓰기 실패 포함), LoadCookedPcm 오류(없음·손상·머리 불일치·디코더
// 없음·채널·재사용), 처리기 등록.
using namespace rocks;
namespace sound_clip_cook_tests_file {

using audio::AudioCodecId;

namespace {

constexpr uint32 Rate44 = 44100;
constexpr uint32 Rate48 = 48000;
constexpr uint32 Rate96 = 96000;
constexpr double ToneAmplitude = 0.3;
// 왕복 SNR 하한(에너지 비 = 20 dB — ADPCM·Opus 품질 80 순음).
constexpr double MinimumSignalToNoise = 100.0;
// 시작·끝 과도 응답을 빼는 frame 수다.
constexpr uint32 EdgeFrames = 4800;
// 플랫폼 데이터 머리의 형식 판·codec id 칸 위치다(3.30.1절 배치 — magic 4 byte 뒤 u16, 그 뒤 u8).
constexpr usize PlatformDataVersionOffset = 4;
constexpr usize PlatformDataCodecOffset = 6;
constexpr double PerfectSignalToNoise = 1.0e30;
// PCM16 왕복 허용오차(1 LSB)다.
constexpr float Pcm16Lsb = 1.0f / 32768.0f;
constexpr uint32 Int16Bytes = 2;
constexpr float Int16Scale = 32767.0f;

AssetId SoundId(uint64 seed) noexcept {
    return AssetId{Guid{0x534e44434f4f4b00ull, seed}};
}

// 실패하는 쓰기 sink다(쓰기 실패 뒤 되돌리기).
class FailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
};

struct CookOut {
    explicit CookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

struct Loaded {
    RootRef<Object> root;
    ObjectHandle package{};
    ObjectHandle clip{};
};

// 채널마다 다른 주파수의 순음 Int16 원본 byte다(planar LE — SoundClipSource 저장 규칙).
Array<uint8> ToneSource(Allocator& allocator, uint32 channels, uint32 frames,
                        uint32 rate) noexcept {
    Array<uint8> out(allocator);
    CHECK(out.TryResize(static_cast<usize>(channels) * frames * Int16Bytes));
    for (uint32 channel = 0; channel < channels; ++channel) {
        const double frequency = 440.0 + 220.0 * channel;
        for (uint32 frame = 0; frame < frames; ++frame) {
            const double value = ToneAmplitude *
                                 math::Sin(math::TwoPi<double> * frequency * frame / rate) *
                                 Int16Scale;
            const auto sample = static_cast<int16>(value >= 0.0 ? value + 0.5 : value - 0.5);
            const usize at = (static_cast<usize>(channel) * frames + frame) * Int16Bytes;
            out[at] = static_cast<uint8>(static_cast<uint16>(sample) & 0xFFu);
            out[at + 1] = static_cast<uint8>(static_cast<uint16>(sample) >> 8);
        }
    }

    return out;
}

// 쿠킹 패키지 bulk를 읽는다(SoundBulkReader — context = Package).
Result<Span<const uint8>> ReadPackageBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const Package*>(context)->BulkBytes(ref);
}

// 고정 byte를 돌려준다(손상 payload 시험 — context = Array<uint8>).
Result<Span<const uint8>> ReadFixedBytes(void* context, const BulkDataRef&) noexcept {
    return Result<Span<const uint8>>::Success(static_cast<const Array<uint8>*>(context)->View());
}

double SignalToNoise(const float* reference, const float* decoded, uint64 frames) noexcept {
    double signal = 0.0;
    double noise = 0.0;
    for (uint64 frame = EdgeFrames; frame + EdgeFrames < frames; ++frame) {
        const double difference = static_cast<double>(decoded[frame]) - reference[frame];
        signal += static_cast<double>(reference[frame]) * reference[frame];
        noise += difference * difference;
    }

    return noise > 0.0 ? signal / noise : PerfectSignalToNoise;
}

// SoundClip 타입을 등록한 패키지 정책 Registry 둘(에디터·쿠킹 로드)과 에디터 패키지 하나다.
struct CookScene {
    CookScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator), sourceBulk(allocator),
          sourceBytes(allocator), profile(allocator), entry(allocator) {
        ready = RegisterAudioAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x534e434bull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x534e434bull, 2}, options);
        if (made && other) {
            editor = Move(made.Value());
            cooked = Move(other.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr &&
                static_cast<bool>(profile.id.TryAssign("Windows")) &&
                audio::RegisterBuiltInAudioDecoders(decoders).IsOk() &&
                audio::RegisterOpusAudioDecoder(decoders).IsOk();
    }

    ~CookScene() noexcept {
        package.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    ObjectAccessContext EditorAccess() const noexcept {
        return editor->OwnerAccess();
    }

    // 새 에디터 패키지 id에 순음 Int16 원본 clip을 만든다.
    bool Make(uint64 id, uint32 channels, uint32 frames, uint32 rate) noexcept {
        package.Reset();
        asset = SoundId(id);
        auto made = NewPackage(*editor, EditorAccess(), asset, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<SoundClip>(EditorAccess(), TypeIdOf<SoundClip>(),
                                                    package.Handle(), "");
        if (!created) {
            return false;
        }

        clip = created.Value().Handle();
        sourceBytes = ToneSource(allocator, channels, frames, rate);
        auto ref = sourceBulk.AddCopy(sourceBytes.View());
        if (!ref) {
            return false;
        }

        const BulkDataRef bulk = ref.Value();
        return Edit([&](SoundClip& value) noexcept {
            value.channelCount = channels;
            value.sampleRate = rate;
            value.frameCount = frames;
            value.source.format = SoundSourceStorage::Int16;
            value.source.bulk = bulk;
            return true;
        });
    }

    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<SoundClip>(EditorAccess(), clip);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 원본 PCM이다(에디터 재생과 같은 변환).
    SharedPtr<SoundPcm> SourcePcm(uint32 channels, uint32 frames, uint32 rate) noexcept {
        auto made = DecodeSoundClipSource(allocator, SoundSourceStorage::Int16, channels, rate,
                                          frames, sourceBytes.View());
        return made ? Move(made.Value()) : SharedPtr<SoundPcm>{};
    }

    // sidecar가 있으면 Sidecar 배치 bulk를 그 sink에 쓴다(없으면 패키지 안 — 서버 프로필).
    Result<void> Cook(const CookProcessor& processor, CookOut& out, NuggetCache* nuggets = nullptr,
                      bool verify = false, PackageSink* sink = nullptr,
                      PackageSink* sidecar = nullptr) noexcept {
        entry.id = asset;
        CookContext context;
        context.allocator = &allocator;
        context.registry = editor.Get();
        context.access = EditorAccess();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &sourceBulk;
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        context.sink = sink != nullptr ? sink : &out.sink;
        context.sidecar = sidecar;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return processor.Cook(context);
    }

    bool Load(Span<const uint8> bytes, Loaded& out) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes)) {
            return false;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *cooked, types,
                                                         cooked->OwnerAccess(), options);
        if (!made) {
            return false;
        }

        UniquePtr<PackageLoadState> state = Move(made.Value());
        if (!state->Prepare(Move(copy), nullptr)) {
            return false;
        }

        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {state.Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return false;
        }

        out.root = Move(roots[0]);
        out.package = handles[0];
        auto child = cooked->FindChild(cooked->OwnerAccess(), out.package, "");
        out.clip = child ? child.Value() : ObjectHandle{};
        return !out.clip.IsNull();
    }

    SoundClip* LoadedClip(const Loaded& loaded) noexcept {
        auto borrowed = cooked->ResolveForWrite<SoundClip>(cooked->OwnerAccess(), loaded.clip);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    const Package* LoadedPackage(const Loaded& loaded) noexcept {
        auto borrowed = cooked->Resolve<Package>(cooked->OwnerAccess(), loaded.package);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 쿠킹 → 로드 → LoadCookedPcm(실패하면 null).
    SoundClip* CookAndLoad(const SoundClipCookProcessor& processor, CookOut& out,
                           Loaded& loaded) noexcept {
        if (!Cook(processor, out) || !Load(out.sink.Bytes(), loaded)) {
            return nullptr;
        }

        SoundClip* value = LoadedClip(loaded);
        const Package* owner = LoadedPackage(loaded);
        if (value == nullptr || owner == nullptr ||
            !value->LoadCookedPcm(allocator, &ReadPackageBulk, const_cast<Package*>(owner),
                                  decoders)) {
            return nullptr;
        }

        return value;
    }

    // 쿠킹 clip의 플랫폼 데이터 byte다(사본).
    Array<uint8> PlatformBytes(const Loaded& loaded) noexcept {
        Array<uint8> out(allocator);
        SoundClip* value = LoadedClip(loaded);
        const Package* owner = LoadedPackage(loaded);
        if (value != nullptr && owner != nullptr) {
            auto bytes = owner->BulkBytes(value->platformData);
            if (bytes) {
                CHECK(out.TryAppend(bytes.Value()));
            }
        }

        return out;
    }

    // 에디터 객체의 쿠킹 칸이 기본값이고 형식 필드가 원래 값인지다(3.37.3절 7번 — 쿠킹 뒤 불변).
    bool EditorUntouched(uint32 rate, uint32 frames) noexcept {
        return Edit([&](SoundClip& value) noexcept {
            return value.platformData.IsEmpty() && value.sampleRate == rate &&
                   value.frameCount == frames && value.source.format == SoundSourceStorage::Int16;
        });
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> package;
    ObjectHandle clip{};
    AssetId asset{};
    MemoryBulkSource sourceBulk;
    Array<uint8> sourceBytes;
    TargetProfile profile;
    AssetIndexEntry entry;
    audio::AudioDecoderTable decoders;
    bool ready = false;
};

// 시험 캐시(실제 디스크 — 임시 프로젝트의 Intermediate/AssetNuggets)다.
struct NuggetScene {
    NuggetScene(Allocator& sceneAllocator, const char* tag) noexcept
        : allocator(sceneAllocator), project(tag), settings(sceneAllocator) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) && Reopen();
    }

    // 새 캐시 객체로 연다(Memory 계층이 비어 디스크만 본다).
    bool Reopen() noexcept {
        cache.Reset();
        auto made = UniquePtr<NuggetCache>::TryMake(allocator, allocator,
                                                    platform::PhysicalFileSystem(), clock);
        if (!made) {
            return false;
        }

        cache = Move(made.Value());
        return static_cast<bool>(cache->Open(settings, project.Root()));
    }

    // key 항목을 bytes 하나로 바꿔 쓴다(Reject 뒤 Put — 같은 키 다른 값의 적중을 만든다).
    bool Replace(const ContentHash& key, AssetId member, Span<const uint8> bytes) noexcept {
        NuggetCacheGetResult got = cache->GetSccMember(NuggetBucketAudio, key, member);
        if (got.status == NuggetStatus::Hit) {
            auto rejected = cache->Reject(NuggetBucketAudio, key, got.digest);
            if (!rejected) {
                return false;
            }
        }

        Array<NuggetValue> values(allocator);
        NuggetValue value(allocator);
        value.id = NuggetSccValueId(0, 0);
        if (!value.bytes.TryAppend(bytes) || !values.TryPushBack(Move(value))) {
            return false;
        }

        NuggetCachePut put;
        put.bucket = NuggetBucketAudio;
        put.key = key;
        put.values = values.View();
        const AssetId members[1] = {member};
        const NuggetCachePutResult stored = cache->PutScc(Span<const AssetId>(members), put);
        return stored.status == NuggetStatus::Stored && Reopen();
    }

    Allocator& allocator;
    asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    NuggetSystemClock clock;
    UniquePtr<NuggetCache> cache;
    bool ready = false;
};

// 기본 재정의(UE 기본 — resampleForDevice 끔)의 인코딩 rate로 쿠킹 배치를 만든다.
Result<void> DefaultLayout(const SoundClip& clip, AudioCodecId codec,
                           SoundCookedLayout& layout) noexcept {
    const uint32 rate =
        SoundCookEncodingRate(codec, clip.sampleRate, clip.sampleRateQuality, AudioCookOverrides{});
    return ComputeSoundCookedLayout(clip, codec, rate, layout);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 쿠킹 패키지의 bulk 항목 수다(읽기 실패면 최댓값).
usize BulkEntryCount(Allocator& allocator, Span<const uint8> bytes) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(allocator, bytes, read, nullptr);
    return contents ? contents.Value().bulkEntries.Size() : NumericLimits<usize>::Max();
}

} // namespace

// PlatformDefault 해석(3.37.2절): 원본 rate의 정수 비교라 44.1 kHz 44099 frame은 ADPCM, 44100은
// Opus다. 명시 형식은 그대로, 범위 밖 값은 None이다.
TEST(SoundClipCook_ResolveCompression) {
    CHECK(ResolveSoundCompression(SoundCompression::PlatformDefault, Rate44, 44099) ==
          AudioCodecId::Adpcm);
    CHECK(ResolveSoundCompression(SoundCompression::PlatformDefault, Rate44, 44100) ==
          AudioCodecId::Opus);
    CHECK(ResolveSoundCompression(SoundCompression::PlatformDefault, Rate48, 24000) ==
          AudioCodecId::Adpcm);
    CHECK(ResolveSoundCompression(SoundCompression::PlatformDefault, Rate48, 96000) ==
          AudioCodecId::Opus);
    CHECK(ResolveSoundCompression(SoundCompression::Pcm, Rate48, 1) == AudioCodecId::Pcm16);
    CHECK(ResolveSoundCompression(SoundCompression::Adpcm, Rate48, 96000) == AudioCodecId::Adpcm);
    CHECK(ResolveSoundCompression(SoundCompression::Opus, Rate48, 1) == AudioCodecId::Opus);
    CHECK(ResolveSoundCompression(static_cast<SoundCompression>(9), Rate48, 1) ==
          AudioCodecId::None);
}

// loop 맞추기(3.37.3절 4번): 결과는 늘 길이 1 이상((0, 0)도 (0, 1) — clip 전체 판정은 호출자가
// 원본 값으로 한다), begin이 끝이면 frames − 1, frames 0은 그대로.
TEST(SoundClipCook_ClampLoop) {
    uint32 begin = 0;
    uint32 end = 0;
    ClampSoundCookedLoop(begin, end, 10);
    CHECK(begin == 0 && end == 1);
    begin = 0;
    end = 0;
    ClampSoundCookedLoop(begin, end, 0);
    CHECK(begin == 0 && end == 0);
    begin = 4;
    end = 4;
    ClampSoundCookedLoop(begin, end, 10);
    CHECK(begin == 4 && end == 5);
    begin = 10;
    end = 10;
    ClampSoundCookedLoop(begin, end, 10);
    CHECK(begin == 9 && end == 10);
    begin = 2;
    end = 12;
    ClampSoundCookedLoop(begin, end, 10);
    CHECK(begin == 2 && end == 10);
}

// 쿠킹 배치(3.37.3절 4번): Opus 96 kHz → 48 kHz의 frame·위치 환산(동률 짝수, 길이 0 → 1, 끝 경계),
// 44.1 kHz → 48 kHz는 CookResampled* 그대로, 48 kHz Opus·44.1 kHz PCM16은 그대로. 잘못된 loop·cue는
// InvalidArgument다.
TEST(SoundClipCook_LayoutConvertsPositions) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(1, 1, 9, Rate96));
    SoundCookedLayout layout(scene.allocator);
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 3;
        clip.fileLoopEnd = 4;
        clip.loopOverride.enabled = true;
        clip.loopOverride.begin = 8;
        clip.loopOverride.end = 9;
        SoundCuePoint cue(scene.allocator);
        cue.frame = 5;
        CHECK(clip.cues.TryPushBack(Move(cue)));
        return DefaultLayout(clip, AudioCodecId::Opus, layout).IsOk();
    }));
    // 9 × 0.5 = 4.5 → 4(짝수). 파일 loop [1.5, 2) → [2, 2) → [2, 3). override [4, 4.5→4) → begin은
    // frames − 1 = 3, end 4. cue 2.5 → 2.
    CHECK(layout.codec == AudioCodecId::Opus && layout.sampleRate == Rate48 && layout.resampled);
    CHECK(layout.frames == 4);
    CHECK(layout.fileLoopBegin == 2 && layout.fileLoopEnd == 3);
    CHECK(layout.overrideBegin == 3 && layout.overrideEnd == 4);
    CHECK(layout.playLoopBegin == 3 && layout.playLoopEnd == 4);
    REQUIRE(layout.cueFrames.Size() == 1);
    CHECK(layout.cueFrames[0] == 2);

    // 환산 뒤 (0, 0)이 되는 짧은 loop는 clip 전체가 아니라 길이 1이다([0, 1) 96 kHz → [0, 0.5→0)).
    // 원본이 (0, 0)인 활성 override는 clip 전체 그대로다.
    REQUIRE(scene.Make(5, 1, 9, Rate96));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.loopOverride.enabled = true;
        clip.loopOverride.begin = 0;
        clip.loopOverride.end = 1;
        return DefaultLayout(clip, AudioCodecId::Opus, layout).IsOk();
    }));
    CHECK(layout.overrideBegin == 0 && layout.overrideEnd == 1);
    CHECK(layout.playLoopBegin == 0 && layout.playLoopEnd == 1);
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.loopOverride.end = 0;
        return DefaultLayout(clip, AudioCodecId::Opus, layout).IsOk();
    }));
    CHECK(layout.overrideBegin == 0 && layout.overrideEnd == 0);
    CHECK(layout.playLoopBegin == 0 && layout.playLoopEnd == 0);

    // 44.1 kHz → 48 kHz는 CookResampled*와 같다. loop가 없으면 재생 loop는 (0, 0)이다.
    REQUIRE(scene.Make(2, 2, Rate44, Rate44));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        SoundCuePoint cue(scene.allocator);
        cue.frame = 12345;
        CHECK(clip.cues.TryPushBack(Move(cue)));
        return DefaultLayout(clip, AudioCodecId::Opus, layout).IsOk();
    }));
    auto frames = audio::CookResampledFrames(Rate44, Rate44, Rate48);
    auto cue = audio::CookResampledPosition(12345, Rate44, Rate48);
    REQUIRE(frames && cue);
    CHECK(layout.frames == frames.Value() && layout.cueFrames[0] == cue.Value());
    CHECK(layout.playLoopBegin == 0 && layout.playLoopEnd == 0);

    // 같은 rate(48 kHz Opus, 44.1 kHz PCM16)는 그대로다.
    REQUIRE(scene.Make(3, 1, 1000, Rate48));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 10;
        clip.fileLoopEnd = 900;
        return DefaultLayout(clip, AudioCodecId::Opus, layout).IsOk();
    }));
    CHECK(!layout.resampled && layout.frames == 1000 && layout.fileLoopBegin == 10 &&
          layout.fileLoopEnd == 900 && layout.playLoopEnd == 900);
    REQUIRE(scene.Make(4, 1, 1000, Rate44));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        return DefaultLayout(clip, AudioCodecId::Pcm16, layout).IsOk();
    }));
    CHECK(!layout.resampled && layout.sampleRate == Rate44 && layout.frames == 1000);

    // 잘못된 override·파일 loop·cue, codec None.
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.loopOverride.enabled = true;
        clip.loopOverride.begin = 5;
        clip.loopOverride.end = 5;
        CHECK(DefaultLayout(clip, AudioCodecId::Pcm16, layout).Error() ==
              ErrorCode::InvalidArgument);
        clip.loopOverride.end = 1001;
        CHECK(DefaultLayout(clip, AudioCodecId::Pcm16, layout).Error() ==
              ErrorCode::InvalidArgument);
        clip.loopOverride.begin = 0;
        clip.loopOverride.end = 0;
        CHECK(DefaultLayout(clip, AudioCodecId::Pcm16, layout).IsOk());
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 7;
        clip.fileLoopEnd = 3;
        CHECK(DefaultLayout(clip, AudioCodecId::Pcm16, layout).Error() ==
              ErrorCode::InvalidArgument);
        clip.hasFileLoop = false;
        SoundCuePoint late(scene.allocator);
        late.frame = 1001;
        CHECK(clip.cues.TryPushBack(Move(late)));
        CHECK(DefaultLayout(clip, AudioCodecId::Pcm16, layout).Error() ==
              ErrorCode::InvalidArgument);
        clip.cues.Clear();
        CHECK(DefaultLayout(clip, AudioCodecId::None, layout).Error() ==
              ErrorCode::InvalidArgument);
        return true;
    }));
}

// PCM16 쿠킹(3.37.5절 AU5b·AU5c): 쿠킹 패키지에 source가 없고 platformData가 있으며 bulk는 하나다.
// LoadCookedPcm 결과는 원본과 1 LSB 안이고 같은 ref는 다시 올리지 않는다. 에디터 객체는 원래
// 값이다.
TEST(SoundClipCook_Pcm16RoundTrip) {
    CookScene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Frames = 3000;
    REQUIRE(scene.Make(10, 2, Frames, Rate44));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        return true;
    }));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    SoundClip* cooked = scene.CookAndLoad(processor, out, loaded);
    REQUIRE(cooked != nullptr);
    CHECK(processor.Builds() == 1);
    CHECK(BulkEntryCount(scene.allocator, out.sink.Bytes()) == 1);
    CHECK(cooked->source.format == SoundSourceStorage::None && cooked->source.bulk.IsEmpty());
    CHECK(!cooked->platformData.IsEmpty());
    CHECK(cooked->sampleRate == Rate44 && cooked->frameCount == Frames &&
          cooked->channelCount == 2);
    const SharedPtr<SoundPcm> source = scene.SourcePcm(2, Frames, Rate44);
    REQUIRE(source && cooked->Pcm());
    for (uint32 channel = 0; channel < 2; ++channel) {
        const Span<const float> expected = source->Channel(channel);
        const Span<const float> actual = cooked->Pcm()->Channel(channel);
        float worst = 0.0f;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            worst = math::Max(worst, math::Abs(expected[frame] - actual[frame]));
        }

        CHECK(worst <= Pcm16Lsb);
    }

    const uint64 revision = cooked->PcmRevision();
    const Package* owner = scene.LoadedPackage(loaded);
    REQUIRE(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, const_cast<Package*>(owner),
                                  scene.decoders));
    CHECK(cooked->PcmRevision() == revision);
    CHECK(scene.EditorUntouched(Rate44, Frames));
    CHECK(out.warnings.IsEmpty());
}

// ADPCM(0.5 s PlatformDefault)·Opus(48 kHz 2 s PlatformDefault) 쿠킹 재생은 원본과 SNR 20 dB
// 이상이다(3.24·3.32절 값).
TEST(SoundClipCook_AdpcmAndOpusDecodeWithinTolerance) {
    CookScene scene;
    REQUIRE(scene.ready);
    struct Case {
        uint32 channels;
        uint32 frames;
        uint32 rate;
        AudioCodecId codec;
    };
    const Case cases[] = {{2, Rate48 / 2, Rate48, AudioCodecId::Adpcm},
                          {1, Rate48 * 2, Rate48, AudioCodecId::Opus},
                          {2, Rate48 * 2, Rate48, AudioCodecId::Opus}};
    uint64 id = 20;
    for (const Case& item : cases) {
        REQUIRE(scene.Make(id++, item.channels, item.frames, item.rate));
        SoundClipCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        SoundClip* cooked = scene.CookAndLoad(processor, out, loaded);
        REQUIRE(cooked != nullptr);
        const Array<uint8> bytes = scene.PlatformBytes(loaded);
        auto view = audio::AudioPlatformDataView::Parse(bytes.View());
        REQUIRE(view);
        CHECK(view.Value().Header().codec == item.codec);
        const SharedPtr<SoundPcm> source = scene.SourcePcm(item.channels, item.frames, item.rate);
        REQUIRE(source && cooked->Pcm());
        for (uint32 channel = 0; channel < item.channels; ++channel) {
            CHECK(SignalToNoise(source->Channel(channel).Data(),
                                cooked->Pcm()->Channel(channel).Data(),
                                item.frames) >= MinimumSignalToNoise);
        }
    }
}

// 다채널 쿠킹(3.50.7절 AU9a2): 6채널 2 s PlatformDefault는 Opus(multistream)·sidecar로 쿠킹하고
// 경고하지 않는다(AU9a1 임시 대체 해제). 런타임은 스트림으로 읽고 6채널 PCM이 원본과 SNR 20 dB
// 이상이다. PCM16 6채널도 1 LSB 안에서 왕복한다.
TEST(SoundClipCook_Multichannel) {
    CookScene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Channels = 6;
    constexpr uint32 Frames = Rate48 * 2;
    REQUIRE(scene.Make(80, Channels, Frames, Rate48));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    SoundClip* cooked = scene.CookAndLoad(processor, out, loaded);
    REQUIRE(cooked != nullptr);
    const Array<uint8> bytes = scene.PlatformBytes(loaded);
    auto view = audio::AudioPlatformDataView::Parse(bytes.View());
    REQUIRE(view);
    CHECK(view.Value().Header().codec == AudioCodecId::Opus);
    CHECK(cooked->channelCount == Channels && !cooked->UsesWholeDecode());
    CHECK(out.warnings.IsEmpty());
    const SharedPtr<SoundPcm> source = scene.SourcePcm(Channels, Frames, Rate48);
    REQUIRE(source && cooked->Pcm());
    REQUIRE(cooked->Pcm()->ChannelCount() == Channels);
    // Opus surround 인코더는 LFE 칸(5.1의 칸 3)을 저역만 남긴다(RFC 7845 family 1 — UE와 같다).
    // 시험 순음이 그 칸에 1100 Hz라 LFE 칸은 SNR을 보지 않는다. 칸 순서가 틀려 LFE가 다른 칸과
    // 뒤바뀌면 그 칸이 LFE 저역 처리를 받아 SNR이 깨지므로 위치는 나머지 칸이 지킨다.
    constexpr uint32 LfeChannel = 3;
    for (uint32 channel = 0; channel < Channels; ++channel) {
        if (channel == LfeChannel) {
            continue;
        }

        CHECK(SignalToNoise(source->Channel(channel).Data(), cooked->Pcm()->Channel(channel).Data(),
                            Frames) >= MinimumSignalToNoise);
    }

    constexpr uint32 PcmFrames = 3000;
    REQUIRE(scene.Make(81, Channels, PcmFrames, Rate48));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        return true;
    }));
    CookOut pcmOut(scene.allocator);
    Loaded pcmLoaded;
    SoundClip* pcm = scene.CookAndLoad(processor, pcmOut, pcmLoaded);
    REQUIRE(pcm != nullptr && pcm->Pcm());
    const SharedPtr<SoundPcm> pcmSource = scene.SourcePcm(Channels, PcmFrames, Rate48);
    REQUIRE(pcmSource);
    float worst = 0.0f;
    for (uint32 channel = 0; channel < Channels; ++channel) {
        const Span<const float> expected = pcmSource->Channel(channel);
        const Span<const float> actual = pcm->Pcm()->Channel(channel);
        for (uint32 frame = 0; frame < PcmFrames; ++frame) {
            worst = math::Max(worst, math::Abs(expected[frame] - actual[frame]));
        }
    }

    CHECK(worst <= Pcm16Lsb);
}

// 44.1 kHz Opus(3.37.3절 4·7번): 쿠킹 필드는 48 kHz 위치(파일 loop·override·cue)이고 머리 loop는
// 재생 loop 환산과 같다. 디코드 결과는 같은 쿠킹 리샘플러로 바꾼 원본과 SNR 20 dB 이상이다. 같은
// 입력의 두 번 쿠킹은 같은 패키지 byte다. 에디터 객체(44.1 kHz 위치·cue 이름)는 그대로다.
TEST(SoundClipCook_OpusResamplesAndConvertsPositions) {
    CookScene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Frames = Rate44 * 3 / 2;
    REQUIRE(scene.Make(30, 1, Frames, Rate44));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.looping = true;
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 1000;
        clip.fileLoopEnd = 40000;
        clip.loopOverride.enabled = true;
        clip.loopOverride.begin = 2205;
        clip.loopOverride.end = 33075;
        SoundCuePoint cue(scene.allocator);
        cue.id = 7;
        cue.frame = 22050;
        CHECK(cue.name.TryAssign("hit"));
        CHECK(clip.cues.TryPushBack(Move(cue)));
        return true;
    }));
    SoundCookedLayout layout(scene.allocator);
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        return DefaultLayout(clip, AudioCodecId::Opus, layout).IsOk();
    }));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    SoundClip* cooked = scene.CookAndLoad(processor, out, loaded);
    REQUIRE(cooked != nullptr);
    CHECK(cooked->sampleRate == Rate48 && cooked->frameCount == layout.frames);
    CHECK(cooked->fileLoopBegin == layout.fileLoopBegin &&
          cooked->fileLoopEnd == layout.fileLoopEnd);
    CHECK(cooked->loopOverride.enabled && cooked->loopOverride.begin == layout.overrideBegin &&
          cooked->loopOverride.end == layout.overrideEnd);
    REQUIRE(cooked->cues.Size() == 1);
    CHECK(cooked->cues[0].id == 7 && cooked->cues[0].frame == layout.cueFrames[0] &&
          cooked->cues[0].name.View() == StringView("hit"));
    CHECK(cooked->looping);
    const Array<uint8> bytes = scene.PlatformBytes(loaded);
    auto view = audio::AudioPlatformDataView::Parse(bytes.View());
    REQUIRE(view);
    CHECK(view.Value().Header().loopStart == layout.overrideBegin &&
          view.Value().Header().loopEnd == layout.overrideEnd);

    const SharedPtr<SoundPcm> source = scene.SourcePcm(1, Frames, Rate44);
    REQUIRE(source && cooked->Pcm());
    audio::PlanarConstView input;
    input.channelCount = 1;
    input.frameCount = Frames;
    input.channels[0] = source->Channel(0).Data();
    audio::DecodedAudioPcm reference(scene.allocator);
    REQUIRE(audio::ResampleForCooking(input, Rate44, Rate48, scene.allocator, reference));
    REQUIRE(reference.FrameCount() == layout.frames);
    CHECK(SignalToNoise(reference.Channel(0), cooked->Pcm()->Channel(0).Data(), layout.frames) >=
          MinimumSignalToNoise);

    // 재생 스냅숏: PCM 차원이 필드와 맞고(머리 대조의 목적) loop는 쿠킹 위치다.
    auto playable =
        cooked->MakePlayable(scene.allocator, *scene.cooked, scene.cooked->OwnerAccess());
    REQUIRE(playable);
    const SoundPlayable* snapshot = playable.Value().Get();
    REQUIRE(snapshot != nullptr && snapshot->pcm);
    CHECK(snapshot->pcm->FrameCount() == layout.frames && snapshot->pcm->SampleRate() == Rate48);
    CHECK(snapshot->looping && snapshot->loopBegin == layout.overrideBegin &&
          snapshot->loopEnd == layout.overrideEnd);

    // 결정성: 다시 쿠킹하면 같은 byte다.
    CookOut again(scene.allocator);
    REQUIRE(scene.Cook(processor, again));
    CHECK(SameBytes(out.sink.Bytes(), again.sink.Bytes()));
    CHECK(processor.Builds() == 2);
    CHECK(scene.Edit([](SoundClip& clip) noexcept {
        return clip.platformData.IsEmpty() && clip.sampleRate == Rate44 &&
               clip.frameCount == Frames && clip.fileLoopBegin == 1000 &&
               clip.loopOverride.begin == 2205 && clip.cues.Size() == 1 &&
               clip.cues[0].frame == 22050 && clip.cues[0].name.View() == StringView("hit");
    }));
}

// 너겟(3.37.5절 AU5b): 미적중은 Put, 다시 연 캐시의 적중은 인코드 없이 같은 쿠킹 패키지 byte다.
// Opus 품질·codec·loop는 새 키, 키에 넣지 않는 설정(volume·cue 이름·cue 위치·비활성 override 값)은
// 적중하되 쿠킹 패키지에 바뀐 값이 들어간다. looping이 짧은 loop를 통째 디코드로 바꾸면 sidecar
// 가능 여부가 바뀌어 첫 청크 frame(3.46.10절)이 키에 든다. PCM16은 품질만 바꾸면 적중이다.
TEST(SoundClipCook_NuggetsHitAndKeyInputs) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "sound-cook-nuggets");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(40, 1, Rate44 + 500, Rate44));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 100;
        clip.fileLoopEnd = 30000;
        SoundCuePoint cue(scene.allocator);
        cue.frame = 100;
        CHECK(cue.name.TryAssign("a"));
        return clip.cues.TryPushBack(Move(cue)).IsOk();
    }));
    SoundClipCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.Builds() == 1 && nuggets.cache->Stats().stored == 1);
    const ContentHash firstKey = processor.LastNuggetKey();

    REQUIRE(nuggets.Reopen());
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.Builds() == 1);
    CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));

    // 키에 넣지 않는 설정(volume·cue 이름·cue 위치·비활성 override 값): 적중이고 쿠킹 패키지에는
    // 바뀐 값(위치는 48 kHz 환산)이 있다.
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.volume = 0.5f;
        clip.cues[0].frame = 200;
        clip.loopOverride.begin = 50;
        clip.loopOverride.end = 60;
        return static_cast<bool>(clip.cues[0].name.TryAssign("b"));
    }));
    CookOut third(scene.allocator);
    REQUIRE(scene.Cook(processor, third, nuggets.cache.Get()));
    CHECK(processor.Builds() == 1 && processor.LastNuggetKey() == firstKey);
    Loaded loaded;
    REQUIRE(scene.Load(third.sink.Bytes(), loaded));
    SoundClip* cooked = scene.LoadedClip(loaded);
    REQUIRE(cooked != nullptr);
    CHECK(!cooked->looping && cooked->volume == 0.5f &&
          cooked->cues[0].name.View() == StringView("b"));
    auto cueAt = audio::CookResampledPosition(200, Rate44, Rate48);
    auto overrideAt = audio::CookResampledPosition(50, Rate44, Rate48);
    auto loopAt = audio::CookResampledPosition(30000, Rate44, Rate48);
    REQUIRE(cueAt && overrideAt && loopAt);
    CHECK(cooked->cues[0].frame == cueAt.Value() &&
          cooked->loopOverride.begin == overrideAt.Value() && !cooked->loopOverride.enabled);
    CHECK(cooked->hasFileLoop && cooked->fileLoopEnd == loopAt.Value());

    // looping: 파일 loop(1 s 미만)가 통째 디코드가 되어 sidecar 가능 여부가 바뀐다 — 새 키다.
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.looping = true;
        return true;
    }));
    CookOut looped(scene.allocator);
    REQUIRE(scene.Cook(processor, looped, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2 && !(processor.LastNuggetKey() == firstKey));

    // 키에 드는 설정: Opus 품질, codec, loop.
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = 40;
        return true;
    }));
    CookOut fourth(scene.allocator);
    REQUIRE(scene.Cook(processor, fourth, nuggets.cache.Get()));
    CHECK(processor.Builds() == 3);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.loopOverride.enabled = true;
        clip.loopOverride.begin = 10;
        clip.loopOverride.end = 2000;
        return true;
    }));
    CookOut fifth(scene.allocator);
    REQUIRE(scene.Cook(processor, fifth, nuggets.cache.Get()));
    CHECK(processor.Builds() == 4);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        return true;
    }));
    CookOut sixth(scene.allocator);
    REQUIRE(scene.Cook(processor, sixth, nuggets.cache.Get()));
    CHECK(processor.Builds() == 5);
    const ContentHash pcmKey = processor.LastNuggetKey();

    // PCM16은 품질만 바꾸면 같은 키다.
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = 90;
        return true;
    }));
    CookOut seventh(scene.allocator);
    REQUIRE(scene.Cook(processor, seventh, nuggets.cache.Get()));
    CHECK(processor.Builds() == 5 && processor.LastNuggetKey() == pcmKey);
    // 패키지 byte는 compressionQuality 필드 값만큼 다르고, 플랫폼 데이터 byte는 같다.
    Loaded sixthLoaded;
    Loaded seventhLoaded;
    REQUIRE(scene.Load(sixth.sink.Bytes(), sixthLoaded));
    REQUIRE(scene.Load(seventh.sink.Bytes(), seventhLoaded));
    const Array<uint8> sixthData = scene.PlatformBytes(sixthLoaded);
    const Array<uint8> seventhData = scene.PlatformBytes(seventhLoaded);
    CHECK(!sixthData.IsEmpty() && SameBytes(sixthData.View(), seventhData.View()));
    const SoundClip* seventhClip = scene.LoadedClip(seventhLoaded);
    CHECK(seventhClip != nullptr && seventhClip->compressionQuality == 90);
}

// 적중 수용 검사(3.37.3절 6번): 손상 값·머리가 layout과 다른 값은 Reject 뒤 다시 만들어 Put한다.
// verifyNuggets는 같은 layout의 다른 byte를 NuggetMismatch로 거부한다.
TEST(SoundClipCook_NuggetRejectAndVerify) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "sound-cook-reject");
    REQUIRE(nuggets.ready);
    REQUIRE(scene.Make(50, 1, Rate48 * 2, Rate48));
    SoundClipCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    const ContentHash key = processor.LastNuggetKey();

    // 손상 값(형식이 아니다).
    const uint8 junk[] = {1, 2, 3, 4};
    REQUIRE(nuggets.Replace(key, scene.asset, Span<const uint8>(junk, sizeof(junk))));
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);
    CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
    REQUIRE(nuggets.Reopen());
    CookOut third(scene.allocator);
    REQUIRE(scene.Cook(processor, third, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2);

    // 머리가 layout과 다른 값(같은 clip의 PCM16 결과).
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        return true;
    }));
    CookOut pcm(scene.allocator);
    REQUIRE(scene.Cook(processor, pcm));
    Loaded pcmLoaded;
    REQUIRE(scene.Load(pcm.sink.Bytes(), pcmLoaded));
    const Array<uint8> pcmBytes = scene.PlatformBytes(pcmLoaded);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::PlatformDefault;
        return true;
    }));
    REQUIRE(nuggets.Replace(key, scene.asset, pcmBytes.View()));
    const uint64 builds = processor.Builds();
    CookOut fourth(scene.allocator);
    REQUIRE(scene.Cook(processor, fourth, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds + 1);
    CHECK(SameBytes(first.sink.Bytes(), fourth.sink.Bytes()));
    // 다시 만든 값이 Put됐다(다시 연 캐시가 인코드 없이 적중한다).
    REQUIRE(nuggets.Reopen());
    CookOut fifth(scene.allocator);
    REQUIRE(scene.Cook(processor, fifth, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds + 1);

    // verify 성공: 적중 + 다시 만든 byte가 같음 → 성공, 인코드 한 번, Put 없음.
    const uint64 stored = nuggets.cache->Stats().stored;
    CookOut checked(scene.allocator);
    REQUIRE(scene.Cook(processor, checked, nuggets.cache.Get(), true));
    CHECK(processor.Builds() == builds + 2);
    CHECK(nuggets.cache->Stats().stored == stored);
    CHECK(SameBytes(first.sink.Bytes(), checked.sink.Bytes()));

    // 같은 layout의 다른 byte(품질 40 결과)는 적중으로 받지만 verify가 거부한다.
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = 40;
        return true;
    }));
    CookOut low(scene.allocator);
    REQUIRE(scene.Cook(processor, low));
    Loaded lowLoaded;
    REQUIRE(scene.Load(low.sink.Bytes(), lowLoaded));
    const Array<uint8> lowBytes = scene.PlatformBytes(lowLoaded);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = audio::DefaultAudioCompressionQuality;
        return true;
    }));
    REQUIRE(nuggets.Replace(key, scene.asset, lowBytes.View()));
    CookOut verified(scene.allocator);
    CHECK(scene.Cook(processor, verified, nuggets.cache.Get(), true).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(verified.failure.code == AssetDiagnosticCode::NuggetMismatch);
    CHECK(scene.EditorUntouched(Rate48, Rate48 * 2));
}

// 실패(3.37.3절): 원본 없음·채널 셋·품질·compression 범위 밖·잘못된 loop·손상 원본·쓰기 실패, 모두
// 에디터 객체는 원래 값이다.
TEST(SoundClipCook_FailuresLeaveEditorObject) {
    CookScene scene;
    REQUIRE(scene.ready);
    SoundClipCookProcessor processor;
    const auto expect = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        CookOut out(scene.allocator);
        CHECK(scene.Cook(processor, out).Error() == error);
        CHECK(out.failure.code == code);
        CHECK(out.failure.asset == scene.asset);
    };

    REQUIRE(scene.Make(60, 1, 1000, Rate48));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.source.format = SoundSourceStorage::None;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSource, ErrorCode::NotReady);
    REQUIRE(scene.Make(65, 1, 1000, Rate48));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.source.bulk = BulkDataRef{};
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSource, ErrorCode::NotReady);

    // 원본 사실 오류: rate 범위 밖은 UnsupportedSourceFormat, 채널 0·frame 0은 InvalidSource.
    REQUIRE(scene.Make(66, 1, 1000, Rate48));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.sampleRate = audio::MinPlatformSampleRate - 1;
        return true;
    }));
    expect(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.sampleRate = audio::MaxPlatformSampleRate + 1;
        return true;
    }));
    expect(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.sampleRate = Rate48;
        clip.channelCount = 0;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.channelCount = 1;
        clip.frameCount = 0;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);

    REQUIRE(scene.Make(61, 3, 1000, Rate48));
    expect(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported);

    REQUIRE(scene.Make(62, 1, 1000, Rate48));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = 0;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = audio::MaxAudioCompressionQuality + 1;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = audio::DefaultAudioCompressionQuality;
        clip.compression = static_cast<SoundCompression>(9);
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        clip.loopOverride.enabled = true;
        clip.loopOverride.begin = 900;
        clip.loopOverride.end = 100;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);

    // 손상 원본(byte 수가 형식·채널·frame과 다르다).
    REQUIRE(scene.Make(63, 1, 1000, Rate48));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.frameCount = 1001;
        return true;
    }));
    expect(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);

    // 쓰기 실패 뒤에도 에디터 객체(cue 포함)는 원래 값이다.
    REQUIRE(scene.Make(64, 1, Rate44 * 2, Rate44));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        SoundCuePoint cue(scene.allocator);
        cue.frame = 4410;
        CHECK(cue.name.TryAssign("mark"));
        return clip.cues.TryPushBack(Move(cue)).IsOk();
    }));
    FailingSink failing;
    CookOut out(scene.allocator);
    CHECK(scene.Cook(processor, out, nullptr, false, &failing).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(scene.EditorUntouched(Rate44, Rate44 * 2));
    CHECK(scene.Edit([](SoundClip& clip) noexcept {
        return clip.cues.Size() == 1 && clip.cues[0].frame == 4410 &&
               clip.cues[0].name.View() == StringView("mark");
    }));
}

// LoadCookedPcm 오류(3.37.4·3.38절): platformData 없음 NotReady, 손상 payload·형식 위반·잘림·머리와
// 필드 불일치 CorruptData, 디코더 없음 NotFound, 채널 셋·다른 형식 판·표 밖 codec id Unsupported.
// 실패는 앞 PCM을 그대로 둔다.
TEST(SoundClipCook_LoadCookedPcmErrors) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(70, 1, Rate48 * 2, Rate48));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(scene.Cook(processor, out) && scene.Load(out.sink.Bytes(), loaded));
    SoundClip* cooked = scene.LoadedClip(loaded);
    REQUIRE(cooked != nullptr);
    Package* owner = const_cast<Package*>(scene.LoadedPackage(loaded));

    // 디코더 없음(Opus 없는 표).
    audio::AudioDecoderTable builtIn;
    REQUIRE(audio::RegisterBuiltInAudioDecoders(builtIn));
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, builtIn).Error() ==
          ErrorCode::NotFound);
    CHECK(!cooked->Pcm());

    // 손상 payload(마지막 byte 하나 — 청크 SHA가 다르다).
    Array<uint8> damaged = scene.PlatformBytes(loaded);
    REQUIRE(!damaged.IsEmpty());
    damaged[damaged.Size() - 1] ^= 0x5Au;
    CHECK(
        cooked->LoadCookedPcm(scene.allocator, &ReadFixedBytes, &damaged, scene.decoders).Error() ==
        ErrorCode::CorruptData);
    // 형식 위반(앞 byte).
    Array<uint8> broken = scene.PlatformBytes(loaded);
    broken[0] ^= 0xFFu;
    CHECK(
        cooked->LoadCookedPcm(scene.allocator, &ReadFixedBytes, &broken, scene.decoders).Error() ==
        ErrorCode::CorruptData);
    // 잘린 데이터(payload 마지막 byte가 없다 — Parse는 받지만 전체가 아니다, 3.38절).
    Array<uint8> truncated = scene.PlatformBytes(loaded);
    REQUIRE(truncated.TryResize(truncated.Size() - 1));
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadFixedBytes, &truncated, scene.decoders)
              .Error() == ErrorCode::CorruptData);
    // 다른 형식 판(새 쿠커의 데이터)은 손상이 아니라 Unsupported다(하부 값을 그대로 넘긴다).
    Array<uint8> newer = scene.PlatformBytes(loaded);
    newer[PlatformDataVersionOffset] = static_cast<uint8>(newer[PlatformDataVersionOffset] + 1);
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadFixedBytes, &newer, scene.decoders).Error() ==
          ErrorCode::Unsupported);
    Array<uint8> unknownCodec = scene.PlatformBytes(loaded);
    unknownCodec[PlatformDataCodecOffset] = static_cast<uint8>(audio::MaxAudioCodecs);
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadFixedBytes, &unknownCodec, scene.decoders)
              .Error() == ErrorCode::Unsupported);
    CHECK(!cooked->Pcm());

    // 정상 로드 뒤 머리와 필드가 다르면 CorruptData이고 앞 PCM을 둔다.
    REQUIRE(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, scene.decoders));
    const uint64 revision = cooked->PcmRevision();
    cooked->sampleRate = Rate44;
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, scene.decoders).Error() ==
          ErrorCode::CorruptData);
    CHECK(cooked->PcmRevision() == revision && cooked->Pcm());
    cooked->sampleRate = Rate48;
    cooked->channelCount = 3;
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, scene.decoders).Error() ==
          ErrorCode::Unsupported);
    cooked->channelCount = 1;
    const BulkDataRef ref = cooked->platformData;
    cooked->platformData = BulkDataRef{};
    CHECK(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, scene.decoders).Error() ==
          ErrorCode::NotReady);
    CHECK(cooked->LoadCookedPcm(scene.allocator, nullptr, owner, scene.decoders).Error() ==
          ErrorCode::NotReady);
    cooked->platformData = ref;
    REQUIRE(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, scene.decoders));
    CHECK(cooked->PcmRevision() == revision);
}

// 디코드 방식 결정(3.40.3절 표): UE 5.8처럼 로딩 동작과 길이에 상관없이 상주 압축 실시간 디코드다
// (ForceInline = non-streaming DTYPE_RealTime). loop 길이가 1 s 미만이면 통째다(Rocks 비용 규칙 — 1
// s 정확히는 실시간, loop 꺼짐은 길이를 보지 않는다). 한쪽으로 바꾸면 다른 쪽 원본을 놓는다. 실효
// 동작은 Inherited면 옵션 값을 RetainOnLoad–LoadOnDemand로 clamp한다(UE
// GetDefaultLoadingBehaviorCVar).
TEST(SoundClipCook_LoadCookedChoosesDecodeMode) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(71, 1, Rate48 * 2, Rate48));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(scene.Cook(processor, out) && scene.Load(out.sink.Bytes(), loaded));
    SoundClip* cooked = scene.LoadedClip(loaded);
    REQUIRE(cooked != nullptr);
    Package* owner = const_cast<Package*>(scene.LoadedPackage(loaded));
    REQUIRE(cooked->loadingBehavior == SoundLoadingBehavior::Inherited);
    const SoundCookedLoadOptions defaults;
    CHECK(defaults.defaultLoading == SoundLoadingBehavior::LoadOnDemand);
    const auto load = [&](SoundLoadingBehavior behavior, bool& inlinePcm) noexcept {
        cooked->loadingBehavior = behavior;
        const bool loadedOk =
            cooked->LoadCooked(scene.allocator, &ReadPackageBulk, owner, scene.decoders, defaults)
                .IsOk();
        CHECK(loadedOk);
        // 정확히 한쪽만 있다.
        CHECK(static_cast<bool>(cooked->Pcm()) != static_cast<bool>(cooked->Stream()));
        inlinePcm = static_cast<bool>(cooked->Pcm());
        return loadedOk;
    };

    bool inlinePcm = false;
    for (SoundLoadingBehavior behavior :
         {SoundLoadingBehavior::Inherited, SoundLoadingBehavior::RetainOnLoad,
          SoundLoadingBehavior::PrimeOnLoad, SoundLoadingBehavior::LoadOnDemand,
          SoundLoadingBehavior::ForceInline}) {
        REQUIRE(load(behavior, inlinePcm));
        CHECK(!inlinePcm);
        CHECK(cooked->Stream()->FrameCount() == cooked->frameCount);
    }

    // 짧은 loop(1 s 미만 구간)는 동작과 상관없이 통째, 1 s 구간·loop 꺼짐·전체 loop(2 s)는
    // 실시간이다.
    cooked->looping = true;
    cooked->loopOverride.enabled = true;
    cooked->loopOverride.begin = Rate48 / 2;
    cooked->loopOverride.end = Rate48 / 2 + Rate48 - 1;
    for (SoundLoadingBehavior behavior :
         {SoundLoadingBehavior::LoadOnDemand, SoundLoadingBehavior::ForceInline}) {
        REQUIRE(load(behavior, inlinePcm));
        CHECK(inlinePcm);
    }

    cooked->loopOverride.end = Rate48 / 2 + Rate48;
    REQUIRE(load(SoundLoadingBehavior::LoadOnDemand, inlinePcm));
    CHECK(!inlinePcm);
    cooked->loopOverride.end = Rate48 / 2 + Rate48 - 1;
    cooked->looping = false;
    REQUIRE(load(SoundLoadingBehavior::LoadOnDemand, inlinePcm));
    CHECK(!inlinePcm);
    cooked->looping = true;
    cooked->loopOverride.enabled = false;
    REQUIRE(load(SoundLoadingBehavior::LoadOnDemand, inlinePcm));
    CHECK(!inlinePcm);

    // 실효 동작: clip 값이 먼저, Inherited면 옵션 값을 clamp한다.
    SoundCookedLoadOptions options;
    cooked->loadingBehavior = SoundLoadingBehavior::ForceInline;
    CHECK(cooked->EffectiveLoadingBehavior(options) == SoundLoadingBehavior::ForceInline);
    cooked->loadingBehavior = SoundLoadingBehavior::Inherited;
    CHECK(cooked->EffectiveLoadingBehavior(options) == SoundLoadingBehavior::LoadOnDemand);
    options.defaultLoading = SoundLoadingBehavior::PrimeOnLoad;
    CHECK(cooked->EffectiveLoadingBehavior(options) == SoundLoadingBehavior::PrimeOnLoad);
    options.defaultLoading = SoundLoadingBehavior::ForceInline;
    CHECK(cooked->EffectiveLoadingBehavior(options) == SoundLoadingBehavior::LoadOnDemand);
    options.defaultLoading = SoundLoadingBehavior::Inherited;
    CHECK(cooked->EffectiveLoadingBehavior(options) == SoundLoadingBehavior::RetainOnLoad);
}

// LoadCookedStream 오류(3.40.3절): platformData 없음·reader null NotReady, 채널 셋 Unsupported,
// 손상 청크(로드 때 모든 청크 SHA)·형식 위반·잘림·머리와 필드 불일치 CorruptData, 모르는 형식 판
// Unsupported, codec 디코더 없음 NotFound. 실패는 앞 원본을 두고, 같은 키는 다시 올리지 않는다.
// 재생 원본은 PCM이 아니다.
TEST(SoundClipCook_LoadCookedStreamErrors) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(72, 1, Rate48 * 2, Rate48));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(scene.Cook(processor, out) && scene.Load(out.sink.Bytes(), loaded));
    SoundClip* cooked = scene.LoadedClip(loaded);
    REQUIRE(cooked != nullptr);
    Package* owner = const_cast<Package*>(scene.LoadedPackage(loaded));

    // 청크 가운데 byte 하나(그 청크 SHA가 다르다 — 재생 전, 로드 때 잡는다).
    Array<uint8> damaged = scene.PlatformBytes(loaded);
    REQUIRE(!damaged.IsEmpty());
    damaged[damaged.Size() / 2] ^= 0x5Au;
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadFixedBytes, &damaged, scene.decoders)
              .Error() == ErrorCode::CorruptData);
    Array<uint8> broken = scene.PlatformBytes(loaded);
    broken[0] ^= 0xFFu;
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadFixedBytes, &broken, scene.decoders)
              .Error() == ErrorCode::CorruptData);
    Array<uint8> truncated = scene.PlatformBytes(loaded);
    REQUIRE(truncated.TryResize(truncated.Size() - 1));
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadFixedBytes, &truncated, scene.decoders)
              .Error() == ErrorCode::CorruptData);
    Array<uint8> newer = scene.PlatformBytes(loaded);
    newer[PlatformDataVersionOffset] = static_cast<uint8>(newer[PlatformDataVersionOffset] + 1);
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadFixedBytes, &newer, scene.decoders)
              .Error() == ErrorCode::Unsupported);
    CHECK(!cooked->Stream() && !cooked->Pcm());
    // 디코더 없음(Opus 없는 표): 재생 때마다 실패하지 않게 로드 때 NotFound다(LoadCookedPcm과
    // 같다).
    audio::AudioDecoderTable builtIn;
    REQUIRE(audio::RegisterBuiltInAudioDecoders(builtIn));
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, builtIn).Error() ==
          ErrorCode::NotFound);
    CHECK(cooked
              ->LoadCooked(scene.allocator, &ReadPackageBulk, owner, builtIn,
                           SoundCookedLoadOptions{})
              .Error() == ErrorCode::NotFound);
    CHECK(!cooked->Stream() && !cooked->Pcm());

    // 정상 로드: 원본 byte 크기의 사본이고 PCM은 없다. 같은 키는 다시 올리지 않는다.
    REQUIRE(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, scene.decoders));
    REQUIRE(cooked->Stream());
    CHECK(!cooked->Pcm());
    // 패키지 안 payload(이 쿠킹은 sidecar 출력이 없다)를 이어 붙인 전체 플랫폼 데이터를 넘겨받는다
    // (3.46.10절 — 메타 + payload 영역).
    const Array<uint8> prefixBytes = scene.PlatformBytes(loaded);
    auto prefixView = audio::AudioPlatformDataView::Parse(prefixBytes.View());
    REQUIRE(prefixView);
    CHECK(cooked->Stream()->ByteCount() ==
          prefixView.Value().MetaBytes() + prefixView.Value().Header().payloadBytes);
    const uint64 revision = cooked->PcmRevision();
    const SoundStreamData* first = cooked->Stream().Get();
    REQUIRE(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, scene.decoders));
    CHECK(cooked->PcmRevision() == revision && cooked->Stream().Get() == first);

    // 머리와 필드가 다르면 CorruptData이고 앞 원본을 둔다.
    cooked->sampleRate = Rate44;
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, scene.decoders)
              .Error() == ErrorCode::CorruptData);
    CHECK(cooked->PcmRevision() == revision && cooked->Stream().Get() == first);
    cooked->sampleRate = Rate48;
    cooked->frameCount = cooked->frameCount + 1;
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, scene.decoders)
              .Error() == ErrorCode::CorruptData);
    cooked->frameCount = cooked->frameCount - 1;
    cooked->channelCount = 3;
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, scene.decoders)
              .Error() == ErrorCode::Unsupported);
    cooked->channelCount = 1;
    const BulkDataRef ref = cooked->platformData;
    cooked->platformData = BulkDataRef{};
    CHECK(cooked->LoadCookedStream(scene.allocator, &ReadPackageBulk, owner, scene.decoders)
              .Error() == ErrorCode::NotReady);
    cooked->platformData = ref;
    CHECK(cooked->LoadCookedStream(scene.allocator, nullptr, owner, scene.decoders).Error() ==
          ErrorCode::NotReady);
    CHECK(cooked->Stream().Get() == first);

    // 재생 스냅숏은 스트림 원본을 담는다(pcm 없음, 차원은 원본의 것).
    auto sound = cooked->MakePlayable(scene.allocator, *scene.cooked, scene.cooked->OwnerAccess());
    REQUIRE(sound);
    const SoundPlayable* playable = sound.Value().Get();
    CHECK(!playable->pcm && playable->stream.Get() == first);
    CHECK(playable->FrameCount() == cooked->frameCount && playable->SampleRate() == Rate48 &&
          playable->ChannelCount() == 1);
    // 통째 PCM을 올리면 스트림 원본을 놓는다.
    REQUIRE(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, owner, scene.decoders));
    CHECK(cooked->Pcm() && !cooked->Stream());
}

// 메모리 byte를 가진 가짜 sidecar payload다(AU6b1 로드는 읽지 않는다 — Read는 세기만 하고
// 거부한다).
class MemoryPayload final : public SoundStreamedPayload {
public:
    explicit MemoryPayload(Allocator& allocator) noexcept : bytes(allocator) {
    }

    uint64 Bytes() const noexcept override {
        return bytes.Size() + extraBytes;
    }

    Result<SoundPayloadRead> Read(uint64, Span<uint8>, SoundReadPriority, SoundReadCallback,
                                  void*) noexcept override {
        ++reads;
        return Result<SoundPayloadRead>::Failure(ErrorCode::Unsupported);
    }

    Array<uint8> bytes;
    // Bytes()에 더한다(크기 불일치 시험).
    uint64 extraBytes = 0;
    uint32 reads = 0;
};

// 가장 큰 할당 크기를 기록한다(sidecar 로드가 payload 전체를 메모리에 두지 않음).
class PeakAllocator final : public Allocator {
public:
    explicit PeakAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        largest = bytes > largest ? bytes : largest;
        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    usize largest = 0;

private:
    Allocator& inner_;
};

// 청크가 둘 이상인 PCM clip 길이다(48 kHz mono PCM16 4 s = 384000 byte > 목표 청크 256 KiB).
constexpr uint32 SidecarClipFrames = Rate48 * 4;

// 스트리밍 clip을 sidecar 출력과 함께 쿠킹해 로드한다(PCM 압축 — 청크 수가 길이로 정해진다).
struct SidecarCook {
    explicit SidecarCook(CookScene& cookScene) noexcept
        : scene(cookScene), out(cookScene.allocator), sidecar(cookScene.allocator) {
    }

    bool Run(uint64 id, uint32 frames, bool withSidecar = true,
             SoundCompression compression = SoundCompression::Pcm) noexcept {
        if (!scene.Make(id, 1, frames, Rate48) ||
            !scene.Edit([compression](SoundClip& clip) noexcept {
                clip.compression = compression;
                return true;
            })) {
            return false;
        }

        return Cook(withSidecar);
    }

    bool Cook(bool withSidecar = true) noexcept {
        SoundClipCookProcessor processor;
        return scene.Cook(processor, out, nullptr, false, nullptr,
                          withSidecar ? &sidecar : nullptr) &&
               scene.Load(out.sink.Bytes(), loaded);
    }

    SoundClip* Clip() noexcept {
        return scene.LoadedClip(loaded);
    }

    Package* Owner() noexcept {
        return const_cast<Package*>(scene.LoadedPackage(loaded));
    }

    CookScene& scene;
    CookOut out;
    MemoryPackageSink sidecar;
    Loaded loaded;
};

// 쿠킹 배치(3.46.2절): 청크가 둘 이상인 스트리밍 clip은 패키지 bulk = 메타 + 청크 0, sidecar bulk =
// payload 영역 전체다(청크 0 포함 — 위치·SHA가 나누기 전과 같다). 패키지의 sidecar bulk는 메모리에
// 없다(BulkBytes Unsupported). sidecar 출력이 없는 쿠킹(서버)은 같은 두 bulk를 패키지 안에 둔다 —
// 메타 + payload가 전체 플랫폼 데이터다. 같은 쿠킹은 패키지·sidecar byte가 같다.
TEST(SoundClipCook_SidecarPlacement) {
    CookScene scene;
    REQUIRE(scene.ready);
    SidecarCook first(scene);
    REQUIRE(first.Run(90, SidecarClipFrames));
    SoundClip* clip = first.Clip();
    REQUIRE(clip != nullptr);
    CHECK(clip->StreamsFromSidecar());
    REQUIRE(!clip->streamedPayload.IsEmpty());
    CHECK(!first.sidecar.Bytes().IsEmpty());
    Package* owner = first.Owner();
    auto prefix = owner->BulkBytes(clip->platformData);
    REQUIRE(prefix);
    CHECK(owner->BulkBytes(clip->streamedPayload).Error() == ErrorCode::Unsupported);
    auto view = audio::AudioPlatformDataView::Parse(prefix.Value());
    REQUIRE(view);
    REQUIRE(view.Value().Header().chunkCount > 1);
    const audio::AudioChunkEntry chunk0 = view.Value().Chunk(0);
    const usize metaBytes = view.Value().MetaBytes();
    CHECK(prefix.Value().Size() ==
          metaBytes + static_cast<usize>(chunk0.payloadOffset) + chunk0.payloadBytes);
    CHECK(!view.Value().HasAllPayload());
    // 첫 청크는 시작 수위를 덮고 그보다 크게 넘지 않는다(3.46.10절 — PCM16 단위 하나 안).
    const uint64 startFrames =
        uint64{view.Value().Header().encoderDelay} + audio::StreamStartFrames;
    CHECK(chunk0.frameCount >= startFrames);
    CHECK(chunk0.frameCount < startFrames + audio::StreamStartFrames);
    Array<uint8> packageBytes(scene.allocator);
    REQUIRE(packageBytes.TryAppend(first.out.sink.Bytes()));
    Array<uint8> sidecarBytes(scene.allocator);
    REQUIRE(sidecarBytes.TryAppend(first.sidecar.Bytes()));

    // 같은 처리기로 다시 쿠킹하면 패키지·sidecar byte가 같다.
    SidecarCook again(scene);
    REQUIRE(again.Run(90, SidecarClipFrames));
    CHECK(SameBytes(again.out.sink.Bytes(), packageBytes.View()));
    CHECK(SameBytes(again.sidecar.Bytes(), sidecarBytes.View()));

    // sidecar 출력이 없으면(서버) 두 bulk 다 패키지 안이다: 앞부분은 같고 메타 + payload가 검증되는
    // 전체 플랫폼 데이터다.
    SidecarCook server(scene);
    REQUIRE(server.Run(90, SidecarClipFrames, false));
    CHECK(server.sidecar.Bytes().IsEmpty());
    SoundClip* serverClip = server.Clip();
    REQUIRE(serverClip != nullptr && !serverClip->streamedPayload.IsEmpty());
    auto serverPrefix = server.Owner()->BulkBytes(serverClip->platformData);
    auto payload = server.Owner()->BulkBytes(serverClip->streamedPayload);
    REQUIRE(serverPrefix && payload);
    CHECK(SameBytes(serverPrefix.Value(), prefix.Value()));
    CHECK(payload.Value().Size() == view.Value().Header().payloadBytes);
    Array<uint8> joined(scene.allocator);
    REQUIRE(joined.TryAppend(prefix.Value().Slice(0, metaBytes)));
    REQUIRE(joined.TryAppend(payload.Value()));
    auto whole = audio::AudioPlatformDataView::Parse(joined.View());
    REQUIRE(whole);
    CHECK(whole.Value().HasAllPayload());
    CHECK(audio::VerifyAllAudioChunks(whole.Value()).IsOk());
    CHECK(SameBytes(
        payload.Value().Slice(static_cast<usize>(chunk0.payloadOffset), chunk0.payloadBytes),
        prefix.Value().Slice(metaBytes + static_cast<usize>(chunk0.payloadOffset),
                             chunk0.payloadBytes)));
    // 상주 로드는 두 bulk를 이어 읽는다(서버 경로 — 통째·실시간 모두).
    REQUIRE(serverClip->LoadCookedStream(scene.allocator, &ReadPackageBulk, server.Owner(),
                                         scene.decoders));
    CHECK(serverClip->Stream()->HasAllPayload() &&
          serverClip->Stream()->ByteCount() == joined.Size());
    REQUIRE(serverClip->LoadCookedPcm(scene.allocator, &ReadPackageBulk, server.Owner(),
                                      scene.decoders));
    CHECK(serverClip->Pcm() && serverClip->Pcm()->FrameCount() == SidecarClipFrames);
    REQUIRE(serverClip->LoadCooked(scene.allocator, &ReadPackageBulk, server.Owner(),
                                   scene.decoders, SoundCookedLoadOptions{}));
    CHECK(serverClip->Stream() && serverClip->Stream()->HasAllPayload());
}

// ADPCM 분할(3.46.2절 — codec 머리가 메타에 든다): 패키지 bulk = 메타 + 청크 0, 서버 쿠킹의 메타 +
// payload가 검증되는 전체 플랫폼 데이터다.
TEST(SoundClipCook_SidecarPlacementAdpcm) {
    // 48 kHz mono ADPCM 약 24 KB/s — 15 s면 청크가 둘 이상이다.
    constexpr uint32 AdpcmFrames = Rate48 * 15;
    CookScene scene;
    REQUIRE(scene.ready);
    SidecarCook split(scene);
    REQUIRE(split.Run(98, AdpcmFrames, true, SoundCompression::Adpcm));
    SoundClip* clip = split.Clip();
    REQUIRE(clip != nullptr && !clip->streamedPayload.IsEmpty());
    auto prefix = split.Owner()->BulkBytes(clip->platformData);
    REQUIRE(prefix);
    auto view = audio::AudioPlatformDataView::Parse(prefix.Value());
    REQUIRE(view);
    CHECK(view.Value().Header().codec == AudioCodecId::Adpcm);
    REQUIRE(view.Value().Header().chunkCount > 1);
    const audio::AudioChunkEntry chunk0 = view.Value().Chunk(0);
    const usize metaBytes = view.Value().MetaBytes();
    CHECK(prefix.Value().Size() ==
          metaBytes + static_cast<usize>(chunk0.payloadOffset) + chunk0.payloadBytes);
    SidecarCook server(scene);
    REQUIRE(server.Run(98, AdpcmFrames, false, SoundCompression::Adpcm));
    auto payload = server.Owner()->BulkBytes(server.Clip()->streamedPayload);
    REQUIRE(payload);
    Array<uint8> joined(scene.allocator);
    REQUIRE(joined.TryAppend(prefix.Value().Slice(0, metaBytes)));
    REQUIRE(joined.TryAppend(payload.Value()));
    auto whole = audio::AudioPlatformDataView::Parse(joined.View());
    REQUIRE(whole);
    CHECK(whole.Value().HasAllPayload() && audio::VerifyAllAudioChunks(whole.Value()).IsOk());
    REQUIRE(server.Clip()->LoadCooked(scene.allocator, &ReadPackageBulk, server.Owner(),
                                      scene.decoders, SoundCookedLoadOptions{}));
    CHECK(server.Clip()->Stream() && server.Clip()->Stream()->HasAllPayload());
}

// 쿠킹 판정은 쿠킹 값(인코딩 rate·옮긴 loop)으로 런타임과 같은 식이다(3.46.2절): 44.1 kHz 원본을
// 32 kHz로 리샘플하는 PCM clip에서 loop 길이가 원본 1 s 경계 근처여도 sidecar
// 여부(streamedPayload)가 쿠킹된 clip의 UsesWholeDecode와 늘 맞고, 그 판정대로 로드된다(sidecar면
// 가짜 payload, 아니면 상주).
TEST(SoundClipCook_SidecarDecisionUsesCookedValues) {
    constexpr uint32 DeviceRate = 32000;
    // 32 kHz mono PCM16 6 s = 384000 byte — 청크가 둘 이상이다.
    constexpr uint32 SourceFrames = Rate44 * 6;
    CookScene scene;
    REQUIRE(scene.ready);
    scene.profile.audioCook.resampleForDevice = true;
    scene.profile.audioCook.lowSampleRate = DeviceRate;
    bool sawSidecar = false;
    bool sawWhole = false;
    const uint32 lengths[] = {Rate44 - 2, Rate44 - 1, Rate44, Rate44 + 1, Rate44 + 2};
    uint64 id = 100;
    for (const uint32 length : lengths) {
        SidecarCook cook(scene);
        REQUIRE(scene.Make(id++, 1, SourceFrames, Rate44));
        REQUIRE(scene.Edit([length](SoundClip& clip) noexcept {
            clip.compression = SoundCompression::Pcm;
            clip.sampleRateQuality = SoundSampleRateQuality::Low;
            clip.looping = true;
            clip.loopOverride.enabled = true;
            clip.loopOverride.begin = Rate44;
            clip.loopOverride.end = Rate44 + length;
            return true;
        }));
        REQUIRE(cook.Cook());
        SoundClip* clip = cook.Clip();
        REQUIRE(clip != nullptr && clip->sampleRate == DeviceRate);
        const bool sidecar = !clip->streamedPayload.IsEmpty();
        CHECK(sidecar == !clip->UsesWholeDecode());
        sawSidecar = sawSidecar || sidecar;
        sawWhole = sawWhole || !sidecar;
        SharedPtr<SoundStreamedPayload> payload;
        if (sidecar) {
            auto bytes = cook.Owner()->BulkBytes(clip->platformData);
            REQUIRE(bytes);
            auto view = audio::AudioPlatformDataView::Parse(bytes.Value());
            REQUIRE(view);
            auto made = SharedPtr<MemoryPayload>::TryMake(scene.allocator, scene.allocator);
            REQUIRE(made);
            REQUIRE(made.Value()->bytes.TryResize(
                static_cast<usize>(view.Value().Header().payloadBytes)));
            payload = made.Value();
        }

        CHECK(clip->LoadCooked(scene.allocator, &ReadPackageBulk, cook.Owner(), scene.decoders,
                               SoundCookedLoadOptions{}, payload)
                  .IsOk());
        CHECK(clip->HasCookedData());
    }

    CHECK(sawSidecar && sawWhole);
}

// 패키지만인 clip(3.46.2절): ForceInline, 1 s 미만 loop 구간(통째 디코드), 청크 하나(짧은 clip)는
// sidecar 출력이 있어도 플랫폼 데이터 전체를 platformData 하나에 둔다(streamedPayload 비어 있음,
// sidecar 출력 없음). 로드는 AU6a 경로다.
TEST(SoundClipCook_PackageOnlyClips) {
    CookScene scene;
    REQUIRE(scene.ready);
    struct Case {
        uint64 id;
        uint32 frames;
        void (*edit)(SoundClip& clip) noexcept;
    };
    const Case cases[] = {{91, SidecarClipFrames,
                           [](SoundClip& clip) noexcept {
                               clip.loadingBehavior = SoundLoadingBehavior::ForceInline;
                           }},
                          {92, SidecarClipFrames,
                           [](SoundClip& clip) noexcept {
                               clip.looping = true;
                               clip.loopOverride.enabled = true;
                               clip.loopOverride.begin = Rate48;
                               clip.loopOverride.end = Rate48 + Rate48 / 2;
                           }},
                          // 시작 수위보다 짧아 청크가 하나다(3.46.10절 — 첫 청크가 전체다).
                          {93, audio::StreamStartFrames / 2, [](SoundClip&) noexcept {}}};
    for (const Case& entry : cases) {
        SidecarCook cook(scene);
        REQUIRE(scene.Make(entry.id, 1, entry.frames, Rate48));
        REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
            clip.compression = SoundCompression::Pcm;
            entry.edit(clip);
            return true;
        }));
        REQUIRE(cook.Cook());
        SoundClip* clip = cook.Clip();
        REQUIRE(clip != nullptr);
        CHECK(clip->streamedPayload.IsEmpty());
        CHECK(cook.sidecar.Bytes().IsEmpty());
        auto bytes = cook.Owner()->BulkBytes(clip->platformData);
        REQUIRE(bytes);
        auto view = audio::AudioPlatformDataView::Parse(bytes.Value());
        REQUIRE(view);
        CHECK(view.Value().HasAllPayload());
        REQUIRE(clip->LoadCooked(scene.allocator, &ReadPackageBulk, cook.Owner(), scene.decoders,
                                 SoundCookedLoadOptions{}));
        CHECK(static_cast<bool>(clip->Pcm()) == clip->UsesWholeDecode());
        CHECK(clip->Pcm() || clip->Stream()->HasAllPayload());
    }
}

// sidecar 로드(3.46.3절 — 가짜 payload): 메타 + 청크 0만 메모리에 둔다(가장 큰 할당 < 플랫폼 데이터
// 크기, 읽기 없음). 청크 0 손상 CorruptData, Bytes() 불일치·null streamed·패키지만 clip·통째 디코드
// clip에 streamed InvalidArgument, 실패는 앞 원본을 둔다. 같은 키면 streamed를 쓰지 않는다
// (HasCookedData). sidecar clip을 streamed 없이 올리면 패키지 reader가 payload를 주지 못한다
// (Unsupported).
TEST(SoundClipCook_LoadCookedSidecar) {
    CookScene scene;
    REQUIRE(scene.ready);
    SidecarCook cook(scene);
    REQUIRE(cook.Run(94, SidecarClipFrames));
    SoundClip* clip = cook.Clip();
    REQUIRE(clip != nullptr && !clip->streamedPayload.IsEmpty());
    Package* owner = cook.Owner();
    auto prefix = owner->BulkBytes(clip->platformData);
    REQUIRE(prefix);
    auto view = audio::AudioPlatformDataView::Parse(prefix.Value());
    REQUIRE(view);
    const uint64 payloadBytes = view.Value().Header().payloadBytes;
    const usize platformBytes = view.Value().MetaBytes() + static_cast<usize>(payloadBytes);
    const SoundCookedLoadOptions options;
    // 할당 실패면 null이다(그 경우 받는 쪽 검사가 실패한다).
    const auto makePayload = [&](uint64 extra) noexcept {
        auto made = SharedPtr<MemoryPayload>::TryMake(scene.allocator, scene.allocator);
        if (!made || !made.Value()->bytes.TryResize(static_cast<usize>(payloadBytes))) {
            return SharedPtr<MemoryPayload>{};
        }

        made.Value()->extraBytes = extra;
        return Move(made.Value());
    };

    // streamed 없이: sidecar bulk는 패키지 메모리에 없다.
    CHECK(clip->LoadCooked(scene.allocator, &ReadPackageBulk, owner, scene.decoders, options)
              .Error() == ErrorCode::Unsupported);
    CHECK(!clip->Stream() && !clip->Pcm() && !clip->HasCookedData());
    // 크기 불일치·null payload.
    CHECK(clip->LoadCooked(scene.allocator, &ReadPackageBulk, owner, scene.decoders, options,
                           makePayload(1))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(SoundStreamData::TryCreateStreamed(scene.allocator, prefix.Value(), nullptr).Error() ==
          ErrorCode::InvalidArgument);
    // 청크 0 손상(그 청크 SHA가 다르다).
    Array<uint8> damaged(scene.allocator);
    REQUIRE(damaged.TryAppend(prefix.Value()));
    damaged[damaged.Size() - 1] ^= 0x5Au;
    CHECK(clip->LoadCooked(scene.allocator, &ReadFixedBytes, &damaged, scene.decoders, options,
                           makePayload(0))
              .Error() == ErrorCode::CorruptData);
    CHECK(!clip->Stream() && !clip->HasCookedData());
    // prefix 모양: 쿠킹이 나눈 그대로(메타 + 청크 0 끝)가 아니면 CorruptData다 — 모자라거나(청크 0
    // 잘림) 더 길면(sidecar 형태가 HasAllPayload를 가질 수 없다).
    CHECK(SoundStreamData::TryCreateStreamed(
              scene.allocator, prefix.Value().Slice(0, prefix.Value().Size() - 1), makePayload(0))
              .Error() == ErrorCode::CorruptData);
    Array<uint8> longer(scene.allocator);
    REQUIRE(longer.TryAppend(prefix.Value()));
    REQUIRE(longer.TryPushBack(0));
    CHECK(SoundStreamData::TryCreateStreamed(scene.allocator, longer.View(), makePayload(0))
              .Error() == ErrorCode::CorruptData);

    // 정상: 메타 + 청크 0 사본, payload 공유 참조, 읽기 없음.
    SharedPtr<MemoryPayload> payload = makePayload(0);
    PeakAllocator peak(scene.allocator);
    REQUIRE(clip->LoadCooked(peak, &ReadPackageBulk, owner, scene.decoders, options, payload));
    CHECK(peak.largest > 0 && peak.largest < platformBytes);
    REQUIRE(clip->Stream());
    const SoundStreamData& data = *clip->Stream();
    CHECK(!clip->Pcm() && !data.HasAllPayload());
    CHECK(data.Streamed().Get() == payload.Get() && payload->reads == 0);
    CHECK(data.ByteCount() == prefix.Value().Size());
    CHECK(data.Chunk0().Size() == view.Value().Chunk(0).payloadBytes);
    CHECK(data.FrameCount() == SidecarClipFrames && data.Serial() != 0);
    CHECK(clip->HasCookedData());

    // 같은 키: 다른 payload를 줘도 쓰지 않는다.
    const uint64 revision = clip->PcmRevision();
    SharedPtr<MemoryPayload> other = makePayload(1);
    REQUIRE(
        clip->LoadCooked(scene.allocator, &ReadPackageBulk, owner, scene.decoders, options, other));
    CHECK(clip->PcmRevision() == revision && clip->Stream()->Streamed().Get() == payload.Get());
    // 재생 스냅숏은 sidecar 형태 스트림을 담는다(재생은 청크 캐시 — AU6b2).
    auto sound = clip->MakePlayable(scene.allocator, *scene.cooked, scene.cooked->OwnerAccess());
    REQUIRE(sound);
    CHECK(sound.Value().Get()->stream.Get() == &data);

    // 다른 SoundStreamData는 다른 번호다.
    SidecarCook second(scene);
    REQUIRE(second.Run(95, SidecarClipFrames));
    REQUIRE(second.Clip()->LoadCooked(scene.allocator, &ReadPackageBulk, second.Owner(),
                                      scene.decoders, options, makePayload(0)));
    CHECK(second.Clip()->Stream()->Serial() != data.Serial());

    // 패키지만인 clip(streamedPayload 없음)과 통째 디코드 clip에는 streamed를 줄 수 없다.
    SidecarCook forced(scene);
    REQUIRE(scene.Make(96, 1, SidecarClipFrames, Rate48));
    REQUIRE(scene.Edit([](SoundClip& value) noexcept {
        value.compression = SoundCompression::Pcm;
        value.loadingBehavior = SoundLoadingBehavior::ForceInline;
        return true;
    }));
    REQUIRE(forced.Cook());
    CHECK(forced.Clip()
              ->LoadCooked(scene.allocator, &ReadPackageBulk, forced.Owner(), scene.decoders,
                           options, makePayload(0))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!forced.Clip()->Stream());
    SidecarCook looped(scene);
    REQUIRE(looped.Run(97, SidecarClipFrames));
    looped.Clip()->looping = true;
    looped.Clip()->loopOverride.enabled = true;
    looped.Clip()->loopOverride.end = Rate48 / 2;
    CHECK(looped.Clip()
              ->LoadCooked(scene.allocator, &ReadPackageBulk, looped.Owner(), scene.decoders,
                           options, makePayload(0))
              .Error() == ErrorCode::InvalidArgument);
}

// 인코딩 rate·실효 품질(3.39.3절): 끔이면 원본, 켬이면 min(등급 rate, 원본)(원본보다 높이지 않는다,
// 등급 rate 0은 원본), Opus는 늘 48 kHz. 실효 품질은 floor 뒤 [1, 100]이다.
TEST(SoundClipCook_EncodingRateAndQuality) {
    AudioCookOverrides off;
    CHECK(SoundCookEncodingRate(AudioCodecId::Pcm16, Rate44, SoundSampleRateQuality::Min, off) ==
          Rate44);
    CHECK(SoundCookEncodingRate(AudioCodecId::Opus, Rate44, SoundSampleRateQuality::Min, off) ==
          Rate48);
    AudioCookOverrides on;
    on.resampleForDevice = true;
    CHECK(SoundCookEncodingRate(AudioCodecId::Pcm16, Rate44, SoundSampleRateQuality::Max, on) ==
          Rate44);
    CHECK(SoundCookEncodingRate(AudioCodecId::Pcm16, Rate44, SoundSampleRateQuality::High, on) ==
          on.highSampleRate);
    CHECK(SoundCookEncodingRate(AudioCodecId::Adpcm, Rate44, SoundSampleRateQuality::Medium, on) ==
          on.mediumSampleRate);
    CHECK(SoundCookEncodingRate(AudioCodecId::Adpcm, Rate44, SoundSampleRateQuality::Low, on) ==
          on.lowSampleRate);
    CHECK(SoundCookEncodingRate(AudioCodecId::Pcm16, Rate44, SoundSampleRateQuality::Min, on) ==
          on.minSampleRate);
    CHECK(SoundCookEncodingRate(AudioCodecId::Opus, Rate44, SoundSampleRateQuality::Min, on) ==
          Rate48);
    on.lowSampleRate = 0;
    CHECK(SoundCookEncodingRate(AudioCodecId::Pcm16, Rate44, SoundSampleRateQuality::Low, on) ==
          Rate44);
    CHECK(SoundCookEncodingRate(AudioCodecId::None, Rate44, SoundSampleRateQuality::Min, on) ==
          Rate44);

    CHECK(SoundCookEffectiveQuality(80, 1.0f) == 80);
    CHECK(SoundCookEffectiveQuality(80, 0.5f) == 40);
    CHECK(SoundCookEffectiveQuality(99, 0.999f) == 98);
    CHECK(SoundCookEffectiveQuality(1, 0.5f) == audio::MinAudioCompressionQuality);
    CHECK(SoundCookEffectiveQuality(80, 0.0f) == audio::MinAudioCompressionQuality);
    CHECK(SoundCookEffectiveQuality(80, 2.0f) == audio::MaxAudioCompressionQuality);
    CHECK(SoundCookEffectiveQuality(80, -1.0f) == 80);
    // UE와 같은 float 곱: 0.7f × 10 = 7.0f(double이면 6.99…), 0.7f × 80 = 56.0f, 큰 배수는 inf →
    // 100.
    CHECK(SoundCookEffectiveQuality(10, 0.7f) == 7);
    CHECK(SoundCookEffectiveQuality(80, 0.7f) == 56);
    CHECK(SoundCookEffectiveQuality(80, 1.0e38f) == audio::MaxAudioCompressionQuality);
}

// clip 정규화(3.39.4절, UE Clip Normalize): Float32 원본의 최대 절댓값이 1을 넘으면 쿠킹 PCM은
// 전체가 1/max로 낮아진다(PCM16 왕복 — 모양은 그대로, 최대값은 full scale). 1 이하면 그대로다.
TEST(SoundClipCook_NormalizesClippedSource) {
    CookScene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Frames = 4800;
    constexpr float Peak = 2.0f;
    REQUIRE(scene.Make(90, 1, Frames, Rate48));
    // 원본을 Float32 램프(-Peak..Peak)로 바꾼다.
    Array<uint8> floats(scene.allocator);
    REQUIRE(floats.TryResize(static_cast<usize>(Frames) * sizeof(float)));
    for (uint32 frame = 0; frame < Frames; ++frame) {
        const float value = -Peak + 2.0f * Peak * static_cast<float>(frame) / (Frames - 1);
        platform::MemoryCopy(floats.Data() + static_cast<usize>(frame) * sizeof(float), &value,
                             sizeof(float));
    }

    auto ref = scene.sourceBulk.AddCopy(floats.View());
    REQUIRE(ref);
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        clip.source.format = SoundSourceStorage::Float32;
        clip.source.bulk = ref.Value();
        return true;
    }));
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    SoundClip* cooked = scene.CookAndLoad(processor, out, loaded);
    REQUIRE(cooked != nullptr && cooked->Pcm());
    const Span<const float> samples = cooked->Pcm()->Channel(0);
    float worst = 0.0f;
    for (uint32 frame = 0; frame < Frames; ++frame) {
        float original = 0.0f;
        platform::MemoryCopy(&original, floats.Data() + static_cast<usize>(frame) * sizeof(float),
                             sizeof(float));
        worst = math::Max(worst, math::Abs(samples[frame] - original / Peak));
    }

    CHECK(worst <= Pcm16Lsb);
    CHECK(math::Abs(samples[0] + 1.0f) <= Pcm16Lsb);
}

// ADPCM 리샘플 경로(3.39.4절): resampleForDevice + Low면 44.1 kHz ADPCM(2 s)이 12 kHz로 쿠킹된다
// (블록 배치·위치는 12 kHz 기준, 디코드 SNR 20 dB 이상 — 가장자리를 빼도 비교 구간이 남는 길이).
// 짧은 clip(0.5 s)은 플랫폼 rate와 무관하게 PlatformDefault가 ADPCM이다(판정은 원본 rate).
TEST(SoundClipCook_AdpcmResampledForDevice) {
    CookScene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Frames = Rate44 * 2;
    REQUIRE(scene.Make(91, 2, Frames, Rate44));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Adpcm;
        clip.sampleRateQuality = SoundSampleRateQuality::Low;
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 441;
        clip.fileLoopEnd = 11025;
        return true;
    }));
    scene.profile.audioCook.resampleForDevice = true;
    const uint32 low = scene.profile.audioCook.lowSampleRate;
    SoundClipCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    SoundClip* cooked = scene.CookAndLoad(processor, out, loaded);
    REQUIRE(cooked != nullptr && cooked->Pcm());
    const Array<uint8> bytes = scene.PlatformBytes(loaded);
    auto view = audio::AudioPlatformDataView::Parse(bytes.View());
    REQUIRE(view);
    auto frames = audio::CookResampledFrames(Frames, Rate44, low);
    auto loopBegin = audio::CookResampledPosition(441, Rate44, low);
    auto loopEnd = audio::CookResampledPosition(11025, Rate44, low);
    REQUIRE(frames && loopBegin && loopEnd);
    CHECK(view.Value().Header().codec == AudioCodecId::Adpcm &&
          view.Value().Header().sampleRate == low &&
          view.Value().Header().frames == frames.Value());
    CHECK(cooked->sampleRate == low && cooked->frameCount == frames.Value() &&
          cooked->fileLoopBegin == loopBegin.Value() && cooked->fileLoopEnd == loopEnd.Value());
    const SharedPtr<SoundPcm> source = scene.SourcePcm(2, Frames, Rate44);
    REQUIRE(source);
    for (uint32 channel = 0; channel < 2; ++channel) {
        audio::PlanarConstView input;
        input.channelCount = 1;
        input.frameCount = Frames;
        input.channels[0] = source->Channel(channel).Data();
        audio::DecodedAudioPcm reference(scene.allocator);
        REQUIRE(audio::ResampleForCooking(input, Rate44, low, scene.allocator, reference));
        CHECK(SignalToNoise(reference.Channel(0), cooked->Pcm()->Channel(channel).Data(),
                            frames.Value()) >= MinimumSignalToNoise);
    }

    // 짧은 clip(원본 rate로 1초 미만)은 낮은 플랫폼 rate에서도 ADPCM이다.
    REQUIRE(scene.Make(92, 1, Rate44 / 2, Rate44));
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.sampleRateQuality = SoundSampleRateQuality::Low;
        return true;
    }));
    CookOut shortOut(scene.allocator);
    Loaded shortLoaded;
    REQUIRE(scene.CookAndLoad(processor, shortOut, shortLoaded) != nullptr);
    const Array<uint8> shortBytes = scene.PlatformBytes(shortLoaded);
    auto shortView = audio::AudioPlatformDataView::Parse(shortBytes.View());
    REQUIRE(shortView);
    CHECK(shortView.Value().Header().codec == AudioCodecId::Adpcm &&
          shortView.Value().Header().sampleRate == low);
}

// 플랫폼 재정의 적용(3.39.4절): resampleForDevice + High면 44.1 kHz PCM16이 32 kHz로 쿠킹되고
// 필드·위치·머리가 32 kHz 기준이며 재생 PCM이 원본을 같은 리샘플러로 바꾼 것과 맞는다. 너겟 키에는
// 실효 값만 든다: 등급 rate ≥ 원본이면 끈 것과 같은 키(적중), Opus 품질 80 × 0.5와 품질 40 × 1은
// 같은 키다.
TEST(SoundClipCook_PlatformOverridesApply) {
    CookScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.allocator, "sound-cook-overrides");
    REQUIRE(nuggets.ready);
    constexpr uint32 Frames = Rate44 * 2;
    REQUIRE(scene.Make(80, 1, Frames, Rate44));
    REQUIRE(scene.Edit([&](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Pcm;
        clip.sampleRateQuality = SoundSampleRateQuality::High;
        clip.hasFileLoop = true;
        clip.fileLoopBegin = 4410;
        clip.fileLoopEnd = 44100;
        SoundCuePoint cue(scene.allocator);
        cue.frame = 22050;
        CHECK(clip.cues.TryPushBack(Move(cue)));
        return true;
    }));
    SoundClipCookProcessor processor;
    CookOut off(scene.allocator);
    REQUIRE(scene.Cook(processor, off, nuggets.cache.Get()));
    const ContentHash offKey = processor.LastNuggetKey();

    scene.profile.audioCook.resampleForDevice = true;
    CookOut on(scene.allocator);
    REQUIRE(scene.Cook(processor, on, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2 && !(processor.LastNuggetKey() == offKey));
    Loaded loaded;
    REQUIRE(scene.Load(on.sink.Bytes(), loaded));
    SoundClip* cooked = scene.LoadedClip(loaded);
    REQUIRE(cooked != nullptr);
    const uint32 high = scene.profile.audioCook.highSampleRate;
    auto frames = audio::CookResampledFrames(Frames, Rate44, high);
    auto loopBegin = audio::CookResampledPosition(4410, Rate44, high);
    auto loopEnd = audio::CookResampledPosition(44100, Rate44, high);
    auto cueAt = audio::CookResampledPosition(22050, Rate44, high);
    REQUIRE(frames && loopBegin && loopEnd && cueAt);
    CHECK(cooked->sampleRate == high && cooked->frameCount == frames.Value());
    CHECK(cooked->fileLoopBegin == loopBegin.Value() && cooked->fileLoopEnd == loopEnd.Value());
    CHECK(cooked->cues[0].frame == cueAt.Value());
    const Array<uint8> bytes = scene.PlatformBytes(loaded);
    auto view = audio::AudioPlatformDataView::Parse(bytes.View());
    REQUIRE(view);
    CHECK(view.Value().Header().codec == AudioCodecId::Pcm16 &&
          view.Value().Header().sampleRate == high &&
          view.Value().Header().loopStart == loopBegin.Value() &&
          view.Value().Header().loopEnd == loopEnd.Value());
    const Package* owner = scene.LoadedPackage(loaded);
    REQUIRE(cooked->LoadCookedPcm(scene.allocator, &ReadPackageBulk, const_cast<Package*>(owner),
                                  scene.decoders));
    const SharedPtr<SoundPcm> source = scene.SourcePcm(1, Frames, Rate44);
    REQUIRE(source && cooked->Pcm());
    audio::PlanarConstView input;
    input.channelCount = 1;
    input.frameCount = Frames;
    input.channels[0] = source->Channel(0).Data();
    audio::DecodedAudioPcm reference(scene.allocator);
    REQUIRE(audio::ResampleForCooking(input, Rate44, high, scene.allocator, reference));
    CHECK(SignalToNoise(reference.Channel(0), cooked->Pcm()->Channel(0).Data(), frames.Value()) >=
          MinimumSignalToNoise);
    CHECK(scene.EditorUntouched(Rate44, Frames));

    // 등급 rate가 원본 이상이면 인코딩 rate는 원본이다 — 끈 것과 같은 키라 적중한다.
    scene.profile.audioCook.highSampleRate = Rate48;
    CookOut same(scene.allocator);
    REQUIRE(scene.Cook(processor, same, nuggets.cache.Get()));
    CHECK(processor.Builds() == 2 && processor.LastNuggetKey() == offKey);

    // Opus 품질 배수: 80 × 0.5와 40 × 1.0은 실효 품질 40으로 같은 키다.
    scene.profile.audioCook = AudioCookOverrides{};
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compression = SoundCompression::Opus;
        clip.compressionQuality = 40;
        return true;
    }));
    CookOut quality40(scene.allocator);
    REQUIRE(scene.Cook(processor, quality40, nuggets.cache.Get()));
    const ContentHash quality40Key = processor.LastNuggetKey();
    const uint64 builds = processor.Builds();
    scene.profile.audioCook.compressionQualityModifier = 0.5f;
    REQUIRE(scene.Edit([](SoundClip& clip) noexcept {
        clip.compressionQuality = 80;
        return true;
    }));
    CookOut halved(scene.allocator);
    REQUIRE(scene.Cook(processor, halved, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds && processor.LastNuggetKey() == quality40Key);
    // 배수만 바뀌어 실효 품질이 달라지면 새 키다.
    scene.profile.audioCook.compressionQualityModifier = 0.75f;
    CookOut other(scene.allocator);
    REQUIRE(scene.Cook(processor, other, nuggets.cache.Get()));
    CHECK(processor.Builds() == builds + 1 && !(processor.LastNuggetKey() == quality40Key));
}

// 처리기 등록: null state InvalidArgument, SoundClip은 이 처리기, 두 번 AlreadyExists.
TEST(SoundClipCook_RegisterProcessor) {
    CookScene scene;
    REQUIRE(scene.ready);
    SoundClipCookProcessor processor;
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.allocator, scene.types, fallback);
    CHECK(RegisterSoundClipCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterSoundClipCookProcessor(&processor, table));
    CHECK(RegisterSoundClipCookProcessor(&processor, table).Error() == ErrorCode::AlreadyExists);
    auto found = table.Find(TypeIdOf<SoundClip>());
    CHECK(found && found.Value() == &processor);
    auto other = table.Find(TypeIdOf<Package>());
    CHECK(other && other.Value() == &fallback);
}

// 임펄스 응답 쿠킹 왕복(3.56.4절): 처리기 없이 기본 쿠킹이 samples bulk를 그대로 싣고, 쿠킹
// 패키지의 bulk로 LoadSamples한 표본이 원본과 같다(사용자 설정도 그대로).
TEST(ImpulseResponseCook_RoundTrip) {
    CookScene scene;
    REQUIRE(scene.ready);
    scene.package.Reset();
    scene.asset = SoundId(40);
    auto made = NewPackage(*scene.editor, scene.EditorAccess(), scene.asset, PackageKind::Editor);
    REQUIRE(made);
    scene.package = Move(made.Value());
    auto created = scene.editor->NewObject<ImpulseResponse>(
        scene.EditorAccess(), TypeIdOf<ImpulseResponse>(), scene.package.Handle(), "");
    REQUIRE(created);
    const ObjectHandle handle = created.Value().Handle();
    constexpr uint32 Frames = 3;
    const float planar[] = {1.0f, 0.5f, -0.25f, -1.0f, 0.125f, 0.0f};
    Array<uint8> bytes(scene.allocator);
    for (const float value : planar) {
        uint32 raw = 0;
        platform::MemoryCopy(&raw, &value, sizeof(raw));
        for (uint32 shift = 0; shift < 32; shift += 8) {
            REQUIRE(bytes.TryPushBack(static_cast<uint8>(raw >> shift)));
        }
    }

    auto ref = scene.sourceBulk.AddCopy(bytes.View());
    REQUIRE(ref);
    {
        auto borrowed =
            scene.editor->ResolveForWrite<ImpulseResponse>(scene.EditorAccess(), handle);
        REQUIRE(borrowed);
        ImpulseResponse& impulse = *borrowed.Value().Get().Value();
        impulse.channelCount = 2;
        impulse.sampleRate = Rate44;
        impulse.frameCount = Frames;
        impulse.samples = ref.Value();
        impulse.normalizationVolumeDb = -12.0f;
        impulse.trueStereo = true;
    }

    DefaultCookProcessor processor;
    CookOut out(scene.allocator);
    REQUIRE(scene.Cook(processor, out));
    Loaded loaded;
    REQUIRE(scene.Load(out.sink.Bytes(), loaded));
    auto borrowed =
        scene.cooked->ResolveForWrite<ImpulseResponse>(scene.cooked->OwnerAccess(), loaded.clip);
    REQUIRE(borrowed);
    ImpulseResponse& cooked = *borrowed.Value().Get().Value();
    CHECK(cooked.channelCount == 2 && cooked.sampleRate == Rate44 && cooked.frameCount == Frames);
    CHECK(cooked.normalizationVolumeDb == -12.0f && cooked.trueStereo);
    const Package* owner = scene.LoadedPackage(loaded);
    REQUIRE(owner != nullptr);
    REQUIRE(cooked.LoadSamples(scene.allocator, &ReadPackageBulk, const_cast<Package*>(owner)));
    REQUIRE(cooked.Samples());
    bool same = true;
    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 frame = 0; frame < Frames; ++frame) {
            same = same &&
                   cooked.Samples()->Channel(channel)[frame] == planar[channel * Frames + frame];
        }
    }

    CHECK(same);
    auto snapshot = cooked.MakeRef();
    REQUIRE(snapshot);
    CHECK(snapshot.Value()->samples.Get() == cooked.Samples().Get());
}

} // namespace sound_clip_cook_tests_file
