#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/DialogueContextMapping.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SubtitleEntry.generated.h>
#include <Base/InitializerList.h>
#include <Core/Build/EngineVersion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>

// 대사·자막 에셋의 패키지 왕복 시험이다(Docs/Design/AudioSystem 3.59.6절): 에디터 패키지로 쓰고
// 다른 Registry로 읽어 문맥 배열(Soft 목소리 배열·빈 Text)과 사운드의 자막 배열이 그대로인지 본다.
using namespace rocks;
namespace dialogue_package_tests_file {

namespace {

constexpr AssetId Speaker{Guid{0x564f4943ull, 1}};
constexpr AssetId FirstListener{Guid{0x564f4943ull, 2}};
constexpr AssetId SecondListener{Guid{0x564f4943ull, 3}};
// 에디터 패키지는 저장한 엔진 버전이 있어야 한다.
constexpr EngineVersion SavedBy{1, 2, 3};
constexpr TextId LineTextId{0x564f4943, 1};
constexpr TextId SoundTextId{0x564f4943, 2};
constexpr uint64 TextRevision = 3;
constexpr float Priority = 4.0f;
constexpr float FixedSeconds = 2.5f;
constexpr float OffsetSeconds = 0.5f;

struct TripScene {
    TripScene() noexcept : types(allocator), registration(types, allocator), names(allocator) {
        ready = RegisterAudioAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x444c5047ull, 1}, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x444c5047ull, 2}, options);
        if (made && other) {
            source = Move(made.Value());
            target = Move(other.Value());
        }

        ready = ready && source.Get() != nullptr && target.Get() != nullptr;
    }

    ~TripScene() noexcept {
        loaded.Reset();
        package.Reset();
        source.Reset();
        target.Reset();
        CHECK(registration.Unregister());
    }

    // 새 에디터 패키지의 대표 에셋 T를 만들어 fill로 채운다.
    template <class T, class Fn>
    bool Make(uint64 id, Fn&& fill) noexcept {
        const ObjectAccessContext access = source->OwnerAccess();
        auto made =
            NewPackage(*source, access, AssetId{Guid{0x444c5047ull, id}}, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = source->NewObject<T>(access, TypeIdOf<T>(), package.Handle(), "");
        if (!created) {
            return false;
        }

        const ObjectHandle handle = created.Value().Handle();
        auto borrowed = source->ResolveForWrite<T>(access, handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fill(*value.Value(), handle);
    }

    // 쓰고 다른 Registry로 읽어 대표 에셋을 돌려준다(실패하면 null).
    template <class T>
    const T* RoundTrip() noexcept {
        MemoryPackageSink sink(allocator);
        PackageWriteOptions writing;
        writing.kind = PackageKind::Editor;
        writing.engineVersion = SavedBy;
        if (!WritePackage(allocator, *source, source->OwnerAccess(), package.Handle(), writing,
                          sink)) {
            return nullptr;
        }

        Array<uint8> copy(allocator);
        PackageLoadOptions reading;
        reading.read.expectedKind = PackageKind::Editor;
        reading.read.engineVersion = SavedBy;
        auto made = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *target, types,
                                                         target->OwnerAccess(), reading);
        if (!made || !copy.TryAppend(sink.Bytes()) || !made.Value()->Prepare(Move(copy), nullptr)) {
            return nullptr;
        }

        ConstructionContext transaction(*target, target->OwnerAccess());
        PackageLoadState* pointers[1] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return nullptr;
        }

        loaded = Move(roots[0]);
        auto child = target->FindChild(target->OwnerAccess(), handles[0], "");
        if (!child) {
            return nullptr;
        }

        auto borrowed = target->Resolve<T>(target->OwnerAccess(), child.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 읽은 패키지에서 번역할 문구를 모아 field 자리에 source 하나만 있는지다.
    bool GathersOnly(StringView field, StringView source) noexcept {
        const ObjectAccessContext access = target->OwnerAccess();
        AssetTextGatherInput input;
        input.registry = target.Get();
        input.access = &access;
        input.package = loaded.Handle();
        input.asset = "/Game/DialoguePackageTest";
        input.file = "Content/DialoguePackageTest.rasset";
        AssetTextGatherResult gathered;
        return GatherAssetTexts(input, gathered) && gathered.texts.Size() == 1 &&
               gathered.texts[0].field.View() == field && gathered.texts[0].source.View() == source;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    UniquePtr<ObjectRegistry> target;
    RootRef<Package> package;
    // 읽은 패키지를 살려 둔다.
    RootRef<Object> loaded;
    bool ready = false;
};

} // namespace

TEST(DialoguePackage_LineRoundTrip) {
    TripScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make<DialogueLine>(1, [&](DialogueLine& line, ObjectHandle handle) noexcept {
        line.spokenText = Text::FromValue("Halt!");
        line.overrideSubtitle = true;
        line.subtitleText = Text::FromValue("Stop right there.");
        line.subtitlePriority = Priority;
        line.mature = true;
        for (usize index = 0; index < 3; ++index) {
            auto added =
                scene.source->AddElement(scene.source->OwnerAccess(), handle, line.contexts);
            if (!added) {
                return false;
            }
        }

        auto localized = Text::Localized(LineTextId, TextRevision, "Who goes there?");
        if (!localized) {
            return false;
        }

        line.contexts[2].overrideText = true;
        line.contexts[2].text = Move(localized.Value());
        DialogueContextMapping& context = line.contexts[0];
        context.overrideText = true;
        context.text = Text::FromValue("Halt, Your Majesty!");
        bool done = static_cast<bool>(context.speaker.TryAssign(Speaker, ""));
        for (const AssetId listener : {FirstListener, SecondListener}) {
            SoftObjectRef<DialogueVoice> target(scene.allocator);
            done =
                done && target.TryAssign(listener, "") && context.targets.TryPushBack(Move(target));
        }

        return done;
    }));

    const DialogueLine* line = scene.RoundTrip<DialogueLine>();
    REQUIRE(line != nullptr);
    CHECK(line->spokenText.IsIdentical(Text::FromValue("Halt!")));
    CHECK(line->overrideSubtitle && line->mature);
    CHECK(line->subtitleText.IsIdentical(Text::FromValue("Stop right there.")));
    CHECK(line->subtitlePriority == Priority);
    REQUIRE(line->contexts.Size() == 3);
    const DialogueContextMapping& context = line->contexts[0];
    CHECK(context.speaker.asset == Speaker);
    REQUIRE(context.targets.Size() == 2);
    CHECK(context.overrideText);
    CHECK(context.text.IsIdentical(Text::FromValue("Halt, Your Majesty!")));
    // 읽은 줄에서도 문맥을 찾고 자막을 고른다.
    const AssetId listeners[] = {FirstListener, SecondListener};
    auto found = line->FindContext(Speaker, Span<const AssetId>(listeners, 2));
    REQUIRE(found);
    CHECK(found.Value() == 0);
    CHECK(line->SubtitleFor(0).IsIdentical(context.text));
    // 빈 문맥은 빈 채로 온다.
    CHECK(line->contexts[1].speaker.IsNull() && line->contexts[1].targets.IsEmpty());
    CHECK(line->contexts[1].text.IsEmpty() && !line->contexts[1].overrideText);
    // 번역할 문구는 id·revision까지 그대로고, 문구 모으기가 배열 안 자리를 찾는다.
    auto expected = Text::Localized(LineTextId, TextRevision, "Who goes there?");
    REQUIRE(expected);
    CHECK(line->contexts[2].text.IsIdentical(expected.Value()));
    CHECK(scene.GathersOnly("contexts[2].text", "Who goes there?"));
}

