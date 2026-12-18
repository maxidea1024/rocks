#include <AssetTextSource/WorldBodyTextGather.h>

#include "AssetTextSourceAllocator.h"
#include "AssetTextSourceGather.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <Localization/TextMemory.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabLimits.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Level.generated.h>
#include <World/Level.h>

// 레벨·Prefab 본문에 저장된 에셋 문구 모으기(Docs/Design/Localization 7.3절 "LZ5c3d2b 구현 규칙").
namespace rocks {

namespace {

constexpr LogCategory LogWorldBodyText{"AssetTextSource"};

// 레벨 본문 노드 0(Level)의 노드 글자다.
constexpr StringView LevelNodeText = "Level";

// 레벨 본문의 Level 노드 번호다(LevelBody — 노드 0이 Level).
constexpr usize LevelNodeIndex = 0;

const char* KindName(WorldBodyTextKind kind) noexcept {
    return kind == WorldBodyTextKind::Level ? "Level" : "Prefab";
}

bool ValidInput(const WorldBodyTextInput& input) noexcept {
    if (input.types == nullptr || input.asset.IsEmpty() || input.file.IsEmpty()) {
        return false;
    }

    if (input.kind == WorldBodyTextKind::Level) {
        return input.prefabNodes.IsEmpty();
    }

    return input.binder == nullptr && input.levelPlacements == nullptr;
}

// 레벨 노드 0(Level)의 배치 기록을 out에 차례대로 깊은 복사한다(out을 먼저 비운다 — out의
// allocator로).
Result<void> CopyPlacements(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle levelNode, Array<InstancedStruct<>>& out) noexcept {
    // 노드 0이 Level인지는 NodeText가 확인했다(여기 실패는 Registry 오류 그대로다).
    auto level = registry.Resolve<Level>(access, levelNode);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    auto pointer = level.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    out.Clear();
    const Span<const InstancedStruct<>> placements = pointer.Value()->Placements();
    if (auto reserved = out.TryReserve(placements.Size()); !reserved) {
        return reserved;
    }

    for (const InstancedStruct<>& element : placements) {
        auto copy = element.TryClone(out.GetAllocator());
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = out.TryPushBack(Move(copy.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 노드 하나의 노드 글자를 짓는다(레벨 노드 0 — Level, 레벨의 그 밖 — Actor entity Guid, Prefab —
// NodeGuid).
Result<void> NodeText(const WorldBodyTextInput& input, ObjectRegistry& registry,
                      const ObjectAccessContext& access, usize index, ObjectHandle node,
                      String& out) noexcept {
    out.Clear();
    if (input.kind == WorldBodyTextKind::Prefab) {
        return detail::AppendGuidText(input.prefabNodes[index], out);
    }

    if (index == LevelNodeIndex) {
        // 노드 0은 Level이어야 한다(레벨 본문 계약 — 다른 본문을 레벨로 넘기면 자리를 지을 수
        // 없다).
        if (auto level = registry.Resolve<Level>(access, node); !level) {
            if (level.Error() != ErrorCode::TypeMismatch) {
                return Result<void>::Failure(level.Error());
            }

            Log::Error(LogWorldBodyText, "Level body of {Asset} does not start with a level node",
                       input.asset);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return out.TryAppend(LevelNodeText);
    }

    auto actor = registry.Resolve<Actor>(access, node);
    if (!actor) {
        if (actor.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(actor.Error());
        }

        Log::Error(LogWorldBodyText,
                   "Level body of {Asset} has a node {Index} without an outer that is neither the "
                   "level nor an actor",
                   input.asset, index);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pointer = actor.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return detail::AppendGuidText(pointer.Value()->GetEntityGuid(), out);
}

// root(Outer 없는 노드)마다 모아 out 뒤에 붙인다.
Result<void> GatherRoots(const WorldBodyTextInput& input, ObjectRegistry& registry,
                         const ObjectAccessContext& access, Span<const uint32> roots,
                         Span<const ObjectHandle> nodes, AssetTextGatherResult& out) noexcept {
    String node(TextAllocator());
    AssetTextGatherResult gathered;
    for (const uint32 index : roots) {
        if (auto named = NodeText(input, registry, access, index, nodes[index], node); !named) {
            return named;
        }

        if (auto done =
                detail::GatherNodeTexts(registry, access, nodes[index], node.View(), input.asset,
                                        input.file, input.resolver, gathered, out);
            !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

// 본문 해석 1단계다(편집 기본값, 풀리지 않은 이벤트 바인딩은 남긴다 — 복제 hook과 같은 옵션, 모르는
// 형은 건너뛰지 않는다).
Result<UniquePtr<WorldBodyStage>> BeginBody(const WorldBodyTextInput& input,
                                            ObjectRegistry& registry,
                                            const ObjectAccessContext& access) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    WorldBodyLoadOptions load = detail::MakeAssetTextLoadOptions();
    if (input.kind == WorldBodyTextKind::Level) {
        return BeginLevelBody(allocator, registry, *input.types, access, input.bytes, input.tables,
                              load);
    }

    load.limits = MakePrefabGraphLimits();
    load.label = "Prefab body";
    return BeginWorldBody(allocator, registry, *input.types, access, input.bytes, input.tables,
                          load);
}

// 임시 Registry에 본문을 풀고 모은다(Registry 닫기·binder 풀기는 부르는 쪽).
Result<void> DecodeAndGather(const WorldBodyTextInput& input, ObjectRegistry& registry,
                             const ObjectAccessContext& access, Span<const uint32> roots,
                             AssetTextGatherResult& out) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    auto stage = BeginBody(input, registry, access);
    if (!stage) {
        return Result<void>::Failure(stage.Error());
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return valid;
    }

    Array<RootRef<Object>> held(allocator);
    if (auto sized = held.TryResize(roots.Size()); !sized) {
        return sized;
    }

    ConstructionContext transaction(registry, access);
    if (auto committed = CommitWorldBody(*stage.Value(), transaction, roots, held.View(), {});
        !committed) {
        transaction.Rollback();
        return committed;
    }

    const Span<const ObjectHandle> nodes = stage.Value()->Nodes();
    if (auto gathered = GatherRoots(input, registry, access, roots, nodes, out); !gathered) {
        return gathered;
    }

    // GatherRoots가 노드 0이 Level인지 이미 확인했다(노드 0은 언제나 root다 — outer는 앞 노드만
    // 가리키고 노드 0개 본문은 ReadGraphNodeTable이 CorruptData로 거부한다).
    if (input.levelPlacements == nullptr) {
        return Result<void>::Success();
    }

    return CopyPlacements(registry, access, nodes[LevelNodeIndex], *input.levelPlacements);
}

} // namespace

Result<void> GatherWorldBodyTexts(const WorldBodyTextInput& input,
                                  AssetTextGatherResult& out) noexcept {
    if (!ValidInput(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 본문 없는 Prefab(variant·중첩만 담은 prefab)은 모을 노드가 없다. 본문 byte 없이 다른 칸만
    // 있으면 손상이다(ResolvePrefabArchetype과 같은 규칙).
    if (input.kind == WorldBodyTextKind::Prefab && input.bytes.IsEmpty()) {
        const bool bare = input.prefabNodes.IsEmpty() && input.tables.types.IsEmpty() &&
                          input.tables.subobjects.IsEmpty();
        return bare ? Result<void>::Success() : Result<void>::Failure(ErrorCode::CorruptData);
    }

    Allocator& allocator = detail::AssetTextSourceAllocator();
    const ObjectGraphLimits limits =
        input.kind == WorldBodyTextKind::Level ? MakeLevelGraphLimits() : MakePrefabGraphLimits();
    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadGraphNodeTable(allocator, input.bytes, limits, table); !read) {
        return read;
    }

    if (input.kind == WorldBodyTextKind::Prefab && input.prefabNodes.Size() != table.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<uint32> roots(allocator);
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].outer != 0) {
            continue;
        }

        if (auto pushed = roots.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    RegistryOptions options;
    options.names = input.names;
    ObjectRegistry temporary(allocator, *input.types, detail::AssetTextRegistryContext, options);
    const ObjectAccessContext access = temporary.OwnerAccess();
    // 부르는 쪽이 다른 Registry의 접근 scope 안이어도 임시 Registry는 그 문맥으로 연다.
    ObjectAccessScope scope(access);
    bool bound = false;
    ErrorCode error = ErrorCode::None;
    if (input.binder != nullptr) {
        if (auto binding = input.binder->Bind(temporary); !binding) {
            Log::Error(LogWorldBodyText,
                       "{Kind} body of {Asset} could not bind the script runtime: {Error}",
                       KindName(input.kind), input.asset, ErrorCodeName(binding.Error()));
            error = binding.Error();
        } else {
            bound = true;
        }
    }

    if (error == ErrorCode::None) {
        if (auto gathered = DecodeAndGather(input, temporary, access, roots.View(), out);
            !gathered) {
            error = gathered.Error();
        }
    }

    auto closed = temporary.Shutdown(access);
    if (!closed && error == ErrorCode::None) {
        error = closed.Error();
    }

    if (bound) {
        if (closed) {
            input.binder->Release(temporary);
        } else {
            Log::Error(LogWorldBodyText,
                       "{Kind} body of {Asset} left objects after shutdown; the script runtime "
                       "stays bound",
                       KindName(input.kind), input.asset);
        }
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks
