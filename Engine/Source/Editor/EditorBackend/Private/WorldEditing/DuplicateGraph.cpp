#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateGraph.h"

#include "ImportExternals.h"
#include "StructuralGraphLimits.h"

#include <Object/NativeEditData.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// 사본에 옮기지 않는 필드다(UE PPF_Duplicate).
constexpr uint32 DuplicateSkippedFlags =
    static_cast<uint32>(FieldFlags::DuplicateTransient) |
    static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient);

} // namespace

Result<bool> IsUnsavedActor(World& world, ObjectHandle actor) noexcept {
    if (world.IsTransientActor(actor) || world.IsEditorPreviewActor(actor)) {
        return Result<bool>::Success(true);
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    return lease ? IsUnsaveableObject(world.Objects(), world.Access(), actor, lease.Value())
                 : Result<bool>::Failure(lease.Error());
}

Result<void> AppendDuplicateNodes(World& world, ObjectHandle root, Array<ObjectHandle>& nodes,
                                  HashSet<ObjectHandle>& skipped) noexcept {
    Array<ObjectHandle> subtree(nodes.GetAllocator());
    if (auto collected = world.CollectSubtree(root, subtree); !collected) {
        return collected;
    }

    return AppendSavedNodes(world.Objects(), world.Access(), subtree.View(), nodes, skipped);
}

Result<void> AppendSavedNodes(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectHandle> subtree, Array<ObjectHandle>& nodes,
                              HashSet<ObjectHandle>& skipped) noexcept {
    for (const ObjectHandle node : subtree) {
        auto outer = registry.GetOuter(access, node);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        // Outer가 늘 앞에 온다.
        bool skip = !outer.Value().IsNull() && skipped.Contains(outer.Value());
        if (!skip) {
            auto lease = registry.AcquireType(access, node);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            auto unsaveable = IsUnsaveableObject(registry, access, node, lease.Value());
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            skip = unsaveable.Value();
        }

        if (skip) {
            if (auto added = skipped.Add(node); !added) {
                return Result<void>::Failure(added.Error());
            }

            continue;
        }

        if (auto pushed = nodes.TryPushBack(node); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SaveDuplicateGraph(ObjectRegistry& registry, const ObjectAccessContext& access,
                                Span<const ObjectHandle> nodes, DuplicateGraph& out) noexcept {
    ImportAllExternals hooks;
    ObjectGraphSaveOptions options;
    options.limits = MakeStructuralGraphLimits();
    options.unsaveable = UnsaveablePolicy::Exclude;
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.policy.excludedFlags = DuplicateSkippedFlags;
    options.hooks = &hooks;
    auto saved = SaveObjectGraphSet(out.bytes.GetAllocator(), registry, access, nodes, options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    const Span<const GraphExternal> externals = saved.Value().Externals();
    out.importTypes.Clear();
    out.imports.Clear();
    if (!out.importTypes.TryReserve(externals.Size()) ||
        !out.imports.TryReserve(externals.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const GraphExternal& external : externals) {
        const bool dead = external.type == TypeId{};
        (void)out.importTypes.TryPushBack(external.type); // 예약했다
        (void)out.imports.TryPushBack(dead ? ObjectHandle{} : external.target);
    }

    out.bytes = saved.Value().TakeBytes();
    return Result<void>::Success();
}

Result<UniquePtr<ObjectGraphStage>> MakeDuplicateStage(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       const DuplicateGraph& graph,
                                                       ObjectHandle baseOuter,
                                                       Span<const StringView> baseNames) noexcept {
    using Out = Result<UniquePtr<ObjectGraphStage>>;
    ObjectGraphInput input;
    input.bytes = graph.bytes.View();
    input.importTypes = graph.importTypes.View();
    if (!baseOuter.IsNull()) {
        auto base = registry.DescribeOuter(access, baseOuter);
        if (!base) {
            return Out::Failure(base.Error());
        }

        input.hasBase = true;
        input.base = base.Value();
        input.baseNames = baseNames;
    }

    ObjectGraphLoadOptions options;
    options.limits = MakeStructuralGraphLimits();
    // 함수를 찾지 못한 연결도 소스처럼 남긴다.
    options.keepUnresolvedEventBindings = true;
    Allocator& allocator = graph.bytes.GetAllocator();
    auto made = UniquePtr<ObjectGraphStage>::TryMake(allocator, allocator, registry,
                                                     registry.Types(), access, Move(options));
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto valid = made.Value()->Validate(input); !valid) {
        return Out::Failure(valid.Error());
    }

    return made;
}

Result<void> CopyDuplicateNativeData(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access,
                                     Span<const ObjectHandle> from,
                                     Span<const ObjectHandle> to) noexcept {
    // 큰 지형의 편집 데이터는 수백 MB다. 노드 하나씩 옮겨 가장 큰 하나만큼만 든다.
    Array<uint8> bytes(allocator);
    for (usize node = 0; node < from.Size(); ++node) {
        auto has = HasNativeEditData(registry, access, from[node]);
        if (!has) {
            return Result<void>::Failure(has.Error());
        }

        if (!has.Value()) {
            continue;
        }

        bytes.Clear();
        if (auto written = WriteNodeNativeEditData(registry, access, from[node],
                                                   NativeEditDataPurpose::Duplicate, bytes);
            !written) {
            return written;
        }

        if (auto read = ReadNodeNativeEditData(registry, access, to[node],
                                               NativeEditDataPurpose::Duplicate, bytes.View());
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
