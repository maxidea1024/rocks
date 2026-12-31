#include "PrefabBodyRecode.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabRevision.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

// PrefabAsset 제자리 문구 재발급 hook이다(Docs/Design/Localization/07-TranslationFiles/
// 07.03-TextSync.ko.md "LZ5c3e2b1 구현 규칙" e2b1b2 — text-fix-ids `--apply`).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabTextReissue{"PrefabTextReissue"};
// 재발급이 본문을 해석하는 임시 Registry 문맥이다(World 장부 밖 — 복제와 다른 값).
constexpr ContextId PrefabReissueRegistryContext{0x50524649535355ull, 1};

// 값을 맞바꾼다(Array·ContentHash·PrefabOverrideSet — 이동만 쓴다).
template <typename T>
void SwapPrefabReissueValue(T& left, T& right) noexcept {
    T held(Move(left));
    left = Move(right);
    right = Move(held);
}

// 재발급한 대표 칸 값이다(바뀌는 칸만 — 본문 노드·별칭·행은 그대로다). 쓰기 동안만 메모리 칸과
// 맞바꾼다 — Write와 Restore가 같은 맞바꾸기다(Restore는 성공한 Write 뒤에만 불린다).
class PrefabReissueFields final : public AssetDuplicateFields {
public:
    explicit PrefabReissueFields(Allocator& allocator) noexcept
        : overrides(allocator), nested(allocator) {
    }

    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle asset) noexcept override {
        return SwapWithAsset(registry, access, asset);
    }

    void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                 ObjectHandle asset) noexcept override {
        // 되돌리지 못하면 메모리에 쓰기용 칸이 남는다(저장 상태와 메모리가 어긋남) — 계약 위반이다.
        if (auto swapped = SwapWithAsset(registry, access, asset); !swapped) {
            Log::Error(LogPrefabTextReissue,
                       "Prefab text reissue could not restore the prefab fields after writing: "
                       "{Error}",
                       ErrorCodeName(swapped.Error()));
            platform::Fatal("Prefab text reissue left written fields on the prefab");
        }
    }

    ContentHash contentRevision{};
    PrefabOverrideSet overrides;
    Array<PrefabPlacement> nested;

private:
    // 칸을 asset과 맞바꾼다. asset을 쓰기로 얻지 못하면 아무것도 바꾸지 않는다.
    Result<void> SwapWithAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle asset) noexcept {
        auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        PrefabAsset& prefab = *pointer.Value();
        SwapPrefabReissueValue(prefab.contentRevision, contentRevision);
        SwapPrefabReissueValue(prefab.overrides, overrides);
        SwapPrefabReissueValue(prefab.nested, nested);
        return Result<void>::Success();
    }
};

