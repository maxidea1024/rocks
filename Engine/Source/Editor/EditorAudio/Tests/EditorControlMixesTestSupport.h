#pragma once

#include "../Private/EditorControlMixes.h"
#include "../Private/TryoutAudio.h"
#include "SoundGraphEditorTestSupport.h"

#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlLfo.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EditorFramework/Shell/ShellTryoutSession.h>
#include <Object/PropertyPath.h>

// 컨트롤 믹스 미리듣기의 시험 장면이다(Docs/Design/AudioSystem 3.60c.4절). 셸 편집 기반과
// 미리듣기, 그리고 시험이 직접 돌리는 Tryout 엔진이 있다. 장치는 Null Manual이라 시간을 기다리지
// 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::control_mix_test {

using namespace rocks::sound_graph_editor_test;

inline constexpr uint64 LfoId = 3640;
inline constexpr uint64 BusId = 3641;
inline constexpr uint64 MixId = 3642;
inline constexpr uint64 OtherMixId = 3643;
inline constexpr StringView LfoPath = "/Game/Sounds/Lfo";
inline constexpr StringView BusPath = "/Game/Sounds/Bus";
inline constexpr StringView MixPath = "/Game/Sounds/Mix";
inline constexpr StringView OtherMixPath = "/Game/Sounds/OtherMix";
inline constexpr float MixValue = 0.5f;
inline constexpr float MixFadeSeconds = 0.1f;
// attack과 release가 모두 지나는 프레임 수다(프레임마다 PumpFrames를 렌더한다).
inline constexpr uint32 FadeFrames = 16;
inline constexpr float ValueTolerance = 1e-4f;

// 시험이 돌리는 Tryout이다. 세션 알림은 등록된 확장으로 보낸다. 플레이어가 둘일 때는 Start를 한 번
// 더 부르지 않고 StartSecond를 부른다.
class TestTryout final : public editor::ShellTryoutHost {
public:
    explicit TestTryout(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    bool Start(const editor::ShellExtensions& extensions) noexcept {
        return StartGame(extensions, engine_);
    }

    // 둘째 플레이어의 게임이다. Start 뒤에 부른다.
    bool StartSecond(const editor::ShellExtensions& extensions) noexcept {
        return StartGame(extensions, second_);
    }

    // 도는 게임을 모두 끝낸다.
    bool Stop(const editor::ShellExtensions& extensions) noexcept {
        const bool first = StopGame(extensions, engine_);
        return StopGame(extensions, second_) && first;
    }

    void Frame() noexcept {
        Engine* const engines[] = {engine_.Get(), second_.Get()};
        for (Engine* const engine : engines) {
            if (engine != nullptr) {
                (void)engine->RunFrame();
                engine_audio_test::PumpDevice(engine->GetSubsystem<AudioEngineSubsystem>(),
                                              engine_audio_test::PumpFrames);
            }
        }
    }

    AudioEngineSubsystem* Audio() const noexcept {
        return engine_ ? engine_->GetSubsystem<AudioEngineSubsystem>() : nullptr;
    }

    AudioEngineSubsystem* SecondAudio() const noexcept {
        return second_ ? second_->GetSubsystem<AudioEngineSubsystem>() : nullptr;
    }

    Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept override {
        if (busy) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (!engine_) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        run.Execute(*engine_);
        return Result<void>::Success();
    }

    Result<void> RunInEverySession(
        const Delegate<void(Engine&, const editor::ShellTryoutSession&)>& run) noexcept override {
        const int32 count = second_ ? 2 : 1;
        Result<void> first = RunInSession(
            Delegate<void(Engine&)>::CreateLambda([&run, count](Engine& engine) noexcept {
                run.Execute(engine, {.id = 1, .player = 0, .playerCount = count});
            }));
        if (first && second_) {
            run.Execute(*second_, {.id = 2, .player = 1, .playerCount = count});
        }

        return first;
    }

    bool EndSessionOf(uint64) noexcept override {
        return true;
    }

    // 셸이 세션 안의 다른 일을 하는 중인 것처럼 한다.
    bool busy = false;

private:
    bool StartGame(const editor::ShellExtensions& extensions, UniquePtr<Engine>& game) noexcept {
        auto made = UniquePtr<Engine>::TryMake(allocator_, allocator_);
        if (!made) {
            return false;
        }

        subsystems_[0] = AudioEngineSubsystemType();
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.subsystems = Span<const EngineSubsystemType>(subsystems_, 1);
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        if (!made.Value()->Initialize(config)) {
            return false;
        }

        game = Move(made.Value());
        return Notify(extensions, *game, true);
    }

    bool StopGame(const editor::ShellExtensions& extensions, UniquePtr<Engine>& game) noexcept {
        if (!game) {
            return true;
        }

        const bool told = Notify(extensions, *game, false);
        const bool stopped = game->Shutdown().IsOk();
        game.Reset();
        return told && stopped;
    }

    bool Notify(const editor::ShellExtensions& extensions, Engine& engine, bool started) noexcept {
        if (extensions.TryoutExtensionCount() != 1) {
            return false;
        }

        const SharedPtr<const editor::TryoutExtension> extension =
            extensions.FindTryoutExtension(extensions.TryoutExtensionHandleAt(0));
        (started ? extension->started : extension->ending).Execute(engine);
        return true;
    }

    Allocator& allocator_;
    EngineSubsystemType subsystems_[1]{};
    UniquePtr<Engine> engine_;
    UniquePtr<Engine> second_;
};

// 저장된 LFO(bypass) → 버스 → 믹스 둘(목표 MixValue)이 있는 장면이다.
struct MixScene : EditorScene {
    MixScene(const char* projectTag, const char* engineTag) noexcept
        : EditorScene(projectTag, engineTag), tryout(allocator), mixes(allocator) {
        preview.extensions.AttachTryout(&tryout);
        mixes.Attach({.extensions = preview.extensions,
                      .notifications = preview.notifications,
                      .player = preview.player,
                      .tryout = tryoutAudio});
        made = ready && tryoutAudio.Register(preview.extensions, {}).IsOk() && MakeAssets();
    }