TEST(DialoguePackage_SoundSubtitlesRoundTrip) {
    TripScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make<SoundClip>(2, [&](SoundClip& clip, ObjectHandle) noexcept {
        SubtitleEntry entry(scene.allocator);
        entry.text = Text::FromValue("[Door creaks]");
        entry.type = SubtitleType::ClosedCaption;
        entry.durationMode = SubtitleDurationMode::FixedDuration;
        entry.duration = FixedSeconds;
        entry.startOffset = OffsetSeconds;
        entry.priority = Priority;
        auto localized = Text::Localized(SoundTextId, TextRevision, "[Wind]");
        if (!localized) {
            return false;
        }

        SubtitleEntry translated(scene.allocator);
        translated.text = Move(localized.Value());
        return clip.subtitles.TryPushBack(Move(entry)).IsOk() &&
               clip.subtitles.TryPushBack(SubtitleEntry(scene.allocator)).IsOk() &&
               clip.subtitles.TryPushBack(Move(translated)).IsOk();
    }));

    const SoundClip* clip = scene.RoundTrip<SoundClip>();
    REQUIRE(clip != nullptr);
    REQUIRE(clip->subtitles.Size() == 3);
    const SubtitleEntry& entry = clip->subtitles[0];
    CHECK(entry.text.IsIdentical(Text::FromValue("[Door creaks]")));
    CHECK(entry.type == SubtitleType::ClosedCaption);
    CHECK(entry.durationMode == SubtitleDurationMode::FixedDuration);
    CHECK(entry.duration == FixedSeconds && entry.startOffset == OffsetSeconds);
    CHECK(entry.priority == Priority);
    CHECK(clip->subtitles[1].text.IsEmpty());
    CHECK(clip->subtitles[1].type == SubtitleType::Subtitle);
    auto expected = Text::Localized(SoundTextId, TextRevision, "[Wind]");
    REQUIRE(expected);
    CHECK(clip->subtitles[2].text.IsIdentical(expected.Value()));
    CHECK(scene.GathersOnly("subtitles[2].text", "[Wind]"));
}

} // namespace dialogue_package_tests_file
