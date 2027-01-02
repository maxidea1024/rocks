#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>

// 기준·중첩 있는 prefab의 해석 입력
// 모으기다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.13절).
namespace rocks {

namespace prefab_resolve {

constexpr LogCategory LogPrefabResolve{"Prefab"};

// 걷기 시도 수다(입력 모으기가 낡은 키 메모를 만나면 메모를 버리고 한 번 더 걷는다).
constexpr uint32 MaxResolveAttempts = 2;

// 의존 목록이 자기 하나뿐이라는 표지다(잎 prefab — 목록을 따로 만들지 않는다).
constexpr usize SelfOnly = MaxSize;

// 노드 수 추정을 uint32로 담을 때의 상한이다(넘으면 어차피 노드 한도 초과다).
constexpr uint64 NodeEstimateCap = uint64{NumericLimits<uint32>::Max()};

// 자식 간선의 종류다(깊이·사슬 위치가 다르다 — 15.13절).
enum class EdgeKind : uint8 {
    // 기준(같은 층 — 사슬 위치 +1, 깊이 그대로).
    Base,
    // nested·overrides.added 추가 중첩(깊이 +1).
    Nested,
    // nested[i].overrides.added 추가 중첩(깊이 +2 — 중첩 + 그 안 추가).
    NestedAdded
};

struct Child {
    AssetId asset{};
    EdgeKind kind = EdgeKind::Nested;
};

uint32 DepthIncrement(EdgeKind kind) noexcept {
    switch (kind) {
    case EdgeKind::Base:
        return 0;
    case EdgeKind::Nested:
        return 1;
    case EdgeKind::NestedAdded:
        return 2;
    }

    return 0;
}

// 추가 Object·DeclaredSubobject 수다(추가 중첩 인스턴스는 노드가 아니다).
uint32 AddedNodeCount(const PrefabOverrideSet& set) noexcept {
    uint32 count = 0;
    for (const PrefabAddedNode& node : set.added) {
        count += node.kind == PrefabAddedNodeKind::NestedInstance ? 0 : 1;
    }

    return count;
}

// 자식 목록(키의 참조 순서 — 기준, nested 순, overrides.added NestedInstance 순,
// nested[i].overrides.added NestedInstance)과 자기 몫 노드 수다(본문 Object, 자기 overrides와
// nested[i].overrides의 추가 노드 — 지우기를 빼지 않는 상한 추정).
Result<uint32> AppendChildren(AssetId base, uint32 objectCount, const PrefabOverrideSet& overrides,
                              Span<const PrefabPlacement> nested, Array<Child>& out) noexcept {
    uint64 own = uint64{objectCount} + AddedNodeCount(overrides);
    bool appended = base.IsNull() || out.TryPushBack(Child{base, EdgeKind::Base});
    for (const PrefabPlacement& placement : nested) {
        appended = appended && out.TryPushBack(Child{placement.prefab.asset, EdgeKind::Nested});
        own += AddedNodeCount(placement.overrides);
    }

    for (const PrefabAddedNode& node : overrides.added) {
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            appended = appended && out.TryPushBack(Child{node.prefab.asset, EdgeKind::Nested});
        }
    }

    for (const PrefabPlacement& placement : nested) {
        for (const PrefabAddedNode& node : placement.overrides.added) {
            if (node.kind == PrefabAddedNodeKind::NestedInstance) {
                appended =
                    appended && out.TryPushBack(Child{node.prefab.asset, EdgeKind::NestedAdded});
            }
        }
    }

    if (!appended) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(
        static_cast<uint32>(own > NodeEstimateCap ? NodeEstimateCap : own));
}

// 처음 만난 prefab의 머리다(키 입력 표·자식 목록 — 본문 byte는 복사하지 않는다).
struct Head {
    explicit Head(Allocator& allocator) noexcept
        : bodyTypes(allocator), bodySubobjects(allocator), addedTypes(allocator),
          children(allocator) {
    }

