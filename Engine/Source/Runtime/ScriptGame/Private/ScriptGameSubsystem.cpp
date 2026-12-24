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
#include <SaveGame/SaveGameSubsystem.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include "ScriptGameLog.h"
#include "ScriptGameSettings.h"

// 게임 계층 스크립트 session 소유자다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D1·
// e-D5–e-D9).
namespace rocks {

namespace {

// 기본 목록 경로의 실행 파일 폴더 기준 상대 경로다(e-D5 — 게임 출력 `<out>/bin/<Game>.exe`와
// `<out>/Sparks/Program.sparkprogram.json`).
constexpr StringView DefaultProgramFromExecutable = "../Sparks/Program.sparkprogram.json";

} // namespace

EngineSubsystemType ScriptGameSubsystem::Type() noexcept {
    static const SubsystemKey optional[] = {
        SubsystemKeyOf<EngineAssetsSubsystem>(), SubsystemKeyOf<AudioEngineSubsystem>(),
        SubsystemKeyOf<SaveGameSubsystem>(), SubsystemKeyOf<WorldSaveEngineSubsystem>()};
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
    : allocator_(allocator), host_(allocator) {
}

ScriptGameSubsystem::~ScriptGameSubsystem() = default;

Result<String> ScriptGameSubsystem::ResolveProgramFile(StringView configured) noexcept {
    String path(allocator_);
    if (!configured.IsEmpty()) {
        if (auto assigned = path.TryAssign(configured); !assigned) {
            return Result<String>::Failure(assigned.Error());
        }

        return Result<String>::Success(Move(path));
    }

    // 진입점(Launch)이 캡처한 실행 파일 경로다.
    if (!ProcessCommandLine::IsCaptured()) {
        Log::Error(LogScriptGame,
                   "Sparks program location is unknown: script.program_file is empty and the "
                   "executable path was not captured");
        return Result<String>::Failure(ErrorCode::InvalidArgument);
    }

    auto folder = Path::Parent(ProcessCommandLine::Get().ExecutablePath());
    if (!folder) {
        return Result<String>::Failure(folder.Error());
    }

    return Path::Join(allocator_, folder.Value(), DefaultProgramFromExecutable);
}

Result<void> ScriptGameSubsystem::Initialize(Engine& engine) noexcept {
    // `script.program_file`은 엔진 설정 문맥의 부팅 값이다(EngineAssets와 같다 — 문맥 없는 Engine은
    // 프로그램 위치를 알 수 없다).
    if (engine.Settings() == nullptr) {
        Log::Error(LogScriptGame, "ScriptGame requires an engine config context");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView configured = script_game_detail::ProgramFileVar.Get();
    auto resolved = ResolveProgramFile(configured);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    // bridge(e-D6): 에셋 Subsystem이 없으면 에셋 bridge가 그 사유로 에셋 리터럴을 거부한다. 입력
    // 사전은 창 방식이다(e-D3).
    ScriptProgramBridges bridges;
    if (EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>()) {
        bridges.assets = &assets->Manager();
    }

    // 없으면 저장 함수는 실패하는 요청을 준다(SaveGame SV-D22).
    bridges.saves = engine.GetSubsystem<SaveGameSubsystem>();
    bridges.worldSaves = engine.GetSubsystem<WorldSaveEngineSubsystem>();
    bridges.windowActions = true;
    // 프로그램(e-D6): 기본 경로에 목록이 없으면 빈 프로그램이고, 설정한 경로에 없으면 실패다.
    if (auto opened = host_.Open(resolved.Value().View(), bridges,
                                 configured.IsEmpty() ? ScriptProgramMissing::Empty
                                                      : ScriptProgramMissing::Fail);
        !opened) {
        return opened;
    }

    // 이 실행 파일이 돌릴 코드를 뺀 프로그램은 시작하지 않는다(SparksLanguage 14.7절).
    const sparks::CodeStrip strip = host_.CurrentProgram()->Strip();
    if (!sparks::CodeStripRuns(strip, ROCKS_WITH_SERVER_CODE != 0, ROCKS_WITH_CLIENT_CODE != 0)) {
        Log::Error(LogScriptGame,
                   "Sparks program {Path} was built without {Side} code, which this executable "
                   "runs; build the game target of this executable again",
                   resolved.Value().View(), sparks::CodeStripName(strip));
        // 묶인 World가 없으므로 닫기는 등록을 되돌릴 뿐이다.
        static_cast<void>(host_.Close());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

void ScriptGameSubsystem::OnFrameEnd(Engine&) noexcept {
    // 대기 요청이 풀렸으면 세대를 옮기고 옛 세대를 놓는다(e-D9 S4 — host 규칙).
    host_.Collect();
}

void ScriptGameSubsystem::OnWorldDestroyed(Engine&, World& world) noexcept {
    ScriptSession& session = host_.Session();
    if (session.BoundWorld() != &world) {
        return;
    }

    // World는 Shutdown을 마쳤다(Destroyed) — 풀기 실패는 수명 계약 위반이다(묶인 World 포인터가
    // 매달린다).
    if (auto ended = session.EndWorld(world, ScriptWorldEnd::Travel); !ended) {
        Log::Fatal(LogScriptGame,
                   "The script session could not leave World {World} after it was destroyed "
                   "({Error})",
                   world.Name(), ErrorCodeName(ended.Error()));
    }
}

void ScriptGameSubsystem::Deinitialize(Engine&) noexcept {
    // 남은 Sparks 객체는 엔진 수명 소유자의 계약 위반이다(World·GameInstance는 이미 끝났다).
    // 등록이 runtime 함수표를 가리키므로 session을 소멸할 수 없다.
    if (auto closed = host_.Close(); !closed) {
        Log::Fatal(LogScriptGame,
                   "The script session could not be closed at engine shutdown ({Error}); an "
                   "engine-lifetime owner still holds Sparks objects and must release them before "
                   "the engine shuts down",
                   ErrorCodeName(closed.Error()));
    }
}

Span<const SubsystemKey> ScriptGameSubsystem::OuterObjectKeys() const noexcept {
    static const SubsystemKey keys[] = {SubsystemKeyOf<ScriptSession>(),
                                        SubsystemKeyOf<ScriptProgramHost>()};
    return keys;
}

void* ScriptGameSubsystem::FindOuterObject(SubsystemKey key) noexcept {
    // host 키는 임시 Registry binder가 찾는다(32.129절 b2-D2 — Tryout 합류).
    if (key == SubsystemKeyOf<ScriptProgramHost>()) {
        return &host_;
    }

    return key == SubsystemKeyOf<ScriptSession>() ? &host_.Session() : nullptr;
}

Result<void> ScriptGameSubsystem::ReloadProgram() noexcept {
    if (!host_.IsOpen()) {
        Log::Error(LogScriptGame,
                   "ScriptGameSubsystem::ReloadProgram was called before the subsystem was "
                   "initialized");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return host_.ReloadProgram();
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptGameSubsystem)
