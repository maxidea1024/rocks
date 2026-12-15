#include <ScriptGame/ScriptGameSubsystem.h>

#include <Core/App/ProcessCommandLine.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptAudio/ScriptAudioBridge.h>
#include <ScriptInput/ScriptInputBridge.h>
#include <ScriptPrefab/ScriptPrefabBridge.h>
#include "ScriptGameLog.h"
#include "ScriptGameSettings.h"

// 게임 계층 스크립트 session 소유자다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D1·
// e-D5–e-D9).
namespace rocks {

namespace {

// 기본 목록 경로의 실행 파일 폴더 기준 상대 경로다(e-D5 — 게임 출력 `<out>/bin/<Game>.exe`와
// `<out>/Sparks/Program.sparkprogram.json`).
constexpr StringView DefaultProgramFromExecutable = "../Sparks/Program.sparkprogram.json";

// 실패 사유 한 줄의 inline 크기다.
constexpr usize ReasonInlineBytes = 256;

} // namespace

EngineSubsystemType ScriptGameSubsystem::Type() noexcept {
    static const SubsystemKey optional[] = {SubsystemKeyOf<EngineAssetsSubsystem>(),
                                            SubsystemKeyOf<AudioEngineSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<ScriptGameSubsystem>();
    type.name = "ScriptGame";
    type.optionalDependencies = optional;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<ScriptGameSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

ScriptGameSubsystem::ScriptGameSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), programs_(allocator), session_(allocator), programFile_(allocator) {
}

ScriptGameSubsystem::~ScriptGameSubsystem() = default;

Result<void> ScriptGameSubsystem::ResolveProgramFile(StringView configured) noexcept {
    programFile_.Clear();
    if (!configured.IsEmpty()) {
        return programFile_.TryAssign(configured);
    }

    // 진입점(Launch)이 캡처한 실행 파일 경로다.
    if (!ProcessCommandLine::IsCaptured()) {
        Log::Error(LogScriptGame,
                   "Sparks program location is unknown: script.program_file is empty and the "
                   "executable path was not captured");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto folder = Path::Parent(ProcessCommandLine::Get().ExecutablePath());
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    auto joined = Path::Join(allocator_, folder.Value(), DefaultProgramFromExecutable);
    if (!joined) {
        return Result<void>::Failure(joined.Error());
    }

    programFile_ = Move(joined.Value());
    return Result<void>::Success();
}

Result<const ScriptProgram*> ScriptGameSubsystem::Keep(UniquePtr<ScriptProgram> program) noexcept {
    const ScriptProgram* pointer = program.Get();
    if (auto kept = programs_.TryPushBack(Move(program)); !kept) {
        return Result<const ScriptProgram*>::Failure(kept.Error());
    }

    return Result<const ScriptProgram*>::Success(pointer);
}

Result<void> ScriptGameSubsystem::Initialize(Engine& engine) noexcept {
    // `script.program_file`은 엔진 설정 문맥의 부팅 값이다(EngineAssets와 같다 — 문맥 없는 Engine은
    // 프로그램 위치를 알 수 없다).
    if (engine.Settings() == nullptr) {
        Log::Error(LogScriptGame, "ScriptGame requires an engine config context");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView configured = script_game_detail::ProgramFileVar.Get();
    if (auto resolved = ResolveProgramFile(configured); !resolved) {
        return resolved;
    }

    // 프로그램(e-D6): 기본 경로에 목록이 없으면 빈 프로그램이다.
    StringBuilder<ReasonInlineBytes> reason(allocator_);
    auto loaded = ScriptProgram::Load(platform::PhysicalFileSystem(), programFile_.View(), reason);
    UniquePtr<ScriptProgram> program;
    if (loaded) {
        program = Move(loaded.Value());
    } else if (loaded.Error() == ErrorCode::NotFound && configured.IsEmpty()) {
        // Load의 NotFound는 목록 없음뿐이다(모듈 파일 없음은 Busy — 섞인 읽기).
        Log::Info(LogScriptGame, "Sparks: no program at {Path}; the script session has no modules",
                  programFile_.View());
        auto empty = UniquePtr<ScriptProgram>::TryMake(allocator_);
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        program = Move(empty.Value());
    } else {
        Log::Error(LogScriptGame, "Sparks program could not be loaded ({Error}): {Reason}",
                   ErrorCodeName(loaded.Error()), reason.View());
        return Result<void>::Failure(loaded.Error());
    }

    auto kept = Keep(Move(program));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    current_ = kept.Value();

    // bridge(e-D6): 에셋 bridge가 먼저다(각 bridge 계약). 에셋 Subsystem이 없으면 에셋 bridge가
    // 그 사유로 에셋 리터럴을 거부한다.
    AssetManager* manager = nullptr;
    if (EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>()) {
        manager = &assets->Manager();
    }

    auto assets = UniquePtr<ScriptAssetBridge>::TryMake(allocator_, manager);
    if (!assets) {
        return Result<void>::Failure(assets.Error());
    }

    assets_ = Move(assets.Value());
    auto input = UniquePtr<ScriptInputBridge>::TryMake(allocator_, ScriptInputBridge::WindowActions,
                                                       assets_.Get());
    auto audio = UniquePtr<ScriptAudioBridge>::TryMake(allocator_, *assets_);
    auto prefab = UniquePtr<ScriptPrefabBridge>::TryMake(allocator_, *assets_);
    if (!input || !audio || !prefab) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    input_ = Move(input.Value());
    audio_ = Move(audio.Value());
    prefab_ = Move(prefab.Value());
    const ScriptSessionExtension extensions[] = {assets_->Extension(), input_->Extension(),
                                                 audio_->Extension(), prefab_->Extension()};
    for (const ScriptSessionExtension& extension : extensions) {
        if (auto added = session_.AddExtension(extension); !added) {
            return added;
        }
    }

    // 모듈(e-D6·e-D8): 묶음 순이다. 묶이지 않은 session이라 목록에만 넣고 첫 BindWorld가 등록한다.
    for (usize group = 0; group < current_->GroupCount(); ++group) {
        reason.Clear();
        if (auto added = session_.AddModules(current_->Group(group), reason); !added) {
            Log::Error(LogScriptGame,
                       "Sparks program {Path} could not be added ({Error}): {Reason}",
                       programFile_.View(), ErrorCodeName(added.Error()), reason.View());
            return added;
        }
    }

    return Result<void>::Success();
}

void ScriptGameSubsystem::OnFrameEnd(Engine&) noexcept {
    // 대기 요청이 풀렸으면(적용·거부 — 요청 칸은 하나이고 이 Subsystem만 채운다) 세대를 옮긴다.
    if (pending_ != nullptr && !session_.ReloadPending()) {
        if (session_.LastReload().error == ErrorCode::None) {
            current_ = pending_;
        }

        pending_ = nullptr;
    }

    // 현재·대기 밖의 세대는 runtime이 옛 bytecode를 놓은 뒤 한꺼번에 놓는다(e-D9 S4).
    const usize held = (current_ != nullptr ? 1 : 0) + (pending_ != nullptr ? 1 : 0);
    if (programs_.Size() <= held || session_.HoldsReplacedBytecode()) {
        return;
    }

    for (usize index = programs_.Size(); index > 0; --index) {
        const ScriptProgram* program = programs_[index - 1].Get();
        if (program != current_ && program != pending_) {
            static_cast<void>(programs_.TryRemoveAt(index - 1)); // 줄이기는 실패하지 않는다
        }
    }
}

void ScriptGameSubsystem::OnWorldDestroyed(Engine&, World& world) noexcept {
    if (session_.BoundWorld() != &world) {
        return;
    }

    // World는 Shutdown을 마쳤다(Destroyed) — 풀기 실패는 수명 계약 위반이다(묶인 World 포인터가
    // 매달린다).
    if (auto ended = session_.EndWorld(world, ScriptWorldEnd::Travel); !ended) {
        Log::Fatal(LogScriptGame,
                   "The script session could not leave World {World} after it was destroyed "
                   "({Error})",
                   world.Name(), ErrorCodeName(ended.Error()));
    }
}

void ScriptGameSubsystem::Deinitialize(Engine&) noexcept {
    // 남은 Sparks 객체는 엔진 수명 소유자의 계약 위반이다(World·GameInstance는 이미 끝났다).
    // 등록이 runtime 함수표를 가리키므로 session을 소멸할 수 없다.
    if (auto closed = session_.Close(); !closed) {
        Log::Fatal(LogScriptGame,
                   "The script session could not be closed at engine shutdown ({Error}); an "
                   "engine-lifetime owner still holds Sparks objects and must release them before "
                   "the engine shuts down",
                   ErrorCodeName(closed.Error()));
    }
}

Span<const SubsystemKey> ScriptGameSubsystem::OuterObjectKeys() const noexcept {
    static const SubsystemKey keys[] = {SubsystemKeyOf<ScriptSession>()};
    return keys;
}

void* ScriptGameSubsystem::FindOuterObject(SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptSession>() ? &session_ : nullptr;
}

Result<void> ScriptGameSubsystem::ReloadProgram() noexcept {
    if (current_ == nullptr) {
        Log::Error(LogScriptGame,
                   "ScriptGameSubsystem::ReloadProgram was called before the subsystem was "
                   "initialized");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    StringBuilder<ReasonInlineBytes> reason(allocator_);
    auto loaded = ScriptProgram::Load(platform::PhysicalFileSystem(), programFile_.View(), reason);
    if (!loaded) {
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested ({Error}): {Reason}; the current "
                     "program stays",
                     ErrorCodeName(loaded.Error()), reason.View());
        return Result<void>::Failure(loaded.Error());
    }

    // session reload는 빈 프로그램을 받지 않는다(모든 모듈 빼기는 session을 다시 열어야 한다).
    if (loaded.Value()->ModuleCount() == 0) {
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested: {Path} has no modules; restart the "
                     "game to unload every Sparks module",
                     programFile_.View());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 바뀌지 않은 모듈은 runtime이 지금 객체를 계속 쓰므로 그 객체를 새 세대에 둔다(리뷰 M1).
    if (auto shared = loaded.Value()->ShareUnchangedModules(*current_); !shared) {
        return shared;
    }

    auto kept = Keep(Move(loaded.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    if (auto requested =
            session_.RequestReload(kept.Value()->Modules(), sparks::VmReloadExecutions::Cancel);
        !requested) {
        static_cast<void>(programs_.TryRemoveAt(programs_.Size() - 1)); // 방금 넣은 세대
        return requested;
    }

    pending_ = kept.Value();
    return Result<void>::Success();
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptGameSubsystem)
