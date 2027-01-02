#include <ScriptGame/ScriptGameSubsystem.h>

#include <Base/Compiler.h>
#include <Core/App/ProcessCommandLine.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/EngineBlockingSection.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include "ScriptGameLog.h"
#include "ScriptGameSettings.h"
#include "ScriptDirectorAssets.h"
#include "ScriptHeldAssets.h"
#include "ScriptProgramClasses.h"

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
    : allocator_(allocator), host_(allocator), heldClasses_(allocator) {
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

    // 진입점(Launch)이 캡처한 실행 파일 경로다. 없으면 목록이 필요할 때 실패한다.
    if (!ProcessCommandLine::IsCaptured()) {
        return Result<String>::Success(Move(path));
    }

    auto folder = Path::Parent(ProcessCommandLine::Get().ExecutablePath());
    if (!folder) {
        return Result<String>::Failure(folder.Error());
    }

    return Path::Join(allocator_, folder.Value(), DefaultProgramFromExecutable);
}

Result<void> ScriptGameSubsystem::OpenProgram(const ScriptProgramQuery& query,
                                              StringView cookedRoot,
                                              const ScriptProgramBridges& bridges) noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    StringBuilder<256> reason(allocator_);
    auto choice = ChooseScriptProgram(files, query, reason);
    if (!choice) {
        Log::Error(LogScriptGame,
                   "Sparks program location could not be decided ({Error}): "
                   "{Reason}",
                   ErrorCodeName(choice.Error()), reason.View());
        return Result<void>::Failure(choice.Error());
    }

    if (choice.Value().place == ScriptProgramPlace::List) {
        // 기본 경로에 목록이 없으면 빈 프로그램이고, 설정한 경로에 없으면 실패다(e-D6).
        return host_.Open(query.list, bridges,
                          query.configured ? ScriptProgramMissing::Fail
                                           : ScriptProgramMissing::Empty);
    }

    if (choice.Value().place == ScriptProgramPlace::None) {
        Log::Info(LogScriptGame, "Sparks: the cooked content has no program; the script session "
                                 "has no modules");
        auto empty = UniquePtr<ScriptProgram>::TryMake(allocator_);
        return empty ? host_.OpenLoaded(Move(empty.Value()), "no program", bridges)
                     : Result<void>::Failure(empty.Error());
    }

    auto program = ReadCookedScriptProgram(files, cookedRoot, choice.Value(), reason);
    if (!program) {
        Log::Error(LogScriptGame, "Sparks program could not be loaded ({Error}): {Reason}",
                   ErrorCodeName(program.Error()), reason.View());
        return Result<void>::Failure(program.Error());
    }

    StringBuilder<32> name(allocator_);
    AppendCookedScriptProgramName(name, choice.Value().strip);
    return host_.OpenLoaded(Move(program.Value()), name.View(), bridges);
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
    ScriptProgramQuery query;
    StringView cookedRoot;
    if (EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>()) {
        bridges.assets = &assets->Manager();
        query.manifest = &assets->Manifest();
        cookedRoot = assets->CookedRoot();
    }

    // 없으면 저장 함수는 실패하는 요청을 준다(SaveGame SV-D22).
    bridges.saves = engine.GetSubsystem<SaveGameSubsystem>();
    bridges.worldSaves = engine.GetSubsystem<WorldSaveEngineSubsystem>();
    bridges.windowActions = true;
    // 플러그인 모듈의 bridge다(59장). 로더 없는 Engine(시험)은 엔진 bridge만 쓴다.
    if (ModuleLoader* modules = engine.Modules()) {
        bridges.catalog = modules->Services().Find<ScriptBridgeCatalog>();
    }

    query.list = resolved.Value().View();
    query.configured = !configured.IsEmpty();
    query.release = IsReleaseBuild;
    query.runsServer = ROCKS_WITH_SERVER_CODE != 0;
    query.runsClient = ROCKS_WITH_CLIENT_CODE != 0;
    if (auto opened = OpenProgram(query, cookedRoot, bridges); !opened) {
        return opened;
    }

    Log::Info(LogScriptGame, "Sparks program {Path} has {Count} modules", host_.ProgramFile(),
              host_.CurrentProgram()->ModuleCount());

    // 이 실행 파일이 돌릴 코드를 뺀 프로그램은 시작하지 않는다(SparksLanguage 14.7절).
    const sparks::CodeStrip strip = host_.CurrentProgram()->Strip();
    if (!sparks::CodeStripRuns(strip, ROCKS_WITH_SERVER_CODE != 0, ROCKS_WITH_CLIENT_CODE != 0)) {
        Log::Error(LogScriptGame,
                   "Sparks program {Path} was built without {Side} code, which this executable "
                   "runs; build the game target of this executable again",
                   host_.ProgramFile(), sparks::CodeStripName(strip));
        // 묶인 World가 없으므로 닫기는 등록을 되돌릴 뿐이다.
        static_cast<void>(host_.Close());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto binder = UniquePtr<ScriptRegistryBinder>::TryMake(allocator_, allocator_, engine.Types());
    Result<void> installed =
        binder ? binder.Value()->SetHost(&host_) : Result<void>::Failure(binder.Error());
    if (installed) {
        installed = binder.Value()->Install();
    }

    if (!installed) {
        static_cast<void>(host_.Close());
        return installed;
    }

    binder_ = Move(binder.Value());

    // 에셋 Subsystem이 없으면 에셋 bridge가 리터럴을 거부하므로 상주시킬 것도 없다.
    engine_ = &engine;
    if (bridges.assets != nullptr) {
        auto held = UniquePtr<ScriptHeldAssets>::TryMake(allocator_, allocator_);
        auto director = UniquePtr<ScriptDirectorAssets>::TryMake(allocator_, allocator_);
        Result<void> loaded = held && director ? Result<void>::Success()
                                               : Result<void>::Failure(ErrorCode::OutOfMemory);
        if (loaded) {
            held_ = Move(held.Value());
            director_ = Move(director.Value());
            loaded = HoldAssets({});
        }

        if (!loaded) {
            director_.Reset();
            held_.Reset();
            binder_.Reset();
            static_cast<void>(host_.Close());
            return loaded;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptGameSubsystem::HoldAssets(Span<const TypeId> classes) noexcept {
    heldOf_ = host_.CurrentProgram();
    EngineBlockingSection blocking(*engine_, "Sparks.HeldAssets");
    return held_->Hold(*host_.Bridges().assets, *heldOf_, classes);
}

Result<void> ScriptGameSubsystem::HoldDirectorAssets(TypeId director) noexcept {
    if (!director_) {
        return Result<void>::Success();
    }

    auto type = engine_->Types().Acquire(director);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!HasFlag(type.Value().Schema().flags, TypeFlags::Script)) {
        director_->Release();
        return Result<void>::Success();
    }

    const ScriptProgram& program = *host_.CurrentProgram();
    if (director_->Holds(program, director)) {
        return Result<void>::Success();
    }

    EngineBlockingSection blocking(*engine_, "Sparks.DirectorAssets");
    return director_->Choose(*host_.Bridges().assets, program, director);
}

Result<TypeId>
ScriptGameSubsystem::FindPendingClass(StringView text, TypeId base,
                                      ClassReferenceTextFailure& why) const noexcept {
    return FindScriptProgramClass(allocator_, *host_.CurrentProgram(), engine_->Types(), text, base,
                                  why);
}

Result<void> ScriptGameSubsystem::HoldClassAssets(Span<const TypeId> classes) noexcept {
    if (!held_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    Array<TypeId> wanted(allocator_);
    if (auto copied = wanted.TryAppend(classes); !copied) {
        return copied;
    }

    auto held = HoldAssets(wanted.View());
    if (held || held.Error() != ErrorCode::OutOfMemory) {
        heldClasses_ = Move(wanted);
    }

    return held;
}

void ScriptGameSubsystem::OnFrameEnd(Engine&) noexcept {
    // 대기 요청이 풀렸으면 세대를 옮기고 옛 세대를 놓는다(e-D9 S4 — host 규칙).
    host_.Collect();
    if (!held_) {
        return;
    }

    // reload는 개발 중에만 있다. 새 코드가 다음 프레임에 쓰기 전에 기다려 올린다. 올리지 못한 것은
    // Hold가 남겼고, 쓰는 자리가 다시 알린다.
    if (host_.CurrentProgram() != heldOf_) {
        static_cast<void>(HoldAssets(heldClasses_.View()));
    }

    if (director_->NeedsRefresh(*host_.CurrentProgram())) {
        EngineBlockingSection blocking(*engine_, "Sparks.DirectorAssets");
        static_cast<void>(director_->Refresh(*host_.Bridges().assets, *host_.CurrentProgram()));
    }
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
    // World가 모두 끝나 쓰는 객체가 없다. EngineAssetsSubsystem은 이 Subsystem 뒤에 끝난다(선택
    // 의존).
    director_.Reset();
    held_.Reset();
    heldOf_ = nullptr;
    binder_.Reset();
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
    static const SubsystemKey keys[] = {
        SubsystemKeyOf<ScriptSession>(), SubsystemKeyOf<ScriptProgramHost>(),
        SubsystemKeyOf<ClassAssetHolder>(), SubsystemKeyOf<PendingClassSource>()};
    return keys;
}

void* ScriptGameSubsystem::FindOuterObject(SubsystemKey key) noexcept {
    if (key == SubsystemKeyOf<ScriptProgramHost>()) {
        return &host_;
    }

    if (key == SubsystemKeyOf<ClassAssetHolder>()) {
        return static_cast<ClassAssetHolder*>(this);
    }

    if (key == SubsystemKeyOf<PendingClassSource>()) {
        return static_cast<PendingClassSource*>(this);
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