    ~MixScene() noexcept {
        mixes.Detach();
        CHECK(tryout.Stop(preview.extensions));
        tryoutAudio.Release();
        preview.extensions.AttachTryout(nullptr);
        preview.player.Detach();
    }

    EditorPackageSet& Packages() noexcept {
        return preview.sounds.Packages();
    }

    // mix에 bus로 가는 단계 하나를 더한다.
    bool AddStage(ObjectRegistry& objects, const ObjectAccessContext& access, ObjectHandle handle,
                  ControlMix& mix) noexcept {
        auto index = objects.AddElement(access, handle, mix.stages);
        if (!index) {
            return false;
        }

        ControlMixStage& stage = mix.stages[index.Value()];
        stage.value = MixValue;
        stage.attackTime = MixFadeSeconds;
        stage.releaseTime = MixFadeSeconds;
        return objects
            .SetElementReference(access, handle, mix.stages, index.Value(), stage.bus,
                                 RepresentativeOf(Packages(), BusId))
            .IsOk();
    }

    bool MakeMix(StringView path, uint64 id) noexcept {
        return Packages().Open(FixedId(BusId)).IsOk() &&
               preview.sounds.Make<ControlMix>(
                   path, id,
                   [&](ObjectRegistry& objects, ObjectHandle handle, ControlMix& mix) noexcept {
                       return AddStage(objects, objects.OwnerAccess(), handle, mix);
                   }) &&
               preview.sounds.CloseAll();
    }

