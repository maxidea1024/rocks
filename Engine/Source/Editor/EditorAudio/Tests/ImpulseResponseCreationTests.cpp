#include "../Private/ImpulseResponseCreation.h"
#include "SoundGraphEditorTestSupport.h"

#include <AssetRuntime/FilePackageBulkStore.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ImpulseResponse.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/MixBus.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Platform/Memory.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 사운드 클립으로 임펄스 응답을 만드는 시험이다(Docs/Design/AudioSystem 3.67.4절): 원본 형식마다
// 표본과 채널 순서가 같고, 하나면 이름을 짓게 하고 여럿이면 모두 만든다. 실패는 까닭을 알리고
// 파일을 남기지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace impulse_response_creation_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;

namespace {

constexpr uint64 SourceId = 4701;
constexpr uint64 EmptyId = 4702;
constexpr uint64 BusId = 4703;
constexpr StringView SourcePath = "/Game/Sounds/Hall";
constexpr StringView EmptyPath = "/Game/Sounds/Empty";
constexpr StringView BusPath = "/Game/Sounds/Bus";
constexpr uint32 ImpulseFrames = 4;
constexpr uint32 ImpulseRate = 44100;
constexpr float ImpulseTolerance = 1.0e-4f;
constexpr uint32 EditedRate = 48000;
constexpr StringView CreateFailed = "The impulse response could not be created";

// 이름 짓기와 보이기를 적어 두는 Asset Browser다.
class NamingBrowser final : public editor::AssetBrowsingProvider {
public:
    explicit NamingBrowser(Allocator& allocator) noexcept : folder(allocator), name(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        shown = assets.Size();
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&& args) noexcept override {
        if (busy) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        type = args.type;
        create = Move(args.create);
        auto kept = folder.TryAssign(args.folder);
        return kept ? name.TryAssign(args.name) : Move(kept);
    }

    String folder;
    String name;
    TypeId type{};
    editor::AssetCreator create;
    usize shown = 0;
    bool busy = false;
};

struct ImpulseScene : EditorScene {
    ImpulseScene(const char* projectTag, const char* engineTag) noexcept
        : EditorScene(projectTag, engineTag), creation(allocator), browser(allocator) {
        ready = ready &&
                creation.Register({.extensions = preview.extensions,
                                   .menus = menus,
                                   .notifications = preview.notifications},
                                  {}) &&
                browsing.AddProvider(browser, nullptr, "AssetBrowser");
    }

    ~ImpulseScene() noexcept {
        browsing.RemoveProvider(browser);
        creation.Release();
    }

    // 채널마다 다른 값이다: 짝수 채널은 양수, 홀수 채널은 음수이고 두 채널마다 4/8씩 커진다.
    static float SampleAt(uint32 channel, uint32 frame) noexcept {
        const float size = static_cast<float>(frame + channel / 2 * ImpulseFrames) / 8;
        return channel % 2 == 0 ? size : -size;
    }

    bool MakeSource(SoundSourceStorage format, uint32 channels = 2) noexcept {
        return preview.sounds.Make<SoundClip>(
            SourcePath, SourceId, [&](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
                return FillSource(clip, format, channels, ImpulseRate);
            });
    }

    bool FillSource(SoundClip& clip, SoundSourceStorage format, uint32 channels,
                    uint32 sampleRate) noexcept {
        Array<uint8> bytes(allocator);
        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 frame = 0; frame < ImpulseFrames; ++frame) {
                if (!AppendSample(bytes, format, SampleAt(channel, frame))) {
                    return false;
                }
            }
        }

        auto bulk = preview.sounds.Packages().StageBulk(FixedId(SourceId), Move(bytes));
        if (!bulk) {
            return false;
        }

