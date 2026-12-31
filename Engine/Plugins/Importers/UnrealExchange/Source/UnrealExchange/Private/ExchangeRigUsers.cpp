#include "ExchangeRigUsers.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigAssetCompiler.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectRegistry.h>

#include "UnrealRigFunctions.h"
#include "UnrealRigOpener.h"

namespace rocks::exchange_detail {

namespace exchange_rig_users {

inline constexpr LogCategory LogExchangeRigUsers{"ExchangeRigUsers"};

// 함수를 부르는 것은 빌드 의존, 모듈로 끼운 것은 직접 참조다.
constexpr uint32 UserKinds = DependencyKindBit(PackageDependencyKind::Build) |
                             DependencyKindBit(PackageDependencyKind::Hard);

class PackageRigOpener final : public UnrealRigOpener {
public:
    explicit PackageRigOpener(EditorPackageSet& packages) noexcept : packages_(packages) {
    }

    ObjectRegistry& Registry() noexcept override {
        return packages_.Registry();
    }

    ObjectAccessContext Access() const noexcept override {
        return packages_.Access();
    }

    Result<ObjectHandle> Open(AssetId id) noexcept override {
        const auto package = packages_.Open(id);
        return package ? packages_.Registry().FindChild(packages_.Access(), package.Value(), "")
                       : Result<ObjectHandle>::Failure(package.Error());
    }

private:
    EditorPackageSet& packages_;
};

struct User {
    AssetId id;
    // 다시 임포트한 에셋의 번호다.
    uint32 source = ExchangeNoIndex;
    // 이번 실행이 임포트한 rig다. 그것을 쓰는 rig만 찾는다.
    bool isImported = false;
};

class Checker {
public:
    Checker(AssetService& service, Allocator& allocator) noexcept
        : service_(service), allocator_(allocator), opener_(service.Packages()) {
    }

    // 다시 임포트한 rig에서 시작해 쓰는 rig를 모두 찾는다.
    Result<void> Find(const ExchangeBundle& bundle, const ExchangeImportResult& result,
                      Array<User>& out) noexcept {
        HashSet<Guid> known(allocator_);
        // 새로 만든 rig도 이미 확인한 것이다.
        for (const uint32 asset : result.Order()) {
            const ExchangeAssetOutcome& outcome = result.Outcome(asset);
            const bool isReimported = outcome.state == ExchangeOutcomeState::Reimported;
            if (bundle.Assets()[asset].exchangeClass != ExchangeClass::ControlRig ||
                (!isReimported && outcome.state != ExchangeOutcomeState::Created)) {
                continue;
            }

            const auto added = known.Add(outcome.id.value);
            auto kept = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            kept =
                kept && isReimported ? out.TryPushBack(User{outcome.id, asset, true}) : Move(kept);
            if (!kept) {
                return kept;
            }
        }

        Array<const AssetIndexEntry*> entries(allocator_);
        // 찾는 동안 늘어난다.
        for (usize index = 0; index < out.Size(); ++index) {
            const User from = out[index];
            entries.Clear();
            if (auto listed = service_.Index().Referencers(from.id, UserKinds, entries); !listed) {
                return listed;
            }

            for (const AssetIndexEntry* entry : entries) {
                if (entry->type != TypeIdOf<ControlRig>()) {
                    continue;
                }

                const auto added = known.Add(entry->id.value);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                if (added.Value() != InsertOutcome::Inserted) {
                    continue;
                }

                if (auto kept = out.TryPushBack(User{entry->id, from.source, false}); !kept) {
                    return kept;
                }
            }
        }

        return Result<void>::Success();
    }

    // 거짓이면 깨진 rig다. 오류: 할당과 이름의 오류.
    Result<bool> Check(AssetId id, StringView path) noexcept {
        const auto checked = Compile(id, path);
        if (checked) {
            return Result<bool>::Success(checked.Value());
        }

        if (checked.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(checked.Error());
        }

        Log::Warning(LogExchangeRigUsers, "The Control Rig {Path} cannot be checked ({Error})",
                     path, ErrorCodeName(checked.Error()));
        return Result<bool>::Success(false);
    }

private:
    Result<bool> Compile(AssetId id, StringView path) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        using Compiled = Result<bool>;
        ObjectRegistry& registry = opener_.Registry();
        const ObjectAccessContext access = opener_.Access();
        if (auto ready = PrepareNodes(*registry.Names()); !ready) {
            return Compiled::Failure(ready.Error());
        }