    bool MakeAssets() noexcept {
        SoundScene& sounds = preview.sounds;
        return sounds.Make<ControlLfo>(LfoPath, LfoId,
                                       [](ObjectRegistry&, ObjectHandle, ControlLfo& lfo) noexcept {
                                           lfo.shape = LfoShape::UpSaw;
                                           lfo.frequency = 1.0f;
                                           lfo.bypass = true;
                                           return true;
                                       }) &&
               Packages().Open(FixedId(LfoId)).IsOk() &&
               sounds.Make<ControlBus>(
                   BusPath, BusId,
                   [&](ObjectRegistry& objects, ObjectHandle handle, ControlBus& bus) noexcept {
                       return objects
                           .AddReference(objects.OwnerAccess(), handle, bus.generators,
                                         RepresentativeOf(Packages(), LfoId))
                           .IsOk();
                   }) &&
               sounds.CloseAll() && MakeMix(MixPath, MixId) && MakeMix(OtherMixPath, OtherMixId);
    }

    // id 문서의 field를 편집기처럼 명령으로 고친다. fill은 바꾼 값을 쓴다.
    template <class T, class Fill>
    bool Edit(uint64 id, StringView field, const Fill& fill) noexcept {
        if (Packages().Find(FixedId(id)) == nullptr && !Packages().Open(FixedId(id))) {
            return false;
        }

        auto document = editing.OpenDocument(FixedId(id));
        if (!document) {
            return false;
        }

        ObjectRegistry& objects = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        const ObjectHandle target = RepresentativeOf(Packages(), id);
        PropertyPathBuffer path;
        if (!ParsePropertyPath(objects, access, target, field, path)) {
            return false;
        }

        const Guid fields[] = {path.View().steps[0].fieldId};
        const ObjectHandle targets[] = {target};
        const auto apply = [&](ObjectHandle handle, uint32) noexcept -> Result<bool> {
            auto borrowed = objects.ResolveForWrite<T>(access, handle);
            if (!borrowed) {
                return Result<bool>::Failure(borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            return value && fill(objects, access, handle, *value.Value())
                       ? Result<bool>::Success(true)
                       : Result<bool>::Failure(ErrorCode::InvalidArgument);
        };
        return edits
            .EditFields(HeaderOf(*document.Value()), targets, fields,
                        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(apply))
            .IsSuccess();
    }

    bool SetStageValue(float value) noexcept {
        return Edit<ControlMix>(MixId, "stages",
                                [value](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                        ControlMix& mix) noexcept {
                                    mix.stages[0].value = value;
                                    return true;
                                });
    }

    bool SetLfoBypass(bool bypass) noexcept {
        return Edit<ControlLfo>(LfoId, "bypass",
                                [bypass](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                         ControlLfo& lfo) noexcept {
                                    lfo.bypass = bypass;
                                    return true;
                                });
    }

    bool Undo(uint64 id) noexcept {
        auto document = editing.OpenDocument(FixedId(id));
        return document && edits.Undo(HeaderOf(*document.Value())).IsSuccess();
    }

    editor::CommandHeader HeaderOf(const editor::AssetDocument& document) noexcept {
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = document.Id();
        header.expectedRevision = editor::AnyRevision;
        return header;
    }

    // 셸 프레임이다: 믹스, 재생기, 장치 순서다.
    void Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            mixes.Tick();
            preview.Frame();
            tryout.Frame();
        }
    }

    // 엔진에서 버스가 value인지다. audio가 null이거나 버스가 없으면 거짓이다.
    static bool BusIs(const AudioEngineSubsystem* audio, float value) noexcept {
        const Optional<float> now = BusValue(audio);
        return now && math::Abs(now.Value() - value) < ValueTolerance;
    }

    static Optional<float> BusValue(const AudioEngineSubsystem* audio) noexcept {
        return audio != nullptr ? audio->ControlValue(AudioObjectKey(FixedId(BusId)))
                                : Optional<float>();
    }

    AudioEngineSubsystem* Preview() noexcept {
        return preview.player.Audio();
    }

    TestTryout tryout;
    editor::TryoutAudio tryoutAudio;
    editor::EditorControlMixes mixes;
    uint64 requests = 0;
    bool made = false;
};

} // namespace rocks::control_mix_test

#endif // ROCKS_WITH_EDITOR_DATA