        clip.source.format = format;
        clip.source.bulk = bulk.Value();
        clip.channelCount = channels;
        clip.sampleRate = sampleRate;
        clip.frameCount = ImpulseFrames;
        return true;
    }

    static bool AppendSample(Array<uint8>& bytes, SoundSourceStorage format, float value) noexcept {
        uint32 raw = 0;
        usize size = sizeof(float);
        if (format == SoundSourceStorage::Float32) {
            platform::MemoryCopy(&raw, &value, sizeof(raw));
        } else {
            const bool isShort = format == SoundSourceStorage::Int16;
            size = isShort ? 2 : 3;
            raw = static_cast<uint32>(static_cast<int32>(
                value * (isShort ? SoundSourceInt16FullScale : SoundSourceInt24FullScale)));
        }

        for (usize at = 0; at < size; ++at) {
            if (!bytes.TryPushBack(static_cast<uint8>(raw >> (at * 8)))) {
                return false;
            }
        }

        return true;
    }

    // 만든 에셋의 값과 표본이 원본과 같은지다.
    bool MatchesSource(AssetId id, uint32 channels = 2, uint32 sampleRate = ImpulseRate) noexcept {
        EditorPackageSet& packages = preview.sounds.Packages();
        auto opened = packages.Open(id);
        if (!opened) {
            return false;
        }

        const bool same = ReadsSource(packages, id, opened.Value(), channels, sampleRate);
        return packages.Close(id) && same;
    }

    editor::ImpulseResponseCreation creation;
    NamingBrowser browser;

private:
    bool ReadsSource(EditorPackageSet& packages, AssetId id, ObjectHandle package, uint32 channels,
                     uint32 sampleRate) noexcept {
        ObjectRegistry& registry = packages.Registry();
        auto object = registry.FindChild(packages.Access(), package, "");
        if (!object) {
            return false;
        }

        auto borrowed = registry.Resolve<ImpulseResponse>(packages.Access(), object.Value());
        if (!borrowed || !borrowed.Value().Get()) {
            return false;
        }

        const ImpulseResponse& impulse = *borrowed.Value().Get().Value();
        auto bytes = packages.Find(id)->store->ReadBulk(impulse.samples);
        if (!bytes || impulse.channelCount != channels || impulse.sampleRate != sampleRate ||
            impulse.frameCount != ImpulseFrames || impulse.trueStereo ||
            impulse.normalizationVolumeDb != DefaultImpulseNormalizationDb) {
            return false;
        }

        auto samples = ImpulseResponseSamples::TryDecode(allocator, channels, sampleRate,
                                                         ImpulseFrames, bytes.Value());
        if (!samples) {
            return false;
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            for (uint32 frame = 0; frame < ImpulseFrames; ++frame) {
                if (math::Abs(samples.Value()->Channel(channel)[frame] - SampleAt(channel, frame)) >
                    ImpulseTolerance) {
                    return false;
                }
            }
        }

        return true;
    }
};

void CheckStorage(const char* projectTag, const char* engineTag, SoundSourceStorage format,
                  uint32 channels = 2) noexcept {
    ImpulseScene scene(projectTag, engineTag);
    REQUIRE(scene.ready && scene.MakeSource(format, channels));
    auto made = scene.creation.Create(
        {.path = "/Game/Sounds/Made", .type = ObjectTypeIdOf<ImpulseResponse>()},
        FixedId(SourceId));
    REQUIRE(made);
    CHECK(scene.preview.sounds.Packages().Count() == 0 && scene.list->Count() == 0);
    CHECK(scene.MatchesSource(made.Value(), channels));
}

} // namespace

TEST(EditorAudio_ImpulseResponseKeepsSamples) {
    CheckStorage("impulse-int16", "impulse-int16-engine", SoundSourceStorage::Int16);
    CheckStorage("impulse-int24", "impulse-int24-engine", SoundSourceStorage::Int24);
    CheckStorage("impulse-float", "impulse-float-engine", SoundSourceStorage::Float32);
    CheckStorage("impulse-quad", "impulse-quad-engine", SoundSourceStorage::Float32, 4);
}

