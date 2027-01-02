#include <ScriptGame/ScriptProgramHost.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptAudio/ScriptAudioBridge.h>
#include <ScriptInput/ScriptInputBridge.h>
#include <ScriptPrefab/ScriptPrefabBridge.h>
#include <ScriptRendering/ScriptRenderingBridge.h>
#include <ScriptSave/ScriptSaveBridge.h>
#include <ScriptStreaming/ScriptStreamingBridge.h>
#include <ScriptTerrain/ScriptTerrainBridge.h>
#include "ScriptGameLog.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptProgramHost)

// Sparks 프로그램 세대·session 소유자다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.102절 f3-D1·
// 32.103절, 34장 32.92절 e-D6–e-D9).
namespace rocks {

namespace {

// 실패 사유 한 줄의 inline 크기다.
constexpr usize HostReasonInlineBytes = 256;

} // namespace

ScriptProgramHost::ScriptProgramHost(Allocator& allocator, ScriptTypeShare* share) noexcept
    : allocator_(allocator), programs_(allocator), plugins_(allocator), session_(allocator, share),
      programFile_(allocator) {
}

ScriptProgramHost::~ScriptProgramHost() {
    // 열린 session의 등록은 runtime 함수표를 가리킨다(32.104절 리뷰 nit 3 — 계약 위반을 크게).
    if (IsOpen()) {
        Log::Fatal(LogScriptGame,
                   "ScriptProgramHost {Path} was destroyed while open; Close it "
                   "after the last World ends",
                   programFile_.View());
    }
}

Result<const ScriptProgram*> ScriptProgramHost::Keep(UniquePtr<ScriptProgram> program) noexcept {
    const ScriptProgram* pointer = program.Get();
    if (auto kept = programs_.TryPushBack(Move(program)); !kept) {
        return Result<const ScriptProgram*>::Failure(kept.Error());
    }

    return Result<const ScriptProgram*>::Success(pointer);
}

Result<void> ScriptProgramHost::InstallBridges(const ScriptProgramBridges& bridges) noexcept {
    // 에셋 bridge가 먼저다(각 bridge 계약). manager도 편집 조회도 없으면 에셋 bridge가
    // 그 사유로 에셋 리터럴을 거부한다.
    auto assets =
        UniquePtr<ScriptAssetBridge>::TryMake(allocator_, bridges.assets, bridges.editAssets);
    if (!assets) {
        return Result<void>::Failure(assets.Error());
    }

    assets_ = Move(assets.Value());
    auto input =
        bridges.windowActions
            ? UniquePtr<ScriptInputBridge>::TryMake(allocator_, ScriptInputBridge::WindowActions,
                                                    assets_.Get())
            : UniquePtr<ScriptInputBridge>::TryMake(allocator_, bridges.actions, assets_.Get());
    auto audio = UniquePtr<ScriptAudioBridge>::TryMake(allocator_, *assets_);
    auto rendering = UniquePtr<ScriptRenderingBridge>::TryMake(allocator_, *assets_);
    auto prefab = UniquePtr<ScriptPrefabBridge>::TryMake(allocator_, *assets_);
    auto saves =
        UniquePtr<ScriptSaveBridge>::TryMake(allocator_, bridges.saves, bridges.worldSaves);
    auto streaming = UniquePtr<ScriptStreamingBridge>::TryMake(allocator_, *assets_);
    auto terrain = rendering
                       ? UniquePtr<ScriptTerrainBridge>::TryMake(allocator_, *rendering.Value())
                       : Result<UniquePtr<ScriptTerrainBridge>>::Failure(rendering.Error());
    if (!input || !audio || !rendering || !prefab || !saves || !streaming || !terrain) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    input_ = Move(input.Value());
    audio_ = Move(audio.Value());
    rendering_ = Move(rendering.Value());
    prefab_ = Move(prefab.Value());
    saves_ = Move(saves.Value());
    streaming_ = Move(streaming.Value());
    terrain_ = Move(terrain.Value());
    const ScriptSessionExtension extensions[] = {
        assets_->Extension(), input_->Extension(), audio_->Extension(),     rendering_->Extension(),
        prefab_->Extension(), saves_->Extension(), streaming_->Extension(), terrain_->Extension()};
    for (const ScriptSessionExtension& extension : extensions) {
        if (auto added = session_.AddExtension(extension); !added) {
            return added;
        }
    }

    return bridges.catalog != nullptr ? InstallPluginBridges(*bridges.catalog)
                                      : Result<void>::Success();
}

Result<void> ScriptProgramHost::InstallPluginBridges(const ScriptBridgeCatalog& catalog) noexcept {
    const ScriptEngineBridges engine{
        .assets = assets_.Get(), .input = input_.Get(), .rendering = rendering_.Get()};
    for (const ScriptBridgeCatalog::Entry& entry : catalog.Entries()) {
        auto made = entry.create(allocator_, engine);
        // null을 준 만들기도 실패다.
        const ErrorCode error = !made           ? made.Error()
                                : !made.Value() ? ErrorCode::InvalidArgument
                                                : ErrorCode::None;
        if (error != ErrorCode::None) {
            Log::Error(LogScriptGame,
                       "The script bridge of module {Owner} could not be created ({Error})",
                       entry.owner.View(), ErrorCodeName(error));
            return Result<void>::Failure(error);
        }

        // 확장의 context가 이 객체이므로 먼저 쥔다.
        if (auto kept = plugins_.TryPushBack(Move(made.Value())); !kept) {
            return kept;
        }

        if (auto added = session_.AddExtension(plugins_[plugins_.Size() - 1]->Extension());
            !added) {
            Log::Error(LogScriptGame,
                       "The script bridge of module {Owner} could not be added to the script "
                       "session ({Error})",
                       entry.owner.View(), ErrorCodeName(added.Error()));
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptProgramHost::Begin(StringView source,
                                      const ScriptProgramBridges& bridges) noexcept {
    if (opened_) {
        Log::Error(LogScriptGame, "ScriptProgramHost::Open was called twice; make a new host to "
                                  "start the Sparks program again");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    opened_ = true;
    if (bridges.windowActions && bridges.actions != nullptr) {
        Log::Error(LogScriptGame, "ScriptProgramHost::Open got both an action dictionary and the "
                                  "window dictionary mode; give one of them");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return programFile_.TryAssign(source);
}

Result<void> ScriptProgramHost::Open(StringView programFile, const ScriptProgramBridges& bridges,
                                     ScriptProgramMissing missing) noexcept {
    if (auto begun = Begin(programFile, bridges); !begun) {
        return begun;
    }

    reloadable_ = true;
    // 프로그램(e-D6): 목록이 없으면 missing에 따라 빈 프로그램이거나 실패다.
    StringBuilder<HostReasonInlineBytes> reason(allocator_);
    auto loaded = ScriptProgram::Load(platform::PhysicalFileSystem(), programFile_.View(), reason);
    UniquePtr<ScriptProgram> program;
    if (loaded) {
        program = Move(loaded.Value());
    } else if (loaded.Error() == ErrorCode::NotFound && missing == ScriptProgramMissing::Empty) {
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

    return Adopt(Move(program), bridges);
}

Result<void> ScriptProgramHost::OpenLoaded(UniquePtr<ScriptProgram> program, StringView source,
                                           const ScriptProgramBridges& bridges) noexcept {
    if (auto begun = Begin(source, bridges); !begun) {
        return begun;
    }

    if (!program) {
        Log::Error(LogScriptGame, "ScriptProgramHost::OpenLoaded got no program");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Adopt(Move(program), bridges);
}

Result<void> ScriptProgramHost::Adopt(UniquePtr<ScriptProgram> program,
                                      const ScriptProgramBridges& bridges) noexcept {
    auto kept = Keep(Move(program));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    StringBuilder<HostReasonInlineBytes> reason(allocator_);
    bridges_ = bridges;
    if (auto installed = InstallBridges(bridges); !installed) {
        return installed;
    }

    // 모듈(e-D6·e-D8): 묶음 순이다. 묶이지 않은 session이라 목록에만 넣고 첫 BindWorld가 등록한다.
    const ScriptProgram& first = *kept.Value();
    for (usize group = 0; group < first.GroupCount(); ++group) {
        reason.Clear();
        if (auto added = session_.AddModules(first.Group(group), reason); !added) {
            Log::Error(LogScriptGame,
                       "Sparks program {Path} could not be added ({Error}): {Reason}",
                       programFile_.View(), ErrorCodeName(added.Error()), reason.View());
            return added;
        }
    }

    // 두 쪽을 따로 쥔다: 외부 모듈을 넣고 빼거나 게임 쪽만 다시 읽을 때 다시 합친다.
    const ScriptProgram* const whole[] = {&first};
    auto game = ScriptProgram::Merge(whole, reason);
    auto external = ScriptProgram::Merge(Span<const ScriptProgram* const>(), reason);
    if (!game || !external) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parts_.game = Move(game.Value());
    parts_.external = Move(external.Value());
    current_ = &first;
    return Result<void>::Success();
}

Result<void> ScriptProgramHost::OpenJoined(ScriptProgramHost& parent) noexcept {
    if (opened_ || &parent == this || !parent.IsOpen()) {
        Log::Error(LogScriptGame,
                   "ScriptProgramHost::OpenJoined needs an unopened host and another open parent "
                   "host");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // parent가 다시 읽기를 적용하고 아직 Collect하지 않은 프레임일 수 있다.
    parent.SettlePending();
    opened_ = true;
    bridges_ = parent.bridges_;
    // 설정(CVar) 답은 parent가 링크할 때 기록한 것을 쓴다(54.6절 — 쿠킹은 설정 문맥의 스레드 밖에서
    // 합류한다).
    session_.UseLinkAnswers(parent.session_);
    if (auto installed = InstallBridges(bridges_); !installed) {
        return installed;
    }

    // 모듈은 parent 세대의 묶음 순이다(e-D8 — 묶이지 않은 session이라 목록에만 넣는다).
    const ScriptProgram& program = *parent.current_;
    StringBuilder<HostReasonInlineBytes> reason(allocator_);
    for (usize group = 0; group < program.GroupCount(); ++group) {
        reason.Clear();
        if (auto added = session_.AddModules(program.Group(group), reason); !added) {
            Log::Error(LogScriptGame,
                       "Sparks program {Path} could not be joined ({Error}): {Reason}",
                       parent.programFile_.View(), ErrorCodeName(added.Error()), reason.View());
            return added;
        }
    }

    current_ = &program;
    parent_ = &parent;
    ++parent.joined_;
    return Result<void>::Success();
}

Result<void> ScriptProgramHost::ReloadProgram() noexcept {
    if (parent_ != nullptr) {
        Log::Error(LogScriptGame, "ScriptProgramHost::ReloadProgram was called on a joined host; "
                                  "reload the parent host instead");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (current_ == nullptr) {
        Log::Error(LogScriptGame,
                   "ScriptProgramHost::ReloadProgram was called before the program was opened");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!reloadable_) {
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested: {Path} was not read from a program "
                     "list; start the program again to use new cooked content",
                     programFile_.View());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 적용된 대기 요청이 있으면 그 세대가 기준이다(32.104절 리뷰 S1).
    SettlePending();
    StringBuilder<HostReasonInlineBytes> reason(allocator_);
    auto loaded = ScriptProgram::Load(platform::PhysicalFileSystem(), programFile_.View(), reason);
    if (!loaded) {
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested ({Error}): {Reason}; the current "
                     "program stays",
                     ErrorCodeName(loaded.Error()), reason.View());
        return Result<void>::Failure(loaded.Error());
    }

    // session reload는 빈 프로그램을 받지 않는다(모든 모듈 빼기는 session을 다시 세워야 한다).
    if (loaded.Value()->ModuleCount() == 0) {
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested: {Path} has no modules; start the "
                     "script session again to unload every Sparks module",
                     programFile_.View());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 뺀 코드가 다른 목록은 다른 타깃의 출력이다(SparksLanguage 14.7절).
    if (loaded.Value()->Strip() != current_->Strip()) {
        auto text = [](sparks::CodeStrip strip) noexcept {
            return strip == sparks::CodeStrip::None ? StringView("no")
                                                    : sparks::CodeStripName(strip);
        };
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested: {Path} was built with {Next} code "
                     "left out, but the current program has {Current} code left out",
                     programFile_.View(), text(loaded.Value()->Strip()), text(current_->Strip()));
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 외부 모듈이 쓰는 interface를 바꾸는 프로그램은 요청하지 않는다(SparksRelease 7.4절).
    if (gate_ != nullptr) {
        reason.Clear();
        if (auto allowed = gate_(gateContext_, *loaded.Value(), reason); !allowed) {
            Log::Warning(LogScriptGame,
                         "Sparks program reload was not requested ({Error}): {Reason}; the "
                         "current program stays",
                         ErrorCodeName(allowed.Error()), reason.View());
            return allowed;
        }
    }

    // 바뀌지 않은 모듈은 runtime이 지금 객체를 계속 쓰므로 그 객체를 새 세대에 둔다(e3b 리뷰 M1).
    if (auto shared = loaded.Value()->ShareUnchangedModules(*current_); !shared) {
        return shared;
    }

    reason.Clear();
    const ScriptProgram* const outside[] = {
        (pending_ != nullptr ? pendingParts_ : parts_).external.Get()};
    auto external = ScriptProgram::Merge(outside, reason);
    if (!external) {
        return Result<void>::Failure(external.Error());
    }

    auto requested = RequestParts(Parts{Move(loaded.Value()), Move(external.Value())}, reason);
    if (!requested && !reason.View().IsEmpty()) {
        Log::Warning(LogScriptGame,
                     "Sparks program reload was not requested ({Error}): {Reason}; the current "
                     "program stays",
                     ErrorCodeName(requested.Error()), reason.View());
    }

    return requested;
}

Result<void> ScriptProgramHost::RequestParts(Parts parts, StringBuilderBase& reason) noexcept {
    const ScriptProgram* const both[] = {parts.game.Get(), parts.external.Get()};
    auto merged = ScriptProgram::Merge(both, reason);
    if (!merged) {
        return Result<void>::Failure(merged.Error());
    }

    auto kept = Keep(Move(merged.Value()));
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
    pendingParts_ = Move(parts);
    return Result<void>::Success();
}

Result<void> ScriptProgramHost::RequestExternal(Span<const ScriptProgram* const> externals,
                                                StringBuilderBase& reason) noexcept {
    if (parent_ != nullptr || current_ == nullptr) {
        reason.Append(parent_ != nullptr
                          ? "a joined script host cannot change the external modules; use its "
                            "parent host"
                          : "the script program is not open");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    SettlePending();
    const ScriptProgram* const inside[] = {
        (pending_ != nullptr ? pendingParts_ : parts_).game.Get()};
    auto game = ScriptProgram::Merge(inside, reason);
    if (!game) {
        return Result<void>::Failure(game.Error());
    }

    auto external = ScriptProgram::Merge(externals, reason);
    if (!external) {
        return Result<void>::Failure(external.Error());
    }

    return RequestParts(Parts{Move(game.Value()), Move(external.Value())}, reason);
}

const ScriptProgram* ScriptProgramHost::CurrentAfterSettle() const noexcept {
    return pending_ != nullptr && session_.LastReload().error == ErrorCode::None ? pending_
                                                                                 : current_;
}

void ScriptProgramHost::SettlePending() noexcept {
    // 대기 요청이 풀렸으면(적용·거부 — 요청 칸은 하나이고 이 host만 채운다) 세대를 옮긴다.
    if (pending_ != nullptr && !session_.ReloadPending()) {
        if (session_.LastReload().error == ErrorCode::None) {
            current_ = pending_;
            parts_ = Move(pendingParts_);
        }

        pending_ = nullptr;
        pendingParts_ = Parts{};
    }
}

void ScriptProgramHost::Collect() noexcept {
    SettlePending();
    // 합류 host가 세대를 빌리고 있으면 놓지 않는다(32.129절 R4 — 다음 Collect가 정리한다).
    if (joined_ != 0) {
        return;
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

Result<void> ScriptProgramHost::Close() noexcept {
    if (joined_ != 0) {
        Log::Error(
            LogScriptGame,
            "ScriptProgramHost {Path} could not close: {Count} joined hosts still borrow its "
            "program",
            programFile_.View(), joined_);
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto closed = session_.Close(); !closed) {
        return closed;
    }

    if (parent_ != nullptr) {
        --parent_->joined_;
        parent_ = nullptr;
    }

    current_ = nullptr;
    pending_ = nullptr;
    parts_ = Parts{};
    pendingParts_ = Parts{};
    return Result<void>::Success();
}

} // namespace rocks
