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
#include <LevelAssets/LevelAsset.generated.h>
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
    : allocator_(allocator), programUses_(allocator), programAssets_(allocator) {
}

ScriptCookScripts::~ScriptCookScripts() {
    Stop();
}

const LevelScriptClassKeySource* ScriptCookScripts::KeySource() const noexcept {
    return keys_.Get();
}

Result<void> ScriptCookScripts::BuildDictionaries(StringView engineDirectory,
                                                  StringView projectConfigDirectory) noexcept {
    Array<String> configs(allocator_);
    if (auto collected = CollectSparksConfigDirectories(allocator_, engineDirectory,
                                                        projectConfigDirectory, configs);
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

Result<void> ScriptCookScripts::OpenProgram(StringView programFile, TypeRegistry& types,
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
    if (auto opened = host.Value()->Open(programFile, bridges, ScriptProgramMissing::Fail);
        !opened) {
        // 원인은 host가 Error로 이미 보고했다(R3 — 한 번). 여기서는 쿠킹 결과만 덧붙인다.
        Log::Warning(LogScriptLevelHooks,
                     "Sparks program {Path} could not be opened for cooking ({Error}); levels "
                     "with Sparks classes fail to cook with an unknown type",
                     programFile, ErrorCodeName(opened.Error()));
        static_cast<void>(host.Value()->Close());
        return opened.Error() == ErrorCode::OutOfMemory ? Move(opened) : Result<void>::Success();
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
                   "with Sparks classes fail to cook with an unknown type",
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
            // 묶인 채 남은 host·anchor를 지금 놓으면 소멸이 Fatal이다 — 쿠킹 끝(Stop)까지 쥐고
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
                                      StringView projectConfigDirectory, const AssetIndex& index,
                                      TypeRegistry& types, config::ConfigContext* settings,
                                      AssetTypeHookTable& hooks) noexcept {
    if (started_) {
        Log::Error(LogScriptLevelHooks, "ScriptCookScripts::Start was called twice");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    started_ = true;
    auto fail = [this](Result<void> failure) noexcept {
        Stop();
        return failure;
    };

    auto assets = UniquePtr<ScriptAssetIndexLookup>::TryMake(allocator_, allocator_, index);
    if (!assets) {
        return fail(Result<void>::Failure(assets.Error()));
    }

    assets_ = Move(assets.Value());
    if (auto built = BuildDictionaries(engineDirectory, projectConfigDirectory); !built) {
        return fail(Move(built));
    }

    if (auto opened = OpenProgram(programFile, types, settings); !opened) {
        return fail(Move(opened));
    }

    ScriptRegistryContext context;
    context.tags = tags_.Get();
    context.settings = settings;
    ScriptProgramHost* linkedHost = linked_ ? host_.Get() : nullptr;
    auto binder = UniquePtr<ScriptWorldRegistryBinder>::TryMake(allocator_, allocator_, linkedHost,
                                                                types, context);
    if (!binder) {
        return fail(Result<void>::Failure(binder.Error()));
    }

    binder_ = Move(binder.Value());
    AssetTypeHooks extension;
    extension.extension = static_cast<const LevelScriptRegistryBinder*>(binder_.Get());
    extension.extensionKind = LevelScriptRegistryBinderExtension;
    auto registered = hooks.Register(GeneratedType<LevelAsset>::Id(), extension);
    if (!registered) {
        Log::Error(LogScriptLevelHooks,
                   "The Sparks level registry binder could not be registered for cooking "
                   "({Error})",
                   ErrorCodeName(registered.Error()));
        return fail(Result<void>::Failure(registered.Error()));
    }

    token_ = Move(registered.Value());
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

void ScriptCookScripts::Stop() noexcept {
    token_ = AssetTypeHookRegistration();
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
        }

        if (auto released = host_->Session().ReleaseRegistry(registry); !released) {
            Log::Error(LogScriptLevelHooks,
                       "The Sparks cook program could not release its anchor registry ({Error})",
                       ErrorCodeName(released.Error()));
        }

        if (auto closed = host_->Close(); !closed) {
            Log::Error(LogScriptLevelHooks, "The Sparks cook program could not close ({Error})",
                       ErrorCodeName(closed.Error()));
        }

        // 풀지 못했으면 이 소멸이 Fatal로 원인을 남긴다(ScriptSession 소멸 규칙 — 위 Error가 먼저).
        host_.Reset();
    }

    linked_ = false;
    anchor_.Reset();
    actions_.Reset();
    tags_.Reset();
    assets_.Reset();
}

} // namespace rocks