// 재발급 실패 원인을 남긴다(sink는 오류만 받는다 — 조용히 실패하지 않는다).
Result<void> ReissueFailed(AssetId prefab, const char* step, ErrorCode error) noexcept {
    Log::Error(LogPrefabTextReissue, "Prefab {Prefab} text reissue failed while {Step}: {Error}",
               prefab.value, step, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 저장한 contentRevision이 지금 코드로 다시 센 값과 다르다(클래스 배치·기본값·본문 형식·구성이
// 저장 뒤 바뀜 — 고른 id 유무보다 먼저 거부한다).
Result<void> ReissueStale(AssetId prefab) noexcept {
    Log::Error(LogPrefabTextReissue,
               "Prefab {Prefab} no longer encodes to its saved content revision (class layouts, "
               "defaults or the body format changed since it was saved); save it again before "
               "giving its asset texts new ids",
               prefab.value);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 자기 override 집합과 중첩 배치 집합 payload의 고른 id를 바꾼다. 반환은 바꾼 Text 값 수다.
// 오류: RewritePrefabOverrideTextIds의 오류.
Result<usize> RewriteReissueOverrides(Allocator& allocator, PrefabReissueFields& fields,
                                      AssetId owner, Span<const Guid> chosen) noexcept {
    auto own = RewritePrefabOverrideTextIds(allocator, fields.overrides, owner, chosen);
    if (!own) {
        return own;
    }

    usize rewritten = own.Value();
    for (PrefabPlacement& placement : fields.nested) {
        auto inner = RewritePrefabOverrideTextIds(allocator, placement.overrides, owner, chosen);
        if (!inner) {
            return inner;
        }

        rewritten += inner.Value();
    }

    return Result<usize>::Success(rewritten);
}

} // namespace

namespace prefab_editor_detail {

bool SamePrefabBodyTables(const WorldBodyDescription& description, Span<const WorldBodyType> types,
                          Span<const WorldBodySubobject> subobjects) noexcept {
    if (description.types.Size() != types.Size() ||
        description.subobjects.Size() != subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const WorldBodyType& made = description.types[index];
        const WorldBodyType& kept = types[index];
        if (made.type != kept.type || made.schemaVersion != kept.schemaVersion ||
            made.classDefaults != kept.classDefaults) {
            return false;
        }
    }

    for (usize index = 0; index < subobjects.Size(); ++index) {
        const WorldBodySubobject& made = description.subobjects[index];
        const WorldBodySubobject& kept = subobjects[index];
        if (made.owner != kept.owner || made.subobject != kept.subobject ||
            made.defaults != kept.defaults) {
            return false;
        }
    }

    return true;
}

Result<void> ReissuePrefabTexts(const AssetTypeHookContext& context, Span<const Guid> chosen,
                                AssetDuplicateSink& sink) noexcept {
    // 빈 목록은 "모두"(복제)라 제자리 재발급에 쓸 수 없다.
    if (chosen.IsEmpty() || !IsChosenTextIdList(chosen)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    auto fields = UniquePtr<PrefabReissueFields>::TryMake(allocator, allocator);
    if (!fields) {
        return Result<void>::Failure(fields.Error());
    }

    PrefabReissueFields& made = *fields.Value();
    BulkDataRef body{};
    AssetId self{};
    ContentHash revision{};
    AssetId base{};
    Array<PrefabNodeInfo> info(allocator);
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    Array<PrefabCrossReference> crossReferences(allocator);
    Array<PrefabNodeAlias> aliases(allocator);
    Array<PrefabPathAlias> pathAliases(allocator);
    {
        auto asset = registry.Resolve<PrefabAsset>(context.access, context.object);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto value = asset.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const PrefabAsset& prefab = *value.Value();
        body = prefab.body;
        self = prefab.Id();
        revision = prefab.contentRevision;
        base = prefab.base.asset;
        bool copied = info.TryAppend(prefab.nodeInfo.View()) &&
                      types.TryAppend(prefab.bodyTypes.View()) &&
                      subobjects.TryAppend(prefab.bodySubobjects.View()) &&
                      CopyPrefabOverrideSet(prefab.overrides, made.overrides) &&
                      made.nested.TryReserve(prefab.nested.Size()) &&
                      crossReferences.TryReserve(prefab.crossReferences.Size()) &&
                      aliases.TryReserve(prefab.aliases.Size()) &&
                      pathAliases.TryReserve(prefab.pathAliases.Size());
        for (usize index = 0; copied && index < prefab.nested.Size(); ++index) {
            PrefabPlacement placement(allocator);
            copied = GeneratedType<PrefabPlacement>::CopyValue(placement, prefab.nested[index],
                                                               allocator) &&
                     made.nested.TryPushBack(Move(placement));
        }

        for (usize index = 0; copied && index < prefab.crossReferences.Size(); ++index) {
            PrefabCrossReference row(allocator);
            copied = GeneratedType<PrefabCrossReference>::CopyValue(
                         row, prefab.crossReferences[index], allocator) &&
                     crossReferences.TryPushBack(Move(row));
        }

        for (usize index = 0; copied && index < prefab.aliases.Size(); ++index) {
            PrefabNodeAlias alias(allocator);
            copied = GeneratedType<PrefabNodeAlias>::CopyValue(alias, prefab.aliases[index],
                                                               allocator) &&
                     aliases.TryPushBack(Move(alias));
        }

        for (usize index = 0; copied && index < prefab.pathAliases.Size(); ++index) {
            PrefabPathAlias alias(allocator);
            copied = GeneratedType<PrefabPathAlias>::CopyValue(alias, prefab.pathAliases[index],
                                                               allocator) &&
                     pathAliases.TryPushBack(Move(alias));
        }

        if (!copied) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 새 id는 자기 id에서 파생한다(제자리 — 미리보기 줄과 같은 값). 대표 id와 다르면 문맥 오류다.
    if (!(self == context.asset)) {
        Log::Error(LogPrefabTextReissue,
                   "Prefab {Prefab} text reissue was called for asset {Asset}; the hook context "
                   "must name the prefab itself",
                   self.value, context.asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 구성 view는 made 칸을 본다 — 다시 쓰기 전에는 저장한 구성, 뒤에는 새 구성이다.
    const PrefabCompositionView composition{
        base,           &made.overrides,   made.nested.View(), crossReferences.View(),
        aliases.View(), pathAliases.View()};

    // 본문 없는 prefab(variant·중첩만·빈 prefab)은 집합 payload만 바꾼다(revision은 빈 본문과
    // 구성의 해시 — 저장과 같다).
    if (info.IsEmpty()) {
        NamePool* names = registry.Names();
        if (names == nullptr) {
            return ReissueFailed(self, "checking the content revision", ErrorCode::InvalidArgument);
        }

        auto saved = ComputePrefabContentRevision(*names, {}, {}, composition);
        if (!saved) {
            return ReissueFailed(self, "checking the content revision", saved.Error());
        }

        if (!(saved.Value() == revision)) {
            return ReissueStale(self);
        }

        auto rewritten = RewriteReissueOverrides(allocator, made, self, chosen);
        if (!rewritten) {
            return ReissueFailed(self, "rewriting the override texts", rewritten.Error());
        }

        if (rewritten.Value() == 0) {
            return Result<void>::Success();
        }

        auto counted = ComputePrefabContentRevision(*names, {}, {}, composition);
        if (!counted) {
            return ReissueFailed(self, "counting the content revision", counted.Error());
        }

        made.contentRevision = counted.Value();
        return sink.ReplaceFields(UniquePtr<AssetDuplicateFields>(Move(fields.Value())));
    }

    auto bytes = sink.ReadBulk(body);
    if (!bytes) {
        return ReissueFailed(self, "reading the body", bytes.Error());
    }

    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadGraphNodeTable(allocator, bytes.Value(), MakePrefabGraphLimits(), table);
        !read) {
        return ReissueFailed(self, "reading the body node table", read.Error());
    }

    Array<uint32> rootNodes(allocator);
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].outer == 0 && !rootNodes.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<RootRef<Object>> held(allocator);
    if (!held.TryResize(rootNodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto packed = PrefabBodyPacksArrays(bytes.Value());
    if (!packed) {
        return ReissueFailed(self, "reading the body format", packed.Error());
    }

    const WorldBodyRewrite rewrite{{}, self, chosen};
    PrefabBodyEncodeResult encoded(allocator);
    usize rewritten = 0;
    bool stale = false;
    ErrorCode error = ErrorCode::None;
    const char* step = "loading the body";
    {
        RegistryOptions options;
        options.names = registry.Names();
        ObjectRegistry temporary(allocator, context.types, PrefabReissueRegistryContext, options);
        const ObjectAccessContext access = temporary.OwnerAccess();
        WorldBodyRegistryBinding binding("Prefab", self.value, "text reissue");
        if (WorldBodyNeedsBinding(context.types, types.View())) {
            step = "binding the Sparks program";
            if (auto bound = binding.Bind(temporary); !bound) {
                error = bound.Error();
            } else {
                step = "loading the body";
            }
        }

        if (error == ErrorCode::None) {
            WorldBodyLoadOptions load;
            load.limits = MakePrefabGraphLimits();
            load.configuration = ClassDefaultsConfiguration::Editor;
            load.keepUnresolvedEventBindings = true;
            load.label = "Prefab body";
            auto stage = BeginWorldBody(allocator, temporary, context.types, access, bytes.Value(),
                                        WorldBodyTables{types.View(), subobjects.View()}, load);
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(temporary, access);
                Array<ObjectHandle> roots(allocator);
                PrefabBodyNodeGuids guids(allocator);
                guids.info = info.View();
                if (auto committed = CommitWorldBody(*stage.Value(), transaction, rootNodes.View(),
                                                     held.View(), {});
                    !committed) {
                    transaction.Rollback();
                    error = committed.Error();
                } else if (!roots.TryReserve(held.Size())) {
                    error = ErrorCode::OutOfMemory;
                } else if (auto indexed = guids.Build(stage.Value()->Nodes()); !indexed) {
                    error = indexed.Error();
                } else {
                    for (const RootRef<Object>& root : held) {
                        (void)roots.TryPushBack(root.Handle());
                    }

                    const PrefabNodeGuids lookup{&PrefabBodyNodeGuids::Lookup, &guids};
                    // 본문 SoftEntityId가 가리키는 중첩 Entity는 임시 Registry에 없다 — 저장 때
                    // 검사했으므로 다시 인코딩은 그 검사를 건너뛴다(복제와 같다).
                    PrefabNestedTargets trusted(allocator);
                    trusted.TrustSoftEntities();
                    const PrefabNestedTargets* nestedTargets =
                        made.nested.IsEmpty() ? nullptr : &trusted;
                    step = "checking the content revision";
                    // 묶음 전에 저장한 본문은 묶지 않고 인코딩해야 저장된 revision과 같다. 새
                    // 본문도 원본의 형식을 따라야 고른 id가 없을 때 byte가 그대로다.
                    auto normalized = ComputePrefabNormalizedRevision(
                        allocator, temporary, context.types, access, roots.View(), lookup, self,
                        info.View(), composition, nullptr, nestedTargets, {}, packed.Value());
                    if (!normalized) {
                        error = normalized.Error();
                    } else if (!(normalized.Value().contentRevision == revision)) {
                        stale = true;
                    } else {
                        step = "rewriting the override texts";
                        auto texts = RewriteReissueOverrides(allocator, made, self, chosen);
                        if (!texts) {
                            error = texts.Error();
                        } else {
                            rewritten = texts.Value();
                            step = "encoding the body";
                            if (auto encodedBody =
                                    EncodePrefabBody(allocator, temporary, context.types, access,
                                                     roots.View(), lookup, encoded, nullptr,
                                                     rewrite, nestedTargets, packed.Value());
                                !encodedBody) {
                                error = encodedBody.Error();
                            }
                        }

                        if (error == ErrorCode::None) {
                            step = "counting the content revision";
                            auto counted = ComputePrefabNormalizedRevision(
                                allocator, temporary, context.types, access, roots.View(), lookup,
                                self, info.View(), composition, nullptr, nestedTargets, rewrite,
                                packed.Value());
                            if (!counted) {
                                error = counted.Error();
                            } else {
                                made.contentRevision = counted.Value().contentRevision;
                            }
                        }
                    }
                }

                for (RootRef<Object>& root : held) {
                    root.Reset();
                }
            }
        }

        const auto closed = temporary.Shutdown(access);
        binding.Release(closed.IsOk());
        if (!closed && error == ErrorCode::None) {
            error = closed.Error();
            step = "closing the temporary registry";
        }
    }

    if (error != ErrorCode::None) {
        return ReissueFailed(self, step, error);
    }

    if (stale) {
        return ReissueStale(self);
    }

    if (!SamePrefabBodyTables(encoded.description, types.View(), subobjects.View())) {
        Log::Error(LogPrefabTextReissue,
                   "Prefab {Prefab} body does not keep its body tables after giving its asset "
                   "texts new ids",
                   self.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 다시 인코딩한 byte가 같으면 고른 id가 본문에 없다(본문 bulk를 다시 쓰지 않는다).
    const Span<const uint8> fresh = encoded.bytes.View();
    const bool bodyChanged =
        fresh.Size() != bytes.Value().Size() ||
        !platform::MemoryEquals(fresh.Data(), bytes.Value().Data(), fresh.Size());
    if (!bodyChanged && rewritten == 0) {
        return Result<void>::Success();
    }

    if (bodyChanged) {
        if (auto replaced = sink.ReplaceBulk(body, Move(encoded.bytes)); !replaced) {
            return replaced;
        }
    }

    return sink.ReplaceFields(UniquePtr<AssetDuplicateFields>(Move(fields.Value())));
}

} // namespace prefab_editor_detail

} // namespace rocks