    ContentHash contentRevision{};
    // 쿠킹 원형이면 그 키다(0이 아니면 키를 세지 않는다 — Docs/Design/Prefab/29-Pf8Cook.ko.md
    // 16.37.2절 C3).
    ContentHash cookedRevision{};
    uint32 objectCount = 0;
    uint32 ownNodes = 0;
    Array<WorldBodyType> bodyTypes;
    Array<WorldBodySubobject> bodySubobjects;
    // override 집합이 더한 Object 노드 타입이다(키 입력 — 16.37.2절 C5 6).
    Array<TypeId> addedTypes;
    Array<Child> children;
};

// 끝난 prefab이다(이 걷기의 완료 표 — 키 메모에서 옮긴 것도 같다).
struct Done {
    PrefabKeyMemoDependency self{};
    // 의존 목록 번호(lists_ — SelfOnly면 자기 하나).
    usize dependencies = SelfOnly;
};

// 걷는 중인 prefab이다(명시 스택 한 칸).
struct Frame {
    AssetId asset{};
    usize head = 0;
    usize next = 0;
    uint32 depth = 0;
    uint32 chain = 0;
};

bool DependencyLess(const PrefabKeyMemoDependency& left,
                    const PrefabKeyMemoDependency& right) noexcept {
    return GuidLess(left.asset.value, right.asset.value);
}

// 정렬하고 같은 AssetId를 하나로 줄인다.
void SortUnique(Array<PrefabKeyMemoDependency>& dependencies) noexcept {
    algo::Sort(dependencies.View(), &DependencyLess);
    usize kept = 0;
    for (usize index = 0; index < dependencies.Size(); ++index) {
        if (kept != 0 && dependencies[kept - 1].asset == dependencies[index].asset) {
            continue;
        }

        dependencies[kept++] = dependencies[index];
    }

    while (dependencies.Size() > kept) {
        (void)dependencies.TryPopBack();
    }
}

// 머리 복사 visit의 문맥이다.
struct HeadVisit {
    Allocator* allocator = nullptr;
    Head* head = nullptr;
    AssetDiagnostic* failure = nullptr;
    // visit가 불렸는지다(아니면 공급 실패 — 없음·타입 진단을 붙인다).
    bool entered = false;
};

Result<void> CopyHead(const Package&, const PrefabAsset& asset, void* context) noexcept {
    HeadVisit& visit = *static_cast<HeadVisit*>(context);
    visit.entered = true;
    if (auto valid = ValidatePrefabComposition(*visit.allocator, asset,
                                               PrefabOverrideSource::Loaded, visit.failure);
        !valid) {
        return valid;
    }

    Head& head = *visit.head;
    head.contentRevision = asset.contentRevision;
    head.cookedRevision = asset.cookedRevision;
    head.objectCount = asset.objectCount;
    if (!head.bodyTypes.TryAppend(asset.bodyTypes.View()) ||
        !head.bodySubobjects.TryAppend(asset.bodySubobjects.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto added = AppendPrefabAddedTypes(asset.overrides, asset.nested.View(), head.addedTypes);
        !added) {
        return added;
    }

    auto own = AppendChildren(asset.base.asset, asset.objectCount, asset.overrides,
                              asset.nested.View(), head.children);
    if (!own) {
        return Result<void>::Failure(own.Error());
    }

    head.ownNodes = own.Value();
    return Result<void>::Success();
}

// 지금 contentRevision만 읽는다(키 메모 대조 — context는 ContentHash*).
Result<void> ReadRevision(const Package&, const PrefabAsset& asset, void* context) noexcept {
    *static_cast<ContentHash*>(context) = asset.contentRevision;
    return Result<void>::Success();
}

// 입력 복사 visit의 문맥이다.
struct InputVisit {
    AssetId asset{};
    ContentHash key{};
    PrefabArchetypeInput* input = nullptr;
    AssetDiagnostic* failure = nullptr;
};

Result<void> CopyInput(const Package& package, const PrefabAsset& asset, void* context) noexcept {
    InputVisit& visit = *static_cast<InputVisit*>(context);
    return CopyPrefabArchetypeInput(package, asset, visit.asset, visit.key, *visit.input,
                                    visit.failure);
}

// 걷기 한 번의 상태다.
class Walk {
public:
    Walk(const PrefabResolveSources& sources, PrefabArchetypeCache& cache, Allocator& allocator,
         TypeRegistry& types, ClassDefaultsConfiguration configuration,
         AssetDiagnostic& failure) noexcept
        : sources_(sources), cache_(cache), allocator_(allocator), types_(types),
          configuration_(configuration), failure_(failure), heads_(allocator), done_(allocator),
          doneIndex_(allocator), lists_(allocator), stack_(allocator) {
    }

    // 입력 모으기가 낡은 키 메모를 만났는지다(메모를 버렸다 — 다시 걷는다).
    bool Stale() const noexcept {
        return stale_;
    }

    // 실패가 캐시에 기억한 실패를 돌려준 것인지다(첫 실패가 이미 로그를 남겼다 — 다시 남기지
    // 않는다, 15.26절).
    bool Remembered() const noexcept {
        return remembered_;
    }

    // 1단계를 끝낸 root의 키다(WalkHeads 성공 뒤에만 부른다).
    ContentHash RootKey(AssetId root) const noexcept {
        return Known(root)->key;
    }

    // 1단계: 머리 걷기와 키.
    Result<void> WalkHeads(AssetId root) noexcept {
        {
            Array<PrefabKeyMemoDependency> dependencies(allocator_);
            PrefabKeyMemoDependency self{};
            auto usable = UsableMemo(root, dependencies, self);
            if (!usable) {
                return Result<void>::Failure(usable.Error());
            }

            if (usable.Value()) {
                if (auto counted = CountNodes(self.nodes, root, root); !counted) {
                    return counted;
                }

                return AdoptMemo(Move(dependencies));
            }
        }

        auto head = Visit(root, AssetId{}, nullptr);
        if (!head) {
            return Result<void>::Failure(head.Error());
        }

        if (auto counted = CountNodes(heads_[head.Value()].ownNodes, root, root); !counted) {
            return counted;
        }

        if (!stack_.TryPushBack(Frame{root, head.Value(), 0, 0, 0})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return RunStack();
    }

    // 1단계를 값으로 받은 뿌리 머리에서 시작한다(저장 전 판정 — 15.29.3절 7). 뿌리 메모는 보지
    // 않는다(저장할 칸은 메모가 센 칸이 아니다).
    Result<void> WalkFromHead(AssetId root, Head&& head) noexcept {
        if (!heads_.TryPushBack(Move(head))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const usize index = heads_.Size() - 1;
        rootHead_ = index;
        if (auto counted = CountNodes(heads_[index].ownNodes, root, root); !counted) {
            return counted;
        }

        if (!stack_.TryPushBack(Frame{root, index, 0, 0, 0})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return RunStack();
    }

    // WalkFromHead가 성공한 뒤 뿌리 키와 직접 자식 키다(완료 표 — 키 참조 차례). 오류: 할당 실패.
    Result<void> RootKeys(AssetId root, PrefabChainKeys& out) const noexcept {
        const Head& head = heads_[rootHead_];
        out.root = Known(root)->key;
        if (!out.children.TryReserve(head.children.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const Child& child : head.children) {
            (void)out.children.TryPushBack(PrefabChainChild{child.asset, Known(child.asset)->key,
                                                            child.kind == EdgeKind::Base});
        }

        return Result<void>::Success();
    }

    // 명시 스택을 비울 때까지 걷는다(1단계 본체).
    Result<void> RunStack() noexcept {
        while (!stack_.IsEmpty()) {
            Frame& frame = stack_[stack_.Size() - 1];
            const Head& current = heads_[frame.head];
            if (frame.next == current.children.Size()) {
                const Frame finished = frame;
                (void)stack_.TryPopBack();
                if (auto recorded = Finish(finished); !recorded) {
                    return recorded;
                }

                continue;
            }

            const Child child = current.children[frame.next++];
            const AssetId parent = frame.asset;
            const uint32 depth = frame.depth + DepthIncrement(child.kind);
            const uint32 chain = child.kind == EdgeKind::Base ? frame.chain + 1 : 0;
            if (auto stepped = Step(parent, child, depth, chain); !stepped) {
                return stepped;
            }
        }

        return Result<void>::Success();
    }

    // 2단계: 입력 모으기(뿌리부터 너비 우선 — 캐시 적중이면 그 아래로 내려가지 않는다).
    Result<void> CollectInputs(AssetId root, PrefabResolveInput& out) noexcept {
        Array<AssetId> pending(allocator_);
        HashMap<Guid, bool> seen(allocator_);
        if (!pending.TryPushBack(root) || !seen.Insert(root.value, true)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize cursor = 0; cursor < pending.Size(); ++cursor) {
            const AssetId asset = pending[cursor];
            const PrefabKeyMemoDependency* known = Known(asset);
            if (known == nullptr) {
                // 머리 걷기·메모 의존이 모든 의존의 키를 남긴다 — 없으면 메모가 낡았다.
                return MarkStale(asset);
            }

            const ContentHash key = known->key;
            const ContentHash contentRevision = known->contentRevision;
            PrefabResolveEntry entry;
            entry.asset = asset;
            entry.key = key;
            if (SharedPtr<const PrefabArchetype> found = cache_.Find(asset, key)) {
                entry.archetype = Move(found);
                if (!out.entries.TryPushBack(Move(entry))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                continue;
            }

            AssetDiagnosticCode remembered = AssetDiagnosticCode::None;
            if (const ErrorCode error = cache_.FindFailure(asset, key, &remembered);
                error != ErrorCode::None) {
                remembered_ = true;
                return Fail(error, remembered, asset, AssetId{});
            }

            auto input = UniquePtr<PrefabArchetypeInput>::TryMake(allocator_, allocator_);
            if (!input) {
                return Result<void>::Failure(input.Error());
            }

            InputVisit visit{asset, key, input.Value().Get(), &failure_};
            if (auto copied = With(asset, &CopyInput, &visit); !copied) {
                return copied;
            }

            // 키를 센 내용과 지금 내용이 다르면 메모가 낡았다(Forget이 빠진 길 — 15.13절).
            const PrefabArchetypeInput& copied = *input.Value();
            if (!(copied.contentRevision == contentRevision)) {
                return MarkStale(asset);
            }

            // 자식은 복사한 입력에서, 자식 키는 완료 표에서 얻는다.
            Array<Child> children(allocator_);
            if (auto own = AppendChildren(copied.base, copied.objectCount, copied.overrides,
                                          copied.nested.View(), children);
                !own) {
                return Result<void>::Failure(own.Error());
            }

            for (const Child& child : children) {
                auto added = seen.Insert(child.asset.value, true);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                if (added.Value() == InsertOutcome::Inserted && !pending.TryPushBack(child.asset)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            entry.input = Move(input.Value());
            if (!out.entries.TryPushBack(Move(entry))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        out.root = root;
        out.rootKey = Known(root)->key;
        return Result<void>::Success();
    }

private:
    Result<void> Fail(ErrorCode error, AssetDiagnosticCode code, AssetId asset,
                      AssetId related) noexcept {
        failure_.error = error;
        failure_.code = code;
        failure_.asset = asset;
        failure_.related = related;
        return Result<void>::Failure(error);
    }

    // asset을 포함한 메모들을 버리고 다시 걷기를 알린다.
    Result<void> MarkStale(AssetId asset) noexcept {
        cache_.Forget(asset);
        stale_ = true;
        return Fail(ErrorCode::Busy, AssetDiagnosticCode::None, asset, AssetId{});
    }

    Result<void> With(AssetId asset, PrefabResolveSources::Visit visit, void* context) noexcept {
        return sources_.with(asset, visit, context, &failure_, sources_.user);
    }

    const PrefabKeyMemoDependency* Known(AssetId asset) const noexcept {
        const usize* index = doneIndex_.Find(asset.value);
        return index != nullptr ? &done_[*index].self : nullptr;
    }

    // asset을 처음 만나 머리를 복사한다(parent·kind는 진단용 — 뿌리는 kind null).
    Result<usize> Visit(AssetId asset, AssetId parent, const EdgeKind* kind) noexcept {
        Head head(allocator_);
        HeadVisit visit{&allocator_, &head, &failure_, false};
        if (auto visited = With(asset, &CopyHead, &visit); !visited) {
            const ErrorCode error = visited.Error();
            if (visit.entered || kind == nullptr || error == ErrorCode::OutOfMemory) {
                // visit 안 실패(검증 진단)·뿌리 공급 실패는 진단을 그대로 두고 빈 칸만 채운다
                // (검증 함수는 asset을 채우지 않는다 — 그 prefab이다).
                if (failure_.error == ErrorCode::None) {
                    failure_.error = error;
                }

                if (failure_.asset.IsNull()) {
                    failure_.asset = asset;
                }
            } else if (error == ErrorCode::TypeMismatch || error == ErrorCode::CorruptData) {
                // 있으나 prefab이 아니거나 손상이다 — "없음"과 나눈다(공급 진단 코드가 있으면
                // 그것).
                const AssetDiagnosticCode code = failure_.code != AssetDiagnosticCode::None
                                                     ? failure_.code
                                                     : AssetDiagnosticCode::CorruptPackage;
                (void)Fail(error, code, asset, parent);
            } else {
                const AssetDiagnosticCode code = *kind == EdgeKind::Base
                                                     ? AssetDiagnosticCode::PrefabMissingBase
                                                     : AssetDiagnosticCode::PrefabMissingNested;
                (void)Fail(error, code, parent, asset);
            }

            return Result<usize>::Failure(error);
        }

        if (!heads_.TryPushBack(Move(head))) {
            return Result<usize>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<usize>::Success(heads_.Size() - 1);
    }

    // 노드 추정 누계에 더한다(넘는 순간 멈춘다 — P6-D6, 부분 그래프로 나눈 펼침의 합 한도 —
    // Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E2).
    Result<void> CountNodes(uint64 nodes, AssetId parent, AssetId asset) noexcept {
        nodes_ += nodes;
        if (nodes_ > MaxPrefabInstanceNodes) {
            return Fail(ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit, parent,
                        asset);
        }

        return Result<void>::Success();
    }

    Result<void> CheckDepth(uint64 depth, uint64 chain, AssetId parent, AssetId asset) noexcept {
        if (depth > MaxPrefabNestingDepth || chain > MaxPrefabBaseDepth) {
            return Fail(ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                        parent, asset);
        }

        return Result<void>::Success();
    }

    bool OnStack(AssetId asset) const noexcept {
        for (const Frame& frame : stack_) {
            if (frame.asset == asset) {
                return true;
            }
        }

        return false;
    }

    // 의존의 지금 contentRevision이 메모와 같은지다(공급 실패도 거짓 — 처음 만남이 진단한다).
    bool SameRevision(const PrefabKeyMemoDependency& dependency) noexcept {
        ContentHash current{};
        AssetDiagnostic ignored;
        auto read =
            sources_.with(dependency.asset, &ReadRevision, &current, &ignored, sources_.user);
        return read && current == dependency.contentRevision;
    }

    // asset의 키 메모를 이 걷기에 쓸 수 있으면 참이고 dependencies에 의존 사본, self에 자기 항목을
    // 채운다(캐시 메모를 지역으로 복사한 뒤 본다 — 공급 콜백이 캐시를 바꿔도 매달리지 않는다).
    // 메모가 없거나 어긋나면 거짓이다(어긋난 메모는 버린다 — 처음 만남으로 걷는다). 어긋남은 모두
    // 정상 흐름이라 로그가 없다: 의존의 지금 contentRevision이 다름(저장 — 편집기는 저장에 Forget이
    // 없다), 이미 끝난 의존의 키가 다름(메모 없는 잎을 다시 저장하고 먼저 걸었다), 의존이 지금
    // 스택에 있음(넓게 센 의존을 사용자가 위쪽으로 옮겼다 — 정말 순환이면 처음 만남이 판정한다).
    Result<bool> UsableMemo(AssetId asset, Array<PrefabKeyMemoDependency>& dependencies,
                            PrefabKeyMemoDependency& self) noexcept {
        const PrefabKeyMemo* memo = cache_.FindKeyMemo(asset, configuration_);
        if (memo == nullptr) {
            return Result<bool>::Success(false);
        }

        dependencies.Clear();
        if (!dependencies.TryAppend(memo->dependencies.View())) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        bool found = false;
        bool consistent = true;
        for (const PrefabKeyMemoDependency& dependency : dependencies) {
            if (dependency.asset == asset) {
                self = dependency;
                found = true;
            }

            const PrefabKeyMemoDependency* known = Known(dependency.asset);
            consistent = consistent && !OnStack(dependency.asset) &&
                         (known == nullptr || known->key == dependency.key);
        }

        if (!found || !consistent) {
            cache_.Forget(asset);
            return Result<bool>::Success(false);
        }

        if (sources_.memoRevisionsMayChange) {
            for (const PrefabKeyMemoDependency& dependency : dependencies) {
                if (Known(dependency.asset) == nullptr && !SameRevision(dependency)) {
                    // 바뀐 의존을 Forget하면 그 의존을 담은 메모(이 메모 포함)가 모두 사라진다.
                    cache_.Forget(dependency.asset);
                    cache_.Forget(asset);
                    return Result<bool>::Success(false);
                }
            }
        }

        return Result<bool>::Success(true);
    }

    // 자식 하나로 나아간다: 순환 → 완료 표 → 키 메모 → 처음 만남.
    Result<void> Step(AssetId parent, const Child& child, uint32 depth, uint32 chain) noexcept {
        if (OnStack(child.asset)) {
            return Fail(ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, parent,
                        child.asset);
        }

        if (const PrefabKeyMemoDependency* known = Known(child.asset)) {
            if (auto checked = CheckDepth(uint64{depth} + known->height,
                                          uint64{chain} + known->baseLength, parent, child.asset);
                !checked) {
                return checked;
            }

            return CountNodes(known->nodes, parent, child.asset);
        }

        Array<PrefabKeyMemoDependency> dependencies(allocator_);
        PrefabKeyMemoDependency self{};
        auto usable = UsableMemo(child.asset, dependencies, self);
        if (!usable) {
            return Result<void>::Failure(usable.Error());
        }

        if (usable.Value()) {
            if (auto checked = CheckDepth(uint64{depth} + self.height,
                                          uint64{chain} + self.baseLength, parent, child.asset);
                !checked) {
                return checked;
            }

            if (auto counted = CountNodes(self.nodes, parent, child.asset); !counted) {
                return counted;
            }

            return AdoptMemo(Move(dependencies));
        }

        if (auto checked = CheckDepth(depth, chain, parent, child.asset); !checked) {
            return checked;
        }

        auto head = Visit(child.asset, parent, &child.kind);
        if (!head) {
            return Result<void>::Failure(head.Error());
        }

        if (auto counted = CountNodes(heads_[head.Value()].ownNodes, parent, child.asset);
            !counted) {
            return counted;
        }

        if (!stack_.TryPushBack(Frame{child.asset, head.Value(), 0, depth, chain})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // 키 메모의 의존을 모두 완료 표로 옮긴다(각자 판정 자료 그대로 — 같은 걷기에서 다시 만나도
    // 판정한다). 잎은 자기 하나, 기준·중첩 있는 의존은 메모 전체를 의존 목록으로 쓴다.
    Result<void> AdoptMemo(Array<PrefabKeyMemoDependency>&& dependencies) noexcept {
        if (!lists_.TryPushBack(Move(dependencies))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const usize shared = lists_.Size() - 1;
        for (const PrefabKeyMemoDependency& dependency : lists_[shared]) {
            if (Known(dependency.asset) != nullptr) {
                continue;
            }

            const bool leaf = dependency.height == 0 && dependency.baseLength == 0;
            if (auto recorded = Record(Done{dependency, leaf ? SelfOnly : shared}); !recorded) {
                return recorded;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Record(const Done& done) noexcept {
        if (!done_.TryPushBack(done) ||
            !doneIndex_.Insert(done.self.asset.value, done_.Size() - 1)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // 자식이 모두 끝난 prefab의 높이·사슬 길이·노드 추정·키를 센다.
    Result<void> Finish(const Frame& frame) noexcept {
        const Head& head = heads_[frame.head];
        Done done;
        done.self.asset = frame.asset;
        done.self.contentRevision = head.contentRevision;
        uint64 nodes = head.ownNodes;
        Array<PrefabKeyMemoDependency> dependencies(allocator_);
        Array<ContentHash> referenced(allocator_);
        ContentHash baseKey{};
        bool hasBase = false;
        for (const Child& child : head.children) {
            const Done& below = done_[*doneIndex_.Find(child.asset.value)];
            const uint32 height = below.self.height + DepthIncrement(child.kind);
            done.self.height = height > done.self.height ? height : done.self.height;
            nodes += below.self.nodes;
            if (child.kind == EdgeKind::Base) {
                hasBase = true;
                baseKey = below.self.key;
                done.self.baseLength = below.self.baseLength + 1;
            } else if (!referenced.TryPushBack(below.self.key)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            const Result<void> appended =
                below.dependencies == SelfOnly
                    ? dependencies.TryPushBack(below.self)
                    : dependencies.TryAppend(lists_[below.dependencies].View());
            if (!appended) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 누계가 이 prefab의 추정을 담으므로 한도 이하다.
        done.self.nodes = static_cast<uint32>(nodes > NodeEstimateCap ? NodeEstimateCap : nodes);
        PrefabResolveKeyInput input{head.contentRevision, head.objectCount, head.bodyTypes.View(),
                                    head.bodySubobjects.View()};
        input.baseKey = hasBase ? &baseKey : nullptr;
        input.referencedKeys = referenced.View();
        input.addedTypes = head.addedTypes.View();
        auto key = !(head.cookedRevision == ContentHash{})
                       ? Result<ContentHash>::Success(head.cookedRevision)
                       : ComputePrefabResolvedRevision(allocator_, types_, configuration_, input);
        if (!key) {
            if (failure_.error == ErrorCode::None) {
                failure_.error = key.Error();
                failure_.asset = frame.asset;
            }

            return Result<void>::Failure(key.Error());
        }

        done.self.key = key.Value();
        if (head.children.IsEmpty()) {
            return Record(done);
        }

        if (!dependencies.TryPushBack(done.self)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        SortUnique(dependencies);
        Remember(frame.asset, dependencies);
        if (!lists_.TryPushBack(Move(dependencies))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        done.dependencies = lists_.Size() - 1;
        return Record(done);
    }

    // 기준·중첩 있는 prefab의 키 메모를 남긴다(할당 실패는 메모 없이 계속 — 메모는 최적화다).
    void Remember(AssetId asset, const Array<PrefabKeyMemoDependency>& dependencies) noexcept {
        PrefabKeyMemo memo(allocator_);
        memo.configuration = configuration_;
        Result<void> kept = memo.dependencies.TryAppend(dependencies.View())
                                ? cache_.RememberKeyMemo(asset, Move(memo))
                                : Result<void>::Failure(ErrorCode::OutOfMemory);
        if (!kept) {
            Log::Warning(LogPrefabResolve,
                         "Prefab {Prefab} key memo was not kept ({Error}); the next lookup walks "
                         "its nested prefabs again",
                         asset.value, ErrorCodeName(kept.Error()));
        }
    }

    const PrefabResolveSources& sources_;
    PrefabArchetypeCache& cache_;
    Allocator& allocator_;
    TypeRegistry& types_;
    ClassDefaultsConfiguration configuration_;
    AssetDiagnostic& failure_;
    Array<Head> heads_;
    Array<Done> done_;
    HashMap<Guid, usize> doneIndex_;
    Array<Array<PrefabKeyMemoDependency>> lists_;
    Array<Frame> stack_;
    // WalkFromHead 뿌리 머리 번호다.
    usize rootHead_ = 0;
    uint64 nodes_ = 0;
    bool stale_ = false;
    bool remembered_ = false;
};

// 실패를 (root, 코드, related)마다 한 번 Error 로그로 남긴다.
void LogFailure(PrefabArchetypeCache& cache, AssetId root,
                const AssetDiagnostic& failure) noexcept {
    if (!cache.NoteFirstFailure(root, failure.code, failure.related)) {
        return;
    }

    switch (failure.code) {
    case AssetDiagnosticCode::PrefabCycle:
        Log::Error(LogPrefabResolve,
                   "Prefab {Prefab} reaches prefab {Related} again through bases and nested "
                   "prefabs; a prefab cannot contain itself",
                   root.value, failure.related.value);
        return;
    case AssetDiagnosticCode::PrefabDepthExceeded:
        Log::Error(LogPrefabResolve,
                   "Prefab {Prefab} chains or nests prefabs deeper than allowed at prefab "
                   "{Related} (base chain {MaxBase}, nesting {MaxNesting})",
                   root.value, failure.related.value, MaxPrefabBaseDepth, MaxPrefabNestingDepth);
        return;
    case AssetDiagnosticCode::PrefabNodeLimit:
        Log::Error(LogPrefabResolve,
                   "Prefab {Prefab} expands to more than {Max} nodes in total, or one of its "
                   "partial graph units holds more than {Unit} nodes",
                   root.value, MaxPrefabInstanceNodes, MaxPrefabNodes);
        return;
    case AssetDiagnosticCode::PrefabMissingBase:
        Log::Error(LogPrefabResolve,
                   "Prefab {Prefab} base prefab {Related} could not be found ({Error})",
                   failure.asset.value, failure.related.value, ErrorCodeName(failure.error));
        return;
    case AssetDiagnosticCode::PrefabMissingNested:
        Log::Error(LogPrefabResolve,
                   "Prefab {Prefab} nested prefab {Related} could not be found ({Error})",
                   failure.asset.value, failure.related.value, ErrorCodeName(failure.error));
        return;
    default:
        Log::Error(LogPrefabResolve,
                   "Prefab {Prefab} nested prefabs could not be collected at {Asset}: {Error} "
                   "({Code})",
                   root.value, failure.asset.value, ErrorCodeName(failure.error),
                   AssetDiagnosticName(failure.code));
        return;
    }
}

// 게임 형태 공급의 with다.
Result<void> WithResident(AssetId asset, PrefabResolveSources::Visit visit, void* context,
                          AssetDiagnostic* failure, void* user) noexcept {
    auto fail = [&](ErrorCode error) noexcept {
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = error;
            failure->asset = asset;
        }

        return Result<void>::Failure(error);
    };
    PrefabWorld& prefabs = *static_cast<PrefabWorld*>(user);
    AssetManager* assets = prefabs.Assets();
    if (assets == nullptr) {
        return fail(ErrorCode::Unsupported);
    }

    auto lease = assets->AcquireResidentLease(asset);
    if (!lease) {
        if (lease.Error() == ErrorCode::NotReady) {
            Log::Error(LogPrefabResolve,
                       "Prefab {Prefab} is not resident; bases and nested prefabs expand only "
                       "when the outer prefab holds them as hard dependencies "
                       "(PrefabPlacementNotResident)",
                       asset.value);
        }

        return fail(lease.Error());
    }

    Result<void> visited = Result<void>::Failure(ErrorCode::StaleHandle);
    auto opened = assets->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets->Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto prefab = registry.Resolve<PrefabAsset>(access, object);
        auto package = registry.Resolve<Package>(access, lease.Value().Package());
        if (!prefab || !package) {
            visited = fail(!prefab ? prefab.Error() : package.Error());
            return;
        }

        auto prefabValue = prefab.Value().Get();
        auto packageValue = package.Value().Get();
        if (!prefabValue || !packageValue) {
            visited = fail(ErrorCode::StaleHandle);
            return;
        }

        visited = visit(*packageValue.Value(), *prefabValue.Value(), context);
    });
    if (!opened) {
        return fail(opened.Error());
    }

    return visited;
}

// 조회 길 visit의 문맥이다(구성 칸이 없으면 visit 안에서 평범한 조회를 끝낸다).
struct LookupVisit {
    PrefabArchetypeCache* cache = nullptr;
    Allocator* allocator = nullptr;
    TypeRegistry* types = nullptr;
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    AssetId id{};
    AssetDiagnostic* failure = nullptr;
    bool composed = false;
    NamePool* names = nullptr;
    SharedPtr<const PrefabArchetype> archetype;
};

Result<void> VisitLookup(const Package& package, const PrefabAsset& asset, void* context) noexcept {
    LookupVisit& visit = *static_cast<LookupVisit*>(context);
    // 구성 칸이 있으면 borrow 밖에서 걷고 펼친다(공급 재진입 — 15.17절).
    if (HasPrefabComposition(asset)) {
        visit.composed = true;
        return Result<void>::Success();
    }

    auto archetype =
        GetPrefabArchetype(*visit.cache, *visit.allocator, *visit.types, visit.configuration,
                           package, asset, visit.id, visit.failure, visit.names);
    if (!archetype) {
        return Result<void>::Failure(archetype.Error());
    }

    visit.archetype = Move(archetype.Value());
    return Result<void>::Success();
}

} // namespace prefab_resolve

Result<void> CollectPrefabResolveInput(const PrefabResolveSources& sources,
                                       PrefabArchetypeCache& cache, Allocator& allocator,
                                       TypeRegistry& types,
                                       ClassDefaultsConfiguration configuration, AssetId root,
                                       PrefabResolveInput& out, AssetDiagnostic* failure) noexcept {
    out.entries.Clear();
    out.root = AssetId{};
    out.rootKey = ContentHash{};
    out.names = sources.names;
    AssetDiagnostic local;
    if (sources.with == nullptr || root.IsNull()) {
        local.error = ErrorCode::InvalidArgument;
        local.asset = root;
        if (failure != nullptr) {
            *failure = local;
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> result = Result<void>::Failure(ErrorCode::InvalidArgument);
    bool remembered = false;
    for (uint32 attempt = 0; attempt < prefab_resolve::MaxResolveAttempts; ++attempt) {
        local = AssetDiagnostic{};
        out.entries.Clear();
        prefab_resolve::Walk walk(sources, cache, allocator, types, configuration, local);
        result = walk.WalkHeads(root);
        if (result) {
            result = walk.CollectInputs(root, out);
        }

        remembered = !result && walk.Remembered();
        if (result || !walk.Stale()) {
            break;
        }
    }

    if (!result) {
        if (local.error == ErrorCode::None) {
            local.error = result.Error();
        }

        if (local.asset.IsNull()) {
            local.asset = root;
        }

        out.entries.Clear();
        if (local.error == ErrorCode::Busy) {
            Log::Error(prefab_resolve::LogPrefabResolve,
                       "Prefab {Prefab} kept changing while its nested prefabs were collected "
                       "(at prefab {Asset}); resolve it again",
                       root.value, local.asset.value);
        } else if (local.error != ErrorCode::OutOfMemory && !remembered) {
            // 기억한 실패는 첫 해석이 이미 로그를 남겼다(평범한 길 GetPrefabArchetype과 같다).
            prefab_resolve::LogFailure(cache, root, local);
        }
    } else {
        cache.ForgetFailureLog(root);
    }

    if (failure != nullptr) {
        *failure = result ? AssetDiagnostic{} : local;
    }

    return result;
}

Result<void> CheckPrefabResolveChain(const PrefabResolveSources& sources, Allocator& allocator,
                                     TypeRegistry& types, ClassDefaultsConfiguration configuration,
                                     const PrefabChainRoot& root, AssetDiagnostic* failure,
                                     PrefabChainKeys* keys) noexcept {
    AssetDiagnostic local;
    if (keys != nullptr) {
        keys->root = ContentHash{};
        keys->children.Clear();
    }

    auto finish = [&](Result<void> result) noexcept {
        if (failure != nullptr) {
            *failure = result ? AssetDiagnostic{} : local;
        }

        if (!result && keys != nullptr) {
            keys->root = ContentHash{};
            keys->children.Clear();
        }

        return result;
    };
    if (sources.with == nullptr || root.asset.IsNull()) {
        local.error = ErrorCode::InvalidArgument;
        local.asset = root.asset;
        return finish(Result<void>::Failure(ErrorCode::InvalidArgument));
    }

    // 걷기 상태용 지역 캐시다(키 메모가 여기에만 남는다 — 호출자 캐시는 그대로).
    PrefabArchetypeCache scratch(allocator);
    prefab_resolve::Head head(allocator);
    PrefabOverrideSet empty(allocator);
    head.contentRevision = root.contentRevision;
    head.objectCount = root.objectCount;
    if (!head.bodyTypes.TryAppend(root.bodyTypes) ||
        !head.bodySubobjects.TryAppend(root.bodySubobjects)) {
        local.error = ErrorCode::OutOfMemory;
        return finish(Result<void>::Failure(ErrorCode::OutOfMemory));
    }

    if (auto added = AppendPrefabAddedTypes(root.overrides != nullptr ? *root.overrides : empty,
                                            root.nested, head.addedTypes);
        !added) {
        local.error = added.Error();
        return finish(Result<void>::Failure(added.Error()));
    }

    auto own = prefab_resolve::AppendChildren(root.base, root.objectCount,
                                              root.overrides != nullptr ? *root.overrides : empty,
                                              root.nested, head.children);
    if (!own) {
        local.error = own.Error();
        return finish(Result<void>::Failure(own.Error()));
    }

    head.ownNodes = own.Value();
    prefab_resolve::Walk walk(sources, scratch, allocator, types, configuration, local);
    Result<void> result = walk.WalkFromHead(root.asset, Move(head));
    if (result && keys != nullptr) {
        result = walk.RootKeys(root.asset, *keys);
        if (!result) {
            local.error = result.Error();
        }
    }

    if (!result) {
        if (local.error == ErrorCode::None) {
            local.error = result.Error();
        }

        if (local.asset.IsNull()) {
            local.asset = root.asset;
        }

        if (local.error != ErrorCode::OutOfMemory) {
            prefab_resolve::LogFailure(scratch, root.asset, local);
        }
    }

    return finish(Move(result));
}

Result<ContentHash> ComputePrefabCookedRevision(const PrefabResolveSources& sources,
                                                Allocator& allocator, TypeRegistry& types,
                                                AssetId id, AssetDiagnostic* failure,
                                                uint32 flattenVersion) noexcept {
    AssetDiagnostic local;
    if (sources.with == nullptr || id.IsNull()) {
        local.error = ErrorCode::InvalidArgument;
        local.asset = id;
        if (failure != nullptr) {
            *failure = local;
        }

        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    // 걷기마다 새 캐시다(키 메모만 쓴다 — 원형을 만들지 않는다).
    PrefabArchetypeCache cache(allocator);
    Result<void> result = Result<void>::Failure(ErrorCode::InvalidArgument);
    ContentHash walked{};
    for (uint32 attempt = 0; attempt < prefab_resolve::MaxResolveAttempts; ++attempt) {
        local = AssetDiagnostic{};
        prefab_resolve::Walk walk(sources, cache, allocator, types,
                                  ClassDefaultsConfiguration::Cooked, local);
        result = walk.WalkHeads(id);
        if (result) {
            walked = walk.RootKey(id);
            break;
        }

        if (!walk.Stale()) {
            break;
        }
    }

    if (!result) {
        if (local.error == ErrorCode::None) {
            local.error = result.Error();
        }

        if (local.asset.IsNull()) {
            local.asset = id;
        }

        if (local.error != ErrorCode::OutOfMemory) {
            prefab_resolve::LogFailure(cache, id, local);
        }

        if (failure != nullptr) {
            *failure = local;
        }

        return Result<ContentHash>::Failure(result.Error());
    }

    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    return Result<ContentHash>::Success(MakePrefabCookedRevision(walked, flattenVersion));
}

Result<SharedPtr<const PrefabArchetype>>
GetPrefabArchetypeById(PrefabArchetypeCache& cache, const PrefabResolveSources& sources,
                       Allocator& allocator, TypeRegistry& types,
                       ClassDefaultsConfiguration configuration, AssetId id,
                       AssetDiagnostic* failure) noexcept {
    using Out = SharedPtr<const PrefabArchetype>;
    AssetDiagnostic local;
    auto finish = [&](Result<Out> result) noexcept {
        if (!result) {
            if (local.error == ErrorCode::None) {
                local.error = result.Error();
            }

            if (local.asset.IsNull()) {
                local.asset = id;
            }
        }

        if (failure != nullptr) {
            *failure = result ? AssetDiagnostic{} : local;
        }

        return result;
    };
    if (sources.with == nullptr || id.IsNull()) {
        return finish(Result<Out>::Failure(ErrorCode::InvalidArgument));
    }

    prefab_resolve::LookupVisit visit;
    visit.cache = &cache;
    visit.allocator = &allocator;
    visit.types = &types;
    visit.configuration = configuration;
    visit.id = id;
    visit.failure = &local;
    visit.names = sources.names;
    if (auto visited = sources.with(id, &prefab_resolve::VisitLookup, &visit, &local, sources.user);
        !visited) {
        return finish(Result<Out>::Failure(visited.Error()));
    }

    if (!visit.composed) {
        return finish(Result<Out>::Success(Move(visit.archetype)));
    }

    PrefabResolveInput input(allocator);
    if (auto collected = CollectPrefabResolveInput(sources, cache, allocator, types, configuration,
                                                   id, input, &local);
        !collected) {
        return finish(Result<Out>::Failure(collected.Error()));
    }

    // 뿌리 키 적중이면 걷기가 그 원형 하나만 담는다.
    if (input.entries[0].archetype) {
        return finish(Result<Out>::Success(Move(input.entries[0].archetype)));
    }

    const ContentHash rootKey = input.rootKey;
    PrefabResolveOutput resolved(allocator);
    if (auto made = ResolvePrefabResolveInput(allocator, types, configuration, Move(input),
                                              resolved, &local);
        !made) {
        // 안쪽 항목의 실패도 뿌리 키로 기억한다 — 뿌리 키가 안쪽 키를 담는다(15.26절).
        if (auto kept = cache.RememberFailure(id, rootKey, made.Error(), local.code); !kept) {
            Log::Warning(prefab_resolve::LogPrefabResolve,
                         "Prefab {Prefab} resolve failure was not remembered ({Error}); the next "
                         "lookup resolves it again",
                         id.value, ErrorCodeName(kept.Error()));
        }

        return finish(Result<Out>::Failure(made.Error()));
    }

    // 안쪽 원형을 먼저 넣는다(뿌리는 resolved의 끝 — 안쪽도 따로 spawn한다).
    for (usize index = 0; index + 1 < resolved.resolved.Size(); ++index) {
        const SharedPtr<const PrefabArchetype>& inner = resolved.resolved[index];
        if (auto inserted = cache.Insert(inner); !inserted) {
            Log::Warning(prefab_resolve::LogPrefabResolve,
                         "Prefab {Prefab} nested archetype {Nested} was not cached ({Error}); the "
                         "next lookup resolves it again",
                         id.value, inner->Asset().value, ErrorCodeName(inserted.Error()));
        }
    }

    if (auto inserted = cache.Insert(resolved.root); !inserted) {
        local = AssetDiagnostic{};
        return finish(Result<Out>::Failure(inserted.Error()));
    }

    return finish(Result<Out>::Success(Move(resolved.root)));
}

PrefabResolveSources MakeResidentPrefabResolveSources(PrefabWorld& prefabs) noexcept {
    PrefabResolveSources sources;
    sources.with = &prefab_resolve::WithResident;
    sources.user = &prefabs;
    // 게임 내용은 패키지 Discard로만 바뀌고 그것이 캐시 Forget을 부른다.
    sources.memoRevisionsMayChange = false;
    // 편집기 형태(AssetManager 없음)는 with가 Unsupported라 pool도 없다.
    sources.names = prefabs.Assets() != nullptr ? prefabs.Assets()->Registry().Names() : nullptr;
    return sources;
}

} // namespace rocks
