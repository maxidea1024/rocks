#include <ScriptLevelHooks/ScriptCookScripts.h>

#include <Base/Guid.h>
#include <Config/ConfigContext.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <InputActions/ActionNameDictionary.h>
#include <Object/ObjectRegistry.h>
#include <ScriptGame/ScriptProgram.h>
#include <SparksDictionaryExport/SparksConfigSources.h>
#include <SparksVm/Bytecode.h>
#include <Tags/TagDictionary.h>
#include "ScriptLevelHooksLog.h"

// asset-cook의 Sparks 재료(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D7·R1).
namespace rocks {

namespace {

// anchor Registry의 문맥 id다(쿠킹 하나 — 다른 Registry와 겹치지 않는 상위 값).
constexpr ContextId CookAnchorContext{0x53434f4f4b414e43ull, 1};
// 사전 원천 오류 보고의 처음 크기다.
constexpr usize CookReportBytes = 1024;
// 실패 사유 한 줄의 inline 크기다.
constexpr usize CookReasonBytes = 256;

} // namespace

ScriptCookScripts::ScriptCookScripts(Allocator& allocator) noexcept
    : allocator_(allocator), programUses_(allocator), programAssets_(allocator),
      answers_(allocator) {
}

ScriptCookScripts::~ScriptCookScripts() {
    // 닫지 못했으면 원인은 Close가 Error로 남겼고, 멤버 소멸이 Fatal이다(ScriptSession 소멸 규칙).
    static_cast<void>(Close());
}

const ScriptClassCookSource* ScriptCookScripts::KeySource() const noexcept {
    return keys_.Get();
}

Result<void> ScriptCookScripts::BuildDictionaries(StringView engineDirectory,
                                                  StringView projectConfigDirectory,
                                                  const ProjectPluginSet& plugins) noexcept {
    Array<String> configs(allocator_);
    if (auto collected = CollectSparksConfigDirectories(allocator_, engineDirectory,
                                                        projectConfigDirectory, plugins, configs);
        !collected) {
        return collected;
    }

    auto tagDictionary = UniquePtr<tags::TagDictionary>::TryMake(allocator_, allocator_);
    auto actionDictionary = UniquePtr<input::ActionNameDictionary>::TryMake(allocator_, allocator_);
    if (!tagDictionary || !actionDictionary) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    StringBuilder<CookReportBytes> report(allocator_);
    if (auto built =
            BuildSparksTagDictionary(allocator_, configs.View(), *tagDictionary.Value(), report);
        built) {
        tags_ = Move(tagDictionary.Value());
    } else if (built.Error() == ErrorCode::OutOfMemory) {
        return built;
    } else {
        Log::Error(LogScriptLevelHooks,
                   "The Sparks tag dictionary for cooking could not be built ({Error}); Sparks "
                   "modules with tag literals do not link:\n{Report}",
                   ErrorCodeName(built.Error()), report.View());
    }

    report.Clear();
    if (auto built = BuildSparksActionDictionary(allocator_, configs.View(),
                                                 *actionDictionary.Value(), report);
        built) {
        actions_ = Move(actionDictionary.Value());
    } else if (built.Error() == ErrorCode::OutOfMemory) {
        return built;
    } else {
        Log::Error(LogScriptLevelHooks,
                   "The Sparks input action dictionary for cooking could not be built ({Error}); "
                   "Sparks modules with action literals do not link:\n{Report}",
                   ErrorCodeName(built.Error()), report.View());
    }

    return Result<void>::Success();
}

Result<void> ScriptCookScripts::Ask(StringView path, AssetId& asset, TypeId& type) const noexcept {
    asset = AssetId{};
    type = TypeId{};
    auto found = assets_->FindByPath(path);
    if (!found) {
        return found.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(found.Error())
                                                       : Result<void>::Success();
    }

    asset = found.Value();
    if (auto typed = assets_->AssetType(asset)) {
        type = typed.Value();
    }

    return Result<void>::Success();
}

Result<void> ScriptCookScripts::CollectAnswers(const ScriptProgram& program) noexcept {
    for (usize module = 0; module < program.ModuleCount(); ++module) {
        const sparks::BytecodeModule& code = program.Module(module);
        for (const sparks::BytecodeRef& ref : code.refs) {
            // 에셋 리터럴의 id는 대상 에셋 타입이다(다른 검증 리터럴은 0 — ScriptAssetUses).
            if (ref.kind != sparks::BytecodeRefKind::Literal || ref.id.IsZero()) {
                continue;
            }

            const StringView path = code.String(ref.detail);
            bool known = false;
            for (const AssetAnswer& answer : answers_) {
                known = known || answer.path.View() == path;
            }

            if (known) {
                continue;
            }

            AssetAnswer answer(allocator_);
            Result<void> added = answer.path.TryAssign(path);
            if (added) {
                added = Ask(path, answer.asset, answer.type);
            }

            if (added) {
                added = answers_.TryPushBack(Move(answer));
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> ScriptCookScripts::AssetAnswersChanged() const noexcept {
    for (const AssetAnswer& answer : answers_) {
        AssetId asset;
        TypeId type;
        if (auto asked = Ask(answer.path.View(), asset, type); !asked) {
            return Result<bool>::Failure(asked.Error());
        }

        if (asset != answer.asset || type != answer.type) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> ScriptCookScripts::OpenProgram(UniquePtr<ScriptProgram> program, bool loaded,
                                            StringView programFile, TypeRegistry& types,
                                            config::ConfigContext* settings) noexcept {
    auto host = UniquePtr<ScriptProgramHost>::TryMake(allocator_, allocator_);
    auto anchor =
        UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, types, CookAnchorContext);
    if (!host || !anchor) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ScriptProgramBridges bridges;
    bridges.actions = actions_.Get();
    bridges.editAssets = assets_.Get();
    bridges.catalog = catalog_;
    if (auto opened = loaded ? host.Value()->OpenLoaded(Move(program), programFile, bridges)
                             : host.Value()->Open(programFile, bridges, ScriptProgramMissing::Fail);
        !opened) {
        // 원인은 host가 Error로 이미 보고했다(R3 — 한 번). 여기서는 쿠킹 결과만 덧붙인다.
        Log::Warning(LogScriptLevelHooks,
                     "Sparks program {Path} could not be opened for cooking ({Error}); levels "
                     "and prefabs with Sparks classes fail to cook with an unknown type",
                     programFile, ErrorCodeName(opened.Error()));
        static_cast<void>(host.Value()->Close());
        return opened.Error() == ErrorCode::OutOfMemory ? Move(opened) : Result<void>::Success();
    }

    if (auto collected = CollectAnswers(*host.Value()->CurrentProgram()); !collected) {
        static_cast<void>(host.Value()->Close());
        return collected;
    }

    // 클래스 등록은 anchor 묶기 한 번이다(R1 — 레벨마다의 합류는 등록하지 않는다).
    ObjectRegistry& registry = *anchor.Value();
    ScriptRegistryContext context;
    context.tags = tags_.Get();
    context.settings = settings;
    StringBuilder<CookReasonBytes> reason(allocator_);
    if (auto bound =
            host.Value()->Session().BindRegistry(registry, registry.OwnerAccess(), context, reason);
        !bound) {
        Log::Error(LogScriptLevelHooks,
                   "Sparks program {Path} could not be linked for cooking: {Reason}; levels "
                   "and prefabs with Sparks classes fail to cook with an unknown type",
                   programFile, reason.View());
        static_cast<void>(registry.Shutdown(registry.OwnerAccess()));
        Result<void> undone = Result<void>::Success();
        if (host.Value()->Session().BoundRegistry() == &registry) {
            undone = host.Value()->Session().ReleaseRegistry(registry);
        }

        if (undone) {
            undone = host.Value()->Close();
        }

        if (!undone) {
            // 묶인 채 남은 host·anchor를 지금 놓으면 소멸이 Fatal이다 — 쿠킹 끝(Close)까지 쥐고
            // binder에는 주지 않는다(linked_ 거짓).
            Log::Error(LogScriptLevelHooks,
                       "The Sparks cook program could not undo its failed anchor binding "
                       "({Error}); it is kept until the cook ends",
                       ErrorCodeName(undone.Error()));
            anchor_ = Move(anchor.Value());
            host_ = Move(host.Value());
        }

        return bound.Error() == ErrorCode::OutOfMemory ? Move(bound) : Result<void>::Success();
    }

    anchor_ = Move(anchor.Value());
    host_ = Move(host.Value());
    linked_ = true;
    return Result<void>::Success();
}

Result<void> ScriptCookScripts::Start(StringView programFile, StringView engineDirectory,
                                      StringView projectConfigDirectory,
                                      const ProjectPluginSet& plugins, const AssetIndex& index,
                                      TypeRegistry& types,
                                      config::ConfigContext* settings) noexcept {
    return Begin(nullptr, false, programFile, engineDirectory, projectConfigDirectory, plugins,
                 index, types, settings);
}

Result<void> ScriptCookScripts::StartLoaded(UniquePtr<ScriptProgram> program,
                                            StringView programFile, StringView engineDirectory,
                                            StringView projectConfigDirectory,
                                            const ProjectPluginSet& plugins,
                                            const AssetIndex& index, TypeRegistry& types,
                                            config::ConfigContext* settings) noexcept {
    return Begin(Move(program), true, programFile, engineDirectory, projectConfigDirectory, plugins,
                 index, types, settings);
}

Result<void> ScriptCookScripts::Begin(UniquePtr<ScriptProgram> program, bool loaded,
                                      StringView programFile, StringView engineDirectory,
                                      StringView projectConfigDirectory,
                                      const ProjectPluginSet& plugins, const AssetIndex& index,
                                      TypeRegistry& types,
                                      config::ConfigContext* settings) noexcept {
    if (started_) {
        Log::Error(LogScriptLevelHooks, "ScriptCookScripts::Start was called twice");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    started_ = true;
    auto fail = [this](Result<void> failure) noexcept {
        static_cast<void>(Close());
        return failure;
    };

    auto assets = UniquePtr<ScriptAssetIndexLookup>::TryMake(allocator_, allocator_, index);
    if (!assets) {
        return fail(Result<void>::Failure(assets.Error()));
    }

    assets_ = Move(assets.Value());
    if (auto built = BuildDictionaries(engineDirectory, projectConfigDirectory, plugins); !built) {
        return fail(Move(built));
    }

    if (auto opened = OpenProgram(Move(program), loaded, programFile, types, settings); !opened) {
        return fail(Move(opened));
    }

    ScriptRegistryContext context;
    context.tags = tags_.Get();
    context.settings = settings;
    auto binder = UniquePtr<ScriptRegistryBinder>::TryMake(allocator_, allocator_, types, context);
    if (!binder) {
        return fail(Result<void>::Failure(binder.Error()));
    }

    binder_ = Move(binder.Value());
    auto installed = binder_->SetHost(linked_ ? host_.Get() : nullptr);
    if (installed) {
        installed = binder_->Install();
    }

    if (!installed) {
        return fail(Move(installed));
    }

    if (linked_) {
        auto keys = UniquePtr<ScriptClassKeys>::TryMake(allocator_, allocator_);
        if (!keys) {
            return fail(Result<void>::Failure(keys.Error()));
        }

        if (auto keyed = keys.Value()->Build(*host_->CurrentProgram(), assets_.Get()); !keyed) {
            return fail(Move(keyed));
        }

        keys_ = Move(keys.Value());
    }

    return Result<void>::Success();
}

Result<void> ScriptCookScripts::AddPrograms(Span<const ScriptProgram* const> programs,
                                            StringBuilderBase& reason) noexcept {
    if (!assets_ || !programUses_.IsEmpty()) {
        reason.Append("the Sparks programs can be added once, after the cook setup started");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const ScriptProgram* program : programs) {
        auto uses = UniquePtr<ScriptAssetUses>::TryMake(allocator_, allocator_);
        if (!uses) {
            return Result<void>::Failure(uses.Error());
        }

        if (auto built = uses.Value()->Build(*program, assets_.Get()); !built) {
            return built;
        }

        for (usize module = 0; module < program->ModuleCount(); ++module) {
            const sparks::BytecodeModule& code = program->Module(module);
            for (const ScriptAssetLiteral& literal : uses.Value()->Literals(module)) {
                if (literal.asset.IsNull()) {
                    // 게임에서는 이 모듈의 링크가 거부된다. 그런 프로그램은 싣지 않는다.
                    reason.AppendFormat(
                        "the Sparks module '{}' uses the asset '{}', which is not in the project",
                        code.String(code.path), code.String(code.refs[literal.ref].detail));
                    return Result<void>::Failure(ErrorCode::NotFound);
                }

                if (auto pushed = programAssets_.TryPushBack(literal.asset); !pushed) {
                    return pushed;
                }
            }
        }

        if (keys_) {
            if (auto added = keys_->AddUses(*uses.Value()); !added) {
                return added;
            }
        }

        if (auto pushed = programUses_.TryPushBack(Move(uses.Value())); !pushed) {
            return pushed;
        }
    }

    algo::Sort(programAssets_.View(), [](AssetId left, AssetId right) noexcept {
        return GuidLess(left.value, right.value);
    });
    usize kept = 0;
    for (usize at = 0; at < programAssets_.Size(); ++at) {
        if (kept == 0 || programAssets_[kept - 1] != programAssets_[at]) {
            programAssets_[kept++] = programAssets_[at];
        }
    }

    // 줄이기는 실패하지 않는다.
    return programAssets_.TryResize(kept);
}

Result<void> ScriptCookScripts::SetBindThread(uint64 thread) noexcept {
    return binder_ ? binder_->SetBindThread(thread)
                   : Result<void>::Failure(ErrorCode::WrongContext);
}

Result<void> ScriptCookScripts::Close() noexcept {
    if (binder_ && binder_->BoundCount() != 0) {
        Log::Error(LogScriptLevelHooks,
                   "The Sparks cook program could not close: {Count} temporary registries are "
                   "still bound",
                   binder_->BoundCount());
        return Result<void>::Failure(ErrorCode::Busy);
    }

    binder_.Reset();
    keys_.Reset();
    programUses_.Clear();
    programAssets_.Clear();
    if (host_) {
        ObjectRegistry& registry = *anchor_;
        if (auto shut = registry.Shutdown(registry.OwnerAccess()); !shut) {
            Log::Error(LogScriptLevelHooks,
                       "The Sparks cook anchor registry could not shut down ({Error})",
                       ErrorCodeName(shut.Error()));
            return shut;
        }

        // 앞의 닫기가 여기까지 풀고 실패했을 수 있다.
        if (host_->Session().BoundRegistry() == &registry) {
            if (auto released = host_->Session().ReleaseRegistry(registry); !released) {
                Log::Error(LogScriptLevelHooks,
                           "The Sparks cook program could not release its anchor registry "
                           "({Error})",
                           ErrorCodeName(released.Error()));
                return released;
            }
        }

        if (auto closed = host_->Close(); !closed) {
            Log::Error(LogScriptLevelHooks, "The Sparks cook program could not close ({Error})",
                       ErrorCodeName(closed.Error()));
            return closed;
        }

        host_.Reset();
    }

    linked_ = false;
    anchor_.Reset();
    actions_.Reset();
    tags_.Reset();
    answers_.Clear();
    assets_.Reset();
    return Result<void>::Success();
}

} // namespace rocks