// 저장하지 않은 편집이 있는 클립은 편집한 값으로 만든다. 클립은 열린 채 저장하지 않은 상태로
// 남는다.
TEST(EditorAudio_ImpulseResponseOfAnUnsavedClip) {
    ImpulseScene scene("impulse-unsaved", "impulse-unsaved-engine");
    REQUIRE(scene.ready && scene.MakeSource(SoundSourceStorage::Int16));
    EditorPackageSet& packages = scene.preview.sounds.Packages();
    REQUIRE(packages.Open(FixedId(SourceId)));
    REQUIRE(scene.preview.sounds.Write<SoundClip>(
        SourceId, [&](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
            return scene.FillSource(clip, SoundSourceStorage::Float32, 4, EditedRate);
        }));
    auto made = scene.creation.Create(
        {.path = "/Game/Sounds/Made", .type = ObjectTypeIdOf<ImpulseResponse>()},
        FixedId(SourceId));
    REQUIRE(made);
    const EditorPackageInfo* clip = packages.Find(FixedId(SourceId));
    CHECK(packages.Count() == 1 && clip != nullptr && clip->dirty);
    CHECK(scene.MatchesSource(made.Value(), 4, EditedRate));
}

// 하나를 고르면 브라우저에서 이름을 짓고, 확정한 경로에 만든다. 이름이 차 있으면 번호를 붙인다.
TEST(EditorAudio_ImpulseResponseIsNamedInTheBrowser) {
    ImpulseScene scene("impulse-name", "impulse-name-engine");
    REQUIRE(scene.ready && scene.MakeSource(SoundSourceStorage::Float32));
    const AssetId clips[] = {FixedId(SourceId)};
    scene.creation.CreateFrom(clips, &scene.browsing);
    CHECK(scene.browser.folder.View() == "/Game/Sounds" && scene.browser.name.View() == "Hall_IR");
    CHECK(scene.browser.type == ObjectTypeIdOf<ImpulseResponse>());
    REQUIRE(scene.browser.create.IsBound());
    auto made = scene.browser.create.Execute(
        {.path = "/Game/Sounds/Hall_IR", .type = ObjectTypeIdOf<ImpulseResponse>()});
    REQUIRE(made);
    CHECK(scene.MatchesSource(made.Value()));

    scene.creation.CreateFrom(clips, &scene.browsing);
    CHECK(scene.browser.name.View() == "Hall_IR1");
    CHECK(scene.list->Count() == 0 && scene.browser.shown == 0);

    // 다른 이름을 짓는 중이면 까닭을 알린다.
    scene.browser.busy = true;
    scene.creation.CreateFrom(clips, &scene.browsing);
    CHECK(scene.list->Count() == 1 && scene.NoticeIs(0, CreateFailed, "Busy"));

    // 이름을 짓는 동안 모듈이 등록을 풀었으면 만들지 않는다. 알릴 곳도 없다.
    scene.creation.Release();
    CHECK(scene.browser.create
              .Execute({.path = "/Game/Sounds/Late", .type = ObjectTypeIdOf<ImpulseResponse>()})
              .Error() == ErrorCode::Cancelled);
    CHECK(scene.preview.sounds.scene.Entry("/Game/Sounds/Late") == nullptr);
    CHECK(scene.list->Count() == 1);
}

// 여럿을 고르면 바로 만들고 만든 것만 보인다. 만들지 못한 것은 하나씩 알린다.
TEST(EditorAudio_ImpulseResponsesFromManyClips) {
    ImpulseScene scene("impulse-many", "impulse-many-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.MakeSource(SoundSourceStorage::Int16) &&
            sounds.MakeClip(ClickPath, ClickId, ClickFrames) &&
            sounds.Make<SoundClip>(EmptyPath, EmptyId, [](auto&&...) noexcept { return true; }));

    // 열려 있던 클립은 그대로 열려 있다.
    REQUIRE(sounds.Packages().Open(FixedId(ClickId)));
    const AssetId clips[] = {FixedId(SourceId), FixedId(EmptyId), FixedId(ClickId)};
    scene.creation.CreateFrom(clips, &scene.browsing);
    CHECK(scene.browser.shown == 2 && !scene.browser.create.IsBound());
    CHECK(scene.list->Count() == 1 &&
          scene.NoticeIs(0, CreateFailed, "The sound clip has no source audio."));
    CHECK(sounds.Packages().Count() == 1 && sounds.Packages().Find(FixedId(ClickId)) != nullptr);
    CHECK(sounds.scene.Entry("/Game/Sounds/Hall_IR") != nullptr);
    CHECK(sounds.scene.Entry("/Game/Sounds/Click_IR") != nullptr);
    CHECK(sounds.scene.Entry("/Game/Sounds/Empty_IR") == nullptr);
}

