#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookHardEdges.h>
#include <AssetCooker/CookTargets.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageClassDefaults.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Graph/StrongComponents.h>

namespace rocks {

namespace {

using NodeMap = HashMap<AssetId, uint32, SeededHash<AssetId>>;

// 타입 표 지문에 덧붙이는 Packed 필드 하나다(HashTypeTable).
struct PackedField {
    TypeId type{};
    Guid field{};
};

// SCC 묶음 판정에 쓰는 "아직 어느 묶음도 아님" 마커다.
constexpr uint32 NoComponent = NumericLimits<uint32>::Max();

// 계산 상태다. 진단 push의 할당 실패는 error_에 두고 계속한다(CookTargets와 같은 방식).
class KeyWalk {
public:
    KeyWalk(Allocator& allocator, const CookKeyRequest& request, CookKeySet& out) noexcept
        : allocator_(allocator), request_(request), out_(out), nodes_(allocator), map_(allocator),
          failed_(allocator), contentHashes_(allocator), localKeys_(allocator),
          buildKeys_(allocator), cookFailed_(allocator), cookLocal_(allocator),
          cookKeys_(allocator), component_(allocator), ownDefaults_(allocator) {
    }

    Result<void> Run() noexcept {
        auto typeTable = request_.typeTable != nullptr
                             ? Result<ContentHash>::Success(*request_.typeTable)
                             : HashTypeTable(allocator_, *request_.types);
        if (!typeTable) {
            return Result<void>::Failure(typeTable.Error());
        }

        defaults_ = request_.classDefaults;
        if (defaults_ == nullptr) {
            if (auto built = BuildCookClassDefaults(allocator_, *request_.types, ownDefaults_);
                !built) {
                return built;
            }

            defaults_ = &ownDefaults_;
        }

        out_.typeTable = typeTable.Value();
        if (auto collected = CollectDomain(); !collected) {
            return collected;
        }

        if (auto local = ComputeLocalBuildKeys(); !local) {
            return local;
        }

        if (auto build = ComputeBuildKeys(); !build) {
            return build;
        }

        if (auto cook = ComputeCookKeys(); !cook) {
            return cook;
        }

        if (error_ != ErrorCode::None) {
            return Result<void>::Failure(error_);
        }

        const usize count = request_.targets->targets.Size();
        if (auto reserved = out_.keys.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            CookKey key;
            key.asset = nodes_[index]->id;
            key.contentHash = contentHashes_[index];
            key.buildKey = buildKeys_[index];
            key.cookKey = cookKeys_[index];
            key.hasKey = cookFailed_[index] == 0;
            (void)out_.keys.TryPushBack(key);
        }

        algo::Sort(out_.diagnostics.View(), CookDiagnosticBefore);
        return Result<void>::Success();
    }

private:
    // 여기 오는 실패는 모두 할당 실패다(어느 것을 두어도 같다).
    void Keep(const Result<void>& step) noexcept {
        if (!step) {
            error_ = step.Error();
        }
    }

    void Diagnose(AssetDiagnosticCode code, AssetId asset, AssetId related,
                  ErrorCode error) noexcept {
        Keep(out_.diagnostics.TryPushBack(CookDiagnostic{code, false, asset, related, 0, error}));
    }

    // 영역 테이블은 색인 항목 수(가상 항목 포함)만큼 미리 잡았다(영역 ⊆ 색인의 고유 항목) — 넣기는
    // 할당하지 않는다.
    void AddNode(const AssetIndexEntry& entry) noexcept {
        auto inserted = map_.Insert(entry.id, static_cast<uint32>(nodes_.Size()));
        if (inserted.Value() == InsertOutcome::Inserted) {
            (void)nodes_.TryPushBack(&entry);
            (void)failed_.TryPushBack(0);
        }
    }