        const auto opened = opener_.Open(id);
        if (!opened) {
            return Compiled::Failure(opened.Error());
        }

        UnrealRigFunctions functions(allocator_, nodes_.Get());
        if (auto gathered = functions.GatherCalls(opener_, opened.Value()); !gathered) {
            return Compiled::Failure(gathered.Error());
        }

        auto borrowed = registry.Resolve<ControlRig>(access, opened.Value());
        if (!borrowed) {
            return Compiled::Failure(borrowed.Error());
        }

        const auto rig = borrowed.Value().Get();
        if (!rig) {
            return Compiled::Failure(rig.Error());
        }

        ControlRigModuleRigs modules(allocator_);
        if (auto read = modules.Open(registry, access, *rig.Value()); !read) {
            return Compiled::Failure(read.Error());
        }

        nodegraph::GraphDiagnosticList problems(allocator_);
        Array<uint8> program(allocator_);
        const auto compiled =
            CompileControlRigAsset(*rig.Value(), *nodes_, allocator_, problems, program, nullptr,
                                   ControlRigDebugNodes::Keep, &functions, &modules);
        if (compiled) {
            return Compiled::Success(true);
        }

        for (const nodegraph::GraphDiagnostic& problem : problems.items) {
            if (problem.severity == nodegraph::GraphDiagnosticSeverity::Error) {
                Log::Warning(LogExchangeRigUsers, "The Control Rig {Path}: {Message} (node {Node})",
                             path, problem.message.View(), problem.node);
            }
        }

        return compiled.Error() == ErrorCode::InvalidArgument ? Compiled::Success(false)
                                                              : Compiled::Failure(compiled.Error());
#else
        (void)id;
        (void)path;
        return Result<bool>::Failure(ErrorCode::Unsupported);
#endif
    }

    // 등록표는 비싸므로 하나를 함께 쓴다.
    Result<void> PrepareNodes(NamePool& names) noexcept {
        if (nodes_) {
            return Result<void>::Success();
        }

        auto made = UniquePtr<ControlRigDocumentNodeRegistry>::TryMake(allocator_, allocator_,
                                                                       names, EngineRigNodes());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto updated = made.Value()->Update(); !updated) {
            return updated;
        }

        nodes_ = Move(made.Value());
        return Result<void>::Success();
    }

    AssetService& service_;
    Allocator& allocator_;
    PackageRigOpener opener_;
    UniquePtr<ControlRigDocumentNodeRegistry> nodes_;
};

Result<void> CheckUser(Checker& checker, const User& user, AssetService& service,
                       ExchangeDiagnostics& diagnostics) noexcept {
    // 패키지를 여는 것은 색인을 바꾸지 않는다.
    const auto entry = service.Index().FindById(user.id);
    if (!entry) {
        // 같은 id의 파일이 둘이면 어느 것인지 알 수 없다. 색인의 진단이 알린다.
        return Result<void>::Success();
    }

    const StringView path = entry.Value()->path.View();
    const auto isWhole = checker.Check(user.id, path);
    if (!isWhole) {
        return Result<void>::Failure(isWhole.Error());
    }

    if (isWhole.Value()) {
        return Result<void>::Success();
    }

    ExchangeDiagnosticInput input;
    input.code = AssetDiagnosticCode::RigUserBroken;
    input.issue = ExchangeIssue::BrokenUser;
    input.asset = user.source;
    input.text = path;
    return diagnostics.TryAdd(input);
}

} // namespace exchange_rig_users

Result<void> CheckRigUsers(const ExchangeBundle& bundle, const ExchangeImportResult& result,
                           AssetService& service, Allocator& allocator,
                           ExchangeDiagnostics& diagnostics) noexcept {
    using namespace exchange_rig_users;
    Checker checker(service, allocator);
    Array<User> users(allocator);
    if (auto found = checker.Find(bundle, result, users); !found) {
        return found;
    }

    EditorPackageSet& packages = service.Packages();
    Array<AssetId> before(allocator);
    for (const User& user : users) {
        if (user.isImported) {
            continue;
        }

        // rig마다 닫아 프로젝트의 rig가 모두 열려 있지 않게 한다.
        before.Clear();
        if (auto collected = packages.CollectOpen(before); !collected) {
            return collected;
        }

        auto checked = CheckUser(checker, user, service, diagnostics);
        auto closed = packages.CloseTemporary(before.View());
        if (!checked || !closed) {
            return checked ? Move(closed) : Move(checked);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