TEST(EditorAudio_ImpulseResponseFailures) {
    ImpulseScene scene("impulse-fail", "impulse-fail-engine");
    REQUIRE(
        scene.ready && scene.MakeSource(SoundSourceStorage::Float32) &&
        scene.preview.sounds.Make<MixBus>(BusPath, BusId, [](auto&&...) noexcept { return true; }));
    const TypeId type = ObjectTypeIdOf<ImpulseResponse>();
    CHECK(
        scene.creation.Create({.path = "/Game/Sounds/Bad", .type = type}, FixedId(BusId)).Error() ==
        ErrorCode::TypeMismatch);
    CHECK(scene.NoticeIs(0, CreateFailed, "TypeMismatch"));

    // 만들 수 없는 자리의 알림은 다른 오디오 에셋과 같다.
    CHECK(scene.creation.Create({.path = "/Engine/Sounds/Bad", .type = type}, FixedId(SourceId))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.NoticeIs(1, "/Engine/Sounds/Bad could not be created", "InvalidArgument"));

    // 이름을 그대로 쓰라고 했는데 차 있으면 다른 이름으로 만들지 않는다.
    CHECK(scene.creation
              .Create({.path = SourcePath, .type = type, .choice = editor::AssetNameChoice::Exact},
                      FixedId(SourceId))
              .Error() == ErrorCode::AlreadyExists);
    CHECK(scene.NoticeIs(2, "/Game/Sounds/Hall could not be created", "AlreadyExists"));
    CHECK(scene.preview.sounds.scene.Entry("/Game/Sounds/Hall1") == nullptr);

    scene.preview.extensions.AttachAssetSession(nullptr);
    CHECK(scene.creation.Create({.path = "/Game/Sounds/Bad", .type = type}, FixedId(SourceId))
              .Error() == ErrorCode::NotReady);
    CHECK(scene.list->Count() == 4 && scene.NoticeIs(3, CreateFailed, "NotReady"));
    scene.preview.extensions.AttachAssetSession(&scene.preview.sounds.scene.session);
    CHECK(scene.preview.sounds.Packages().Count() == 0);
    CHECK(scene.preview.sounds.scene.Entry("/Game/Sounds/Bad") == nullptr);
}

// 메뉴의 줄이 고른 클립으로 만들기를 시작한다. 에셋 문맥이 없으면 NotFound다.
TEST(EditorAudio_ImpulseResponseMenuRow) {
    ImpulseScene scene("impulse-menu", "impulse-menu-engine");
    REQUIRE(scene.ready && scene.MakeSource(SoundSourceStorage::Int16));
    CHECK(scene.creation
              .Register({.extensions = scene.preview.extensions,
                         .menus = scene.menus,
                         .notifications = scene.preview.notifications},
                        {})
              .Error() == ErrorCode::AlreadyExists);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(anchor && scene.root->TryAddSlot(anchor.Value(), 0) && scene.Paint());
    auto context = ui::MenuContext::ForElement(
        scene.allocator, *scene.root, SharedPtr<ui::TextShaper>(scene.shaper), *anchor.Value());
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), anchor.Value().Get());
    CHECK(scene.creation.FillMenu(menu, {}).Error() == ErrorCode::NotFound);

    const AssetId clips[] = {FixedId(SourceId)};
    editor::AssetContextMenuContext assets;
    assets.assets = clips;
    assets.browsing = &scene.browsing;
    editor::MenuFillContext fill;
    REQUIRE(fill.Add(assets) && scene.creation.FillMenu(menu, fill));
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    ui::MenuRow* row = nullptr;
    for (usize at = 0; at < panel.Value()->ChildCount(); ++at) {
        auto* child = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(at));
        row = child != nullptr ? child : row;
    }

    REQUIRE(row != nullptr);
    CHECK(row->LabelText() == "Create Impulse Response" && row->IsEnabled());
    row->Invoke();
    CHECK(scene.browser.name.View() == "Hall_IR" && scene.browser.create.IsBound());
}

} // namespace impulse_response_creation_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