    // Build 영역 = 대상(먼저 — 노드 번호 = 대상 번호) ∪ Build 간선으로 닿는 에셋.
    Result<void> CollectDomain() noexcept {
        const usize capacity = request_.index->Count() + request_.index->DerivedCount();
        if (auto reserved = nodes_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = failed_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = map_.Reserve(capacity); !reserved) {
            return reserved;
        }

        for (const CookTarget& target : request_.targets->targets) {
            auto found = request_.index->FindById(target.id);
            if (!found) {
                // 대상은 색인의 고유 항목이다(ComputeCookTargets) — 다른 색인의 결과를 넘겼다.
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            AddNode(*found.Value());
        }

        for (usize at = 0; at < nodes_.Size(); ++at) {
            for (const PackageDependencyEntry& dependency : nodes_[at]->dependencies) {
                if (dependency.kind != PackageDependencyKind::Build) {
                    continue;
                }

                auto found = request_.index->FindById(dependency.asset);
                if (!found) {
                    // FindById의 오류는 NotFound·AlreadyExists뿐이다.
                    Diagnose(found.Error() == ErrorCode::NotFound
                                 ? AssetDiagnosticCode::MissingDependency
                                 : AssetDiagnosticCode::DuplicateAssetId,
                             nodes_[at]->id, dependency.asset, ErrorCode::None);
                    failed_[at] = 1;
                } else {
                    AddNode(*found.Value());
                }
            }
        }

        return Result<void>::Success();
    }

    // 노드마다 콘텐츠 해시·처리기·지역 build key다.
    Result<void> ComputeLocalBuildKeys() noexcept {
        const usize count = nodes_.Size();
        if (auto sized = contentHashes_.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = localKeys_.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = buildKeys_.TryResize(count); !sized) {
            return sized;
        }

        for (usize at = 0; at < count; ++at) {
            const AssetIndexEntry& entry = *nodes_[at];
            auto hash = request_.index->ContentDigest(*request_.files, entry.id);
            if (!hash) {
                if (hash.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(hash.Error());
                }

                Diagnose(hash.Error() == ErrorCode::NotFound ? AssetDiagnosticCode::MissingFile
                                                             : AssetDiagnosticCode::None,
                         entry.id, {}, hash.Error());
                failed_[at] = 1;
                continue;
            }

            contentHashes_[at] = hash.Value();
            auto processor = request_.processors->Find(entry.type);
            if (!processor) {
                const ErrorCode error = processor.Error();
                if (error != ErrorCode::NotFound && error != ErrorCode::TypeMismatch) {
                    return Result<void>::Failure(error);
                }

                // 7.1절 8: 미등록 타입은 UnsupportedVersion, 종류가 다르면 TypeMismatch다.
                Diagnose(error == ErrorCode::NotFound ? AssetDiagnosticCode::UnsupportedVersion
                                                      : AssetDiagnosticCode::TypeMismatch,
                         entry.id, {}, error);
                failed_[at] = 1;
                continue;
            }

            NuggetKeyWriter writer;
            WriteNuggetKeyHeader(writer, processor.Value()->Identity(), request_.projectGeneration);
            processor.Value()->WriteSettingsKey(writer, entry);
            writer.WriteDigest(hash.Value());
            auto local = writer.Finish();
            if (!local) {
                return Result<void>::Failure(local.Error());
            }

            localKeys_[at] = local.Value();
        }

        return Result<void>::Success();
    }

    // kind 간선(대상이 노드 limit 미만인 것만)으로 CSR을 만든다. Hard는 선언한 파생 에셋과
    // 처리기가 더한 의존을 포함한다.
    Result<void> BuildGraph(PackageDependencyKind kind, usize limit, Array<uint32>& first,
                            Array<uint32>& targets) const noexcept {
        if (auto sized = first.TryResize(limit + 1); !sized) {
            return sized;
        }

        const CookDerivedEdges declared(*request_.index, request_.processors, request_.profile);
        for (usize at = 0; at < limit; ++at) {
            first[at] = static_cast<uint32>(targets.Size());
            auto add = [&](AssetId dependency) noexcept -> Result<void> {
                const uint32* node = map_.Find(dependency);
                return node == nullptr || *node >= limit ? Result<void>::Success()
                                                         : targets.TryPushBack(*node);
            };
            if (kind == PackageDependencyKind::Hard) {
                if (auto added = ForEachHardCookEdge(declared, *nodes_[at], add); !added) {
                    return added;
                }

                // 처리기가 더한 Hard 간선이다(노드 번호 = 대상 번호인 앞쪽 노드만 있다).
                if (at < request_.targets->targets.Size()) {
                    for (const AssetId asset : request_.targets->targets[at].added) {
                        if (auto added = add(asset); !added) {
                            return added;
                        }
                    }
                }

                continue;
            }

            for (const PackageDependencyEntry& dependency : nodes_[at]->dependencies) {
                if (dependency.kind != kind) {
                    continue;
                }

                if (auto added = add(dependency.asset); !added) {
                    return added;
                }
            }
        }

        first[limit] = static_cast<uint32>(targets.Size());
        return Result<void>::Success();
    }

    // 묶음 하나의 키를 구한다. 구성원·밖 의존 중 하나라도 실패면 모두 실패(진단 없음 — 원인에
    // 이미 있다). local·keys·failed는 노드 번호로 읽고 쓴다.
    Result<void> ComponentKeys(Span<const uint32> members, Span<const uint32> first,
                               Span<const uint32> targets, StringView role,
                               const Array<ContentHash>& local, Array<ContentHash>& keys,
                               Array<uint8>& failed, uint32 stamp) noexcept {
        bool broken = false;
        for (uint32 member : members) {
            component_[member] = stamp;
            broken = broken || failed[member] != 0;
        }

        Array<NuggetSccMember> sccMembers(allocator_);
        Array<NuggetSccDependency> external(allocator_);
        for (uint32 member : members) {
            for (uint32 edge = first[member]; edge < first[member + 1]; ++edge) {
                const uint32 dependency = targets[edge];
                if (component_[dependency] == stamp) {
                    continue;
                }

                broken = broken || failed[dependency] != 0;
                if (auto pushed = external.TryPushBack(NuggetSccDependency{
                        nodes_[member]->id, role, nodes_[dependency]->id, keys[dependency]});
                    !pushed) {
                    return pushed;
                }
            }

            if (auto pushed =
                    sccMembers.TryPushBack(NuggetSccMember{nodes_[member]->id, local[member]});
                !pushed) {
                return pushed;
            }
        }

        if (broken) {
            for (uint32 member : members) {
                failed[member] = 1;
            }

            return Result<void>::Success();
        }

        auto sccKey = NuggetSccKey(allocator_, sccMembers.View(), external.View());
        if (!sccKey) {
            return Result<void>::Failure(sccKey.Error());
        }

        for (uint32 member : members) {
            keys[member] = NuggetMemberKey(sccKey.Value(), nodes_[member]->id);
        }

        return Result<void>::Success();
    }

    Result<void> ComputeBuildKeys() noexcept {
        const usize count = nodes_.Size();
        Array<uint32> first(allocator_);
        Array<uint32> targets(allocator_);
        if (auto built = BuildGraph(PackageDependencyKind::Build, count, first, targets); !built) {
            return built;
        }

        // 묶음 마커는 노드마다 하나이고 번호는 Build·Hard 두 단계에서 이어 쓴다(다시 비우지
        // 않는다).
        if (auto sized = component_.TryResize(count); !sized) {
            return sized;
        }

        for (uint32& stamp : component_) {
            stamp = NoComponent;
        }

        return algo::ForEachStrongComponent(
            allocator_, static_cast<uint32>(count), first.View(), targets.View(),
            [&](Span<const uint32> members, bool) noexcept {
                return ComponentKeys(members, first.View(), targets.View(), CookBuildRole,
                                     localKeys_, buildKeys_, failed_, stamp_++);
            });
    }

    // 대상 하나의 cookKey 지역 입력이다. 문자열은 모두 유효한 UTF-8이고(경로 키는 LogicalPath,
    // bundle 이름은 PackageTags reader가 검증) 해시 기록기는 할당하지 않으므로 실패하지 않는다.
    Result<ContentHash> CookLocalKey(usize at) noexcept {
        const CookTarget& target = request_.targets->targets[at];
        const AssetIndexEntry& entry = *nodes_[at];
        NuggetKeyWriter writer;
        WriteNuggetKeyHeader(writer, NuggetProcessorId{CookerProcessorGuid, CookerKeyVersion},
                             request_.projectGeneration);
        writer.WriteU32(request_.cookerVersion);
        writer.WriteDigest(contentHashes_[at]);
        writer.WriteString(entry.key.View());
        writer.WriteBool(target.primary);
        writer.WriteList(target.bundles.Size());
        for (const CookTargetBundle& bundle : target.bundles) {
            writer.WriteString(bundle.name.View());
            writer.WriteList(bundle.members.Size());
            for (AssetId member : bundle.members) {
                writer.WriteGuid(member.value);
            }
        }

        // 이 대상의 제외된 Soft 의존이다.
        Array<AssetId> excluded(allocator_);
        if (auto collected = CollectExcluded(entry, excluded); !collected) {
            return Result<ContentHash>::Failure(collected.Error());
        }

        writer.WriteList(excluded.Size());
        for (const AssetId& asset : excluded) {
            writer.WriteGuid(asset.value);
        }

        writer.WriteDigest(buildKeys_[at]);
        writer.WriteU32(PackageFormatVersion);
        writer.WriteU32(PackageSectionSchemaVersion);
        writer.WriteDigest(out_.typeTable);
        writer.WriteDigest(request_.profileSettings);
        // export 클래스 기본값(A5c): 타입마다 TypeId·유무 상태(0 = 레코드 있음, 1 = 레코드 없는
        // 타입)·cooked 지문(있을 때만). 테이블에 없거나 실패한 타입은 CheckClassDefaults가 먼저
        // 걸렀다.
        writer.WriteList(entry.exportTypes.Size());
        for (TypeId type : entry.exportTypes) {
            const CookClassDefaults* row = defaults_->Find(type);
            ROCKS_ASSERT(row != nullptr);
            writer.WriteGuid(type);
            const bool present = row->availability == ClassDefaultsAvailability::Present;
            writer.WriteU32(present ? 0 : 1);
            if (present) {
                writer.WriteDigest(row->cooked);
            }
        }

        auto key = writer.Finish();
        ROCKS_ASSERT(key);
        return key;
    }

    // entry와, entry에서 거쳐 가는(CookDependencyRule::Through) 에셋의 제외된 Soft 의존을 out에
    // 더한다. 거쳐 간 에셋의 내용은 entry의 처리기가 읽으므로 그 에셋이 가리키는 것을 뺐는지도
    // entry의 입력이다(예: 레벨이 읽는 HLOD 자료의 HLOD 레벨). 에셋마다 저장 순서(AssetId 순)이고,
    // 거쳐 가는 에셋은 만난 순서다.
    Result<void> CollectExcluded(const AssetIndexEntry& entry, Array<AssetId>& out) noexcept {
        const Array<AssetId>& excluded = request_.targets->excluded;
        if (excluded.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<const AssetIndexEntry*> passed(allocator_);
        HashSet<AssetId, SeededHash<AssetId>> seen(allocator_);
        if (auto pushed = passed.TryPushBack(&entry); !pushed) {
            return pushed;
        }

        if (auto added = seen.Add(entry.id); !added) {
            return Result<void>::Failure(added.Error());
        }

        for (usize index = 0; index < passed.Size(); ++index) {
            const AssetIndexEntry& from = *passed[index];
            auto classifier = FindCookDependencyClassifier(request_.processors, from);
            if (!classifier) {
                return Result<void>::Failure(classifier.Error());
            }

            for (const PackageDependencyEntry& dependency : from.dependencies) {
                if (dependency.kind == PackageDependencyKind::Soft &&
                    IsExcluded(excluded, dependency.asset)) {
                    if (auto pushed = out.TryPushBack(dependency.asset); !pushed) {
                        return pushed;
                    }

                    continue;
                }

                if (CookDependencyFollowed(classifier.Value(), request_.profile, from, dependency,
                                           false, request_.index) != CookDependencyReach::Through) {
                    continue;
                }

                auto target = request_.index->FindById(dependency.asset);
                if (!target) {
                    // 없거나 둘인 의존은 대상 계산과 처리기가 진단한다.
                    continue;
                }

                auto added = seen.Add(dependency.asset);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                if (added.Value() == InsertOutcome::AlreadyPresent) {
                    continue;
                }

                if (auto pushed = passed.TryPushBack(target.Value()); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 대상의 export 클래스가 모두 기본값 테이블에 있고 실패가 아닌지 본다(아니면 진단 — 미등록
    // UnsupportedVersion·레코드 실패 InvalidClassDefaults, 그 대상은 cookKey가 없다).
    bool CheckClassDefaults(const AssetIndexEntry& entry) noexcept {
        bool usable = true;
        for (TypeId type : entry.exportTypes) {
            const CookClassDefaults* row = defaults_->Find(type);
            if (row == nullptr) {
                Diagnose(AssetDiagnosticCode::UnsupportedVersion, entry.id, AssetId{type},
                         ErrorCode::NotFound);
                usable = false;
            } else if (row->availability == ClassDefaultsAvailability::Failed) {
                Diagnose(AssetDiagnosticCode::InvalidClassDefaults, entry.id, AssetId{type},
                         row->diagnostic.error);
                usable = false;
            }
        }

        return usable;
    }

    static bool IsExcluded(const Array<AssetId>& excluded, AssetId id) noexcept {
        return algo::BinarySearch(excluded.View(), id, [](AssetId left, AssetId right) noexcept {
                   return GuidLess(left.value, right.value);
               }) != algo::NotFound;
    }

    Result<void> ComputeCookKeys() noexcept {
        const usize count = request_.targets->targets.Size();
        if (auto sized = cookFailed_.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = cookLocal_.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = cookKeys_.TryResize(count); !sized) {
            return sized;
        }

        for (usize at = 0; at < count; ++at) {
            cookFailed_[at] = failed_[at];
            if (cookFailed_[at] == 0 && !CheckClassDefaults(*nodes_[at])) {
                cookFailed_[at] = 1;
            }

            if (cookFailed_[at] != 0) {
                continue;
            }

            auto local = CookLocalKey(at);
            if (!local) {
                return Result<void>::Failure(local.Error());
            }

            cookLocal_[at] = local.Value();
        }

        Array<uint32> first(allocator_);
        Array<uint32> targets(allocator_);
        if (auto built = BuildGraph(PackageDependencyKind::Hard, count, first, targets); !built) {
            return built;
        }

        if (auto components = algo::ForEachStrongComponent(
                allocator_, static_cast<uint32>(count), first.View(), targets.View(),
                [&](Span<const uint32> members, bool) noexcept {
                    return ComponentKeys(members, first.View(), targets.View(), CookHardRole,
                                         cookLocal_, cookKeys_, cookFailed_, stamp_++);
                });
            !components) {
            return components;
        }

        return MixDerivedKeys(count);
    }

    // 게임이 모르는 export 타입을 쓰고 있으면 참이다(BuildTargets 3.15절 BD66). 플러그인이 켜져
    // 있을 때 게시한 결과를 끈 뒤에 검사 없이 다시 쓰지 않게 한다. 없으면 쓰지 않으므로 키가
    // 그대로다. 본문 타입은 본문 처리기가 자기 유도 키에 넣는다.
    bool WriteUnavailableTypes(NuggetKeyWriter& writer,
                               const AssetIndexEntry& entry) const noexcept {
        const Span<const CookUnavailableType> types = request_.processors->UnavailableTypes();
        uint64 count = 0;
        for (const TypeId& type : entry.exportTypes) {
            count += FindCookUnavailableType(types, type) != nullptr ? 1 : 0;
        }

        if (count == 0) {
            return false;
        }

        writer.WriteList(count);
        for (const TypeId& type : entry.exportTypes) {
            if (FindCookUnavailableType(types, type) != nullptr) {
                writer.WriteGuid(type);
            }
        }

        return true;
    }

    // 처리기가 색인에서 유도한 입력(WriteDerivedKey — MaterialSystem 16절 MAS5)을 대상 자신의
    // cookKey에만 섞는다(Hard 전파 뒤 — 참조자는 바뀌지 않는다).
    Result<void> MixDerivedKeys(usize count) noexcept {
        for (usize at = 0; at < count; ++at) {
            if (cookFailed_[at] != 0) {
                continue;
            }

            const AssetIndexEntry& entry = *nodes_[at];
            auto processor = request_.processors->Find(entry.type);
            if (!processor) {
                continue;
            }

            NuggetKeyWriter derived;
            auto wrote = processor.Value()->WriteDerivedKey(derived, entry, *request_.index);
            if (!wrote) {
                return Result<void>::Failure(wrote.Error());
            }

            // 고른 Sparks 클래스의 코드다(처리기와 관계없이 — ScriptRuntime 54.8절).
            auto scripted = request_.processors->WriteScriptClassKey(derived, entry);
            if (!scripted) {
                return Result<void>::Failure(scripted.Error());
            }

            const bool limited = WriteUnavailableTypes(derived, entry);
            if (!wrote.Value() && !scripted.Value() && !limited) {
                continue;
            }

            auto derivedKey = derived.Finish();
            if (!derivedKey) {
                return Result<void>::Failure(derivedKey.Error());
            }

            NuggetKeyWriter mixed;
            mixed.WriteDigest(cookKeys_[at]);
            mixed.WriteDigest(derivedKey.Value());
            auto key = mixed.Finish();
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            cookKeys_[at] = key.Value();
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    const CookKeyRequest& request_;
    CookKeySet& out_;
    Array<const AssetIndexEntry*> nodes_;
    NodeMap map_;
    // 노드마다(앞 대상 수만큼은 대상과 같은 번호) Build 키 실패·콘텐츠 해시·지역·build key다.
    Array<uint8> failed_;
    Array<ContentHash> contentHashes_;
    Array<ContentHash> localKeys_;
    Array<ContentHash> buildKeys_;
    // 대상마다 cookKey 실패·지역·cookKey다.
    Array<uint8> cookFailed_;
    Array<ContentHash> cookLocal_;
    Array<ContentHash> cookKeys_;
    // SCC 구성원 마커(묶음 번호)와 다음 번호다.
    Array<uint32> component_;
    uint32 stamp_ = 0;
    ErrorCode error_ = ErrorCode::None;
    // 클래스 기본값 테이블이다(요청의 것, 없으면 ownDefaults_).
    const CookClassDefaultsTable* defaults_ = nullptr;
    CookClassDefaultsTable ownDefaults_;
};

struct CookDefaultsVisit {
    Allocator& allocator;
    TypeRegistry& types;
    CookClassDefaultsTable& table;
};

// 타입과 상관없이 표 만들기를 멈출 오류인지다. 나머지는 그 타입만의 실패다(예: subobject 기본값
// hook이 돌려준 NotFound).
bool StopsCookClassDefaults(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::ShuttingDown ||
           error == ErrorCode::WrongThread || error == ErrorCode::WrongContext;
}

// ForEachClassDefaults 방문자다: 패키지 writer·reader와 같은 함수로 행을 만든다(선언 subobject의
// 기본값도 든다 — AssetSystem 5.8절). 한 타입의 실패는 Failed 행이 된다. 그 타입을 쓰는 에셋만
// 진단이 나고 나머지는 쿠킹된다.
Result<void> AddCookClassDefaults(void* user, TypeId type, const ClassDefaults* defaults,
                                  const ClassDefaultsDiagnostic& diagnostic) noexcept {
    auto& visit = *static_cast<CookDefaultsVisit*>(user);
    if (defaults == nullptr && StopsCookClassDefaults(diagnostic.error)) {
        return Result<void>::Failure(diagnostic.error);
    }

    auto lease = visit.types.Acquire(type);
    if (!lease) {
        // 방문하는 사이에 해제된 타입은 건너뛴다(ForEachClassDefaults와 같다).
        return lease.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(lease.Error());
    }

    auto state = ResolvePackageClassDefaults(visit.types, lease.Value(),
                                             ClassDefaultsConfiguration::Cooked, visit.allocator);
    CookClassDefaults row;
    row.type = type;
    if (!state) {
        if (StopsCookClassDefaults(state.Error())) {
            return Result<void>::Failure(state.Error());
        }

        row.diagnostic.reason = ClassDefaultsReason::EncodeFailed;
        row.diagnostic.error = state.Error();
        row.diagnostic.type = type;
        return visit.table.rows.TryPushBack(row);
    }

    row.availability = state.Value().availability;
    row.cooked = state.Value().fingerprint;
    row.diagnostic = state.Value().diagnostic;
    return visit.table.rows.TryPushBack(row);
}

} // namespace

const CookClassDefaults* CookClassDefaultsTable::Find(TypeId type) const noexcept {
    const usize at =
        algo::LowerBound(rows.View(), type, [](const CookClassDefaults& row, TypeId key) noexcept {
            return GuidLess(row.type, key);
        });
    return at < rows.Size() && rows[at].type == type ? &rows[at] : nullptr;
}

Result<void> BuildCookClassDefaults(Allocator& allocator, TypeRegistry& types,
                                    CookClassDefaultsTable& out) noexcept {
    out.rows.Clear();
    CookDefaultsVisit visit{allocator, types, out};
    if (auto visited = ForEachClassDefaults(types, allocator, &AddCookClassDefaults, &visit);
        !visited) {
        out.rows.Clear();
        return visited;
    }

    // 테이블 찾기는 GuidLess 이진 탐색이다(ForEachClassDefaults 순서에 기대지 않는다).
    algo::Sort(out.rows.View(),
               [](const CookClassDefaults& left, const CookClassDefaults& right) noexcept {
                   return GuidLess(left.type, right.type);
               });
    return Result<void>::Success();
}

Result<ContentHash> HashTypeTable(Allocator& allocator, TypeRegistry& types) noexcept {
    Array<TypeVersionEntry> list(allocator);
    if (auto listed = types.ListTypeVersions(list); !listed) {
        return Result<ContentHash>::Failure(listed.Error());
    }

    // 스크립트 타입은 넣지 않는다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절 11b-D7 — 클래스
    // 하나를 더할 때마다 모든 에셋의 키가 바뀐다).
    usize counted = 0;
    for (const TypeVersionEntry& entry : list) {
        counted += entry.script ? 0 : 1;
    }

    NuggetKeyWriter writer;
    writer.WriteList(counted);
    for (const TypeVersionEntry& entry : list) {
        if (entry.script) {
            continue;
        }

        writer.WriteGuid(entry.type);
        writer.WriteU32(static_cast<uint32>(entry.kind));
        writer.WriteU32(entry.version);
    }

    // Packed 필드다. 칸마다 (타입, 필드) 쌍이고 하나도 없으면 아무것도 쓰지 않는다.
    Array<PackedField> packed(allocator);
    for (const TypeVersionEntry& entry : list) {
        if (entry.script || (entry.kind != TypeKind::Class && entry.kind != TypeKind::Struct)) {
            continue;
        }

        auto lease = entry.kind == TypeKind::Class
                         ? types.Acquire(entry.type)
                         : types.AcquireValueType(entry.type, TypeKind::Struct);
        if (!lease) {
            return Result<ContentHash>::Failure(lease.Error());
        }

        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (HasFlag(field.flags, FieldFlags::Packed) &&
                !packed.TryPushBack(PackedField{entry.type, field.id})) {
                return Result<ContentHash>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    if (!packed.IsEmpty()) {
        writer.WriteList(packed.Size());
        for (const PackedField& field : packed) {
            writer.WriteGuid(field.type);
            writer.WriteGuid(field.field);
        }
    }

    return writer.Finish();
}

Result<void> ComputeCookKeys(Allocator& allocator, const CookKeyRequest& request,
                             CookKeySet& out) noexcept {
    out.keys.Clear();
    out.diagnostics.Clear();
    out.typeTable = ContentHash{};
    if (request.index == nullptr || request.files == nullptr || request.types == nullptr ||
        request.processors == nullptr || request.targets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    KeyWalk walk(allocator, request, out);
    return walk.Run();
}

} // namespace rocks
