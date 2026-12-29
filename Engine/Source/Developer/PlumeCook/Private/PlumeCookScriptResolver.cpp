#include "PlumeCookScriptResolver.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <PlumeCompiler/PlumeCompileVariables.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumePortCalls.h>

#include "PlumeCookLog.h"

// 쿠킹 해석기다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.12절
// PU5h3b2).
namespace rocks {

PlumeCookScriptResolver::PlumeCookScriptResolver(Allocator& allocator, ObjectRegistry& registry,
                                                 const ObjectAccessContext& access,
                                                 CookDependencyOpener& opener, AssetId owner,
                                                 const AssetIndex* index) noexcept
    : allocator_(&allocator), registry_(&registry), access_(access), opener_(&opener),
      owner_(owner), index_(index), opened_(allocator), resolved_(allocator), versions_(allocator) {
}

Result<void> PlumeCookScriptResolver::FindRecommendation(const PlumeScriptVersion& version,
                                                         String& out) const noexcept {
    out.Clear();
    if (!version.deprecated || version.deprecationRecommendation.IsNull()) {
        return Result<void>::Success();
    }

    // 추천은 쿠킹 의존이 아니라(soft) 색인으로 경로만 찾는다. 색인에 없으면(NotFound — 지운 에셋)
    // 에셋 id 글이다. 그 밖 오류(같은 id 둘 — AlreadyExists 등)는 쿠킹 실패로 전한다.
    const AssetId recommended = version.deprecationRecommendation.asset;
    if (index_ != nullptr) {
        auto found = index_->FindById(recommended);
        if (found) {
            return out.TryAppend(found.Value()->path.View());
        }

        if (found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }
    }

    auto text = TryFormat(*allocator_, "{}", recommended);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    return out.TryAppend(text.Value().View());
}

PlumeResolvedScript
PlumeCookScriptResolver::MakeResolved(const Resolved& entry,
                                      const PlumeScriptVersion& version) noexcept {
    const nodegraph::GraphDocument* graph =
        entry.upgraded.Get() != nullptr ? entry.upgraded.Get() : &version.graph;
    return PlumeResolvedScript{graph,
                               entry.variables.View(),
                               version.version.id,
                               version.deprecated,
                               version.deprecationNote.SourcePattern(),
                               entry.recommendation.View()};
}

Result<void> PlumeCookScriptResolver::Open(Span<const Guid> roots) noexcept {
    Array<Guid> pending(*allocator_);
    if (auto appended = pending.TryAppend(roots); !appended) {
        return appended;
    }

    while (!pending.IsEmpty()) {
        const Guid next = pending.TryPopBack().Value();
        if (FindOpened(AssetId{next}) != nullptr) {
            continue;
        }

        if (auto opened = OpenOne(AssetId{next}, pending); !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeCookScriptResolver::OpenOne(AssetId id, Array<Guid>& pending) noexcept {
    Opened entry;
    entry.id = id;
    // 1) 연다(다른 객체를 빌리지 않은 자리 — Open 계약).
    AssetDiagnostic failure;
    // 메모리 부족은 열기 실패로 남기지 않고 위로 전한다(해석 실패 Warning이 아니라 쿠킹 실패다).
    auto package = opener_->Open(id, &failure);
    if (!package && package.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(package.Error());
    }

    if (!package) {
        entry.error = package.Error();
        return opened_.TryPushBack(entry);
    }

    auto script = registry_->FindChild(access_, package.Value(), "");
    if (!script && script.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(script.Error());
    }

    if (!script) {
        entry.error = script.Error();
        return opened_.TryPushBack(entry);
    }

    entry.script = script.Value();
    if (auto pushed = opened_.TryPushBack(entry); !pushed) {
        return pushed;
    }

    // 2) 버전 그래프의 호출 대상을 모은다(빌림은 이 블록 안 — 다음 Open 전에 놓는다). 스크립트가
    //    아니면 해석 때 TypeMismatch로 알린다.
    Array<Guid> called(*allocator_);
    {
        auto borrowed = registry_->Resolve<PlumeScript>(access_, entry.script);
        if (!borrowed) {
            return borrowed.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(borrowed.Error())
                       : Result<void>::Success();
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return value.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(value.Error())
                                                           : Result<void>::Success();
        }

        for (usize index = 0; index < value.Value()->versions.Size(); ++index) {
            auto version =
                registry_->Resolve<PlumeScriptVersion>(access_, value.Value()->versions[index]);
            if (!version) {
                continue;
            }

            auto versionValue = version.Value().Get();
            if (!versionValue) {
                continue;
            }

            if (auto collected =
                    CollectPlumeCallScripts(versionValue.Value()->graph, *allocator_, called);
                !collected) {
                return collected;
            }
        }
    }

    return pending.TryAppend(called.View());
}

const PlumeCookScriptResolver::Opened*
PlumeCookScriptResolver::FindOpened(AssetId id) const noexcept {
    for (const Opened& entry : opened_) {
        if (entry.id == id) {
            return &entry;
        }
    }

    return nullptr;
}

Result<PlumeResolvedScript> PlumeCookScriptResolver::Fail(AssetId script, Guid version,
                                                          StringView reason,
                                                          ErrorCode error) const noexcept {
    Log::Warning(LogPlumeCook,
                 "Plume cook of {Asset} could not resolve script {Script} version {Version}: "
                 "{Reason} ({Error})",
                 owner_, script, version, reason, ErrorCodeName(error));
    return Result<PlumeResolvedScript>::Failure(error);
}

Result<PlumeResolvedScript> PlumeCookScriptResolver::ResolveScript(AssetId script,
                                                                   Guid version) const noexcept {
    for (const Resolved& entry : resolved_) {
        if (entry.id == script && entry.version == version) {
            auto value = entry.borrow.Get();
            if (!value) {
                return Result<PlumeResolvedScript>::Failure(value.Error());
            }

            return Result<PlumeResolvedScript>::Success(MakeResolved(entry, *value.Value()));
        }
    }

    const Opened* opened = FindOpened(script);
    if (opened == nullptr) {
        return Fail(script, version, "the script is not a cook dependency", ErrorCode::NotFound);
    }

    if (opened->error != ErrorCode::None) {
        return Fail(script, version, "the script package did not open", opened->error);
    }

    auto added = resolved_.TryEmplaceBack(*allocator_);
    if (!added) {
        return Result<PlumeResolvedScript>::Failure(added.Error());
    }

    Resolved& entry = *added.Value();
    entry.id = script;
    entry.version = version;
    // 실패하면 넣은 칸을 지운다(다음 호출이 같은 실패를 다시 본다).
    auto discard = [&](StringView reason, ErrorCode error) noexcept {
        (void)resolved_.TryPopBack();
        return Fail(script, version, reason, error);
    };

    auto borrowed = registry_->Resolve<PlumeScript>(access_, opened->script);
    if (!borrowed) {
        return discard(borrowed.Error() == ErrorCode::TypeMismatch
                           ? StringView("the representative asset is not a Plume script")
                           : StringView("the script could not be opened"),
                       borrowed.Error());
    }

    entry.script = Move(borrowed.Value());
    auto value = entry.script.Get();
    if (!value) {
        return discard("the script could not be read", value.Error());
    }

    const Guid wanted = version == Guid{} ? value.Value()->exposedVersion : version;
    ObjectHandle pickedHandle;
    for (usize index = 0; index < value.Value()->versions.Size(); ++index) {
        auto candidate =
            registry_->Resolve<PlumeScriptVersion>(access_, value.Value()->versions[index]);
        if (!candidate) {
            continue;
        }

        auto candidateValue = candidate.Value().Get();
        if (candidateValue && candidateValue.Value()->version.id == wanted) {
            entry.borrow = Move(candidate.Value());
            pickedHandle = value.Value()->versions[index];
            break;
        }
    }

    auto picked = entry.borrow.Get();
    if (!picked) {
        return discard("the script has no such version", ErrorCode::NotFound);
    }

    NamePool* names = registry_->Names();
    if (names == nullptr) {
        return discard("the registry has no name pool", ErrorCode::InvalidArgument);
    }

    if (auto built =
            BuildPlumeCompileVariables(*names, picked.Value()->variables.View(), entry.variables);
        !built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            (void)resolved_.TryPopBack();
            return Result<PlumeResolvedScript>::Failure(ErrorCode::OutOfMemory);
        }

        return discard("a script variable type is unknown", built.Error());
    }

    // 포트 함수 호출 판 올림(UE 로드 갱신 — 9.7.4절 PUD405). 올릴 노드가 있을 때만 사본을 둔다.
    {
        auto made = UniquePtr<nodegraph::GraphDocument>::TryMake(*allocator_, *allocator_);
        if (!made) {
            (void)resolved_.TryPopBack();
            return Result<PlumeResolvedScript>::Failure(made.Error());
        }

        Array<PlumePortUpgradeEntry> entries(*allocator_);
        auto upgraded = PlumeUpgradePortCallsCopy(picked.Value()->graph, *registry_, *allocator_,
                                                  *made.Value(), entries);
        if (!upgraded) {
            if (upgraded.Error() == ErrorCode::OutOfMemory) {
                (void)resolved_.TryPopBack();
                return Result<PlumeResolvedScript>::Failure(ErrorCode::OutOfMemory);
            }

            return discard("the script graph port calls could not be upgraded", upgraded.Error());
        }

        if (upgraded.Value()) {
            entry.upgraded = Move(made.Value());
        }
    }

    if (auto found = FindRecommendation(*picked.Value(), entry.recommendation); !found) {
        if (found.Error() == ErrorCode::OutOfMemory) {
            (void)resolved_.TryPopBack();
            return Result<PlumeResolvedScript>::Failure(ErrorCode::OutOfMemory);
        }

        return discard("the deprecation recommendation has no single asset index entry",
                       found.Error());
    }

    const Guid pickedVersion = picked.Value()->version.id;
    bool recorded = false;
    for (const PlumeCookResolvedVersion& earlier : versions_) {
        recorded = recorded || (earlier.script == script && earlier.version == pickedVersion);
    }

    if (!recorded &&
        !versions_.TryPushBack(PlumeCookResolvedVersion{script, pickedVersion, pickedHandle})) {
        (void)resolved_.TryPopBack();
        return Result<PlumeResolvedScript>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<PlumeResolvedScript>::Success(MakeResolved(entry, *picked.Value()));
}

} // namespace rocks
