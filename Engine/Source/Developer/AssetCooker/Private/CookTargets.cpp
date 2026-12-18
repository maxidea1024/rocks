#include <AssetCooker/CookTargets.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace {

constexpr LogCategory LogCookTargets{"AssetCooker"};

// 에디터 전용 엔진 콘텐츠 폴더 자신의 비교 키다(디렉터리 지정 `/Engine/Editor/` 판정 — 10.5절).
constexpr StringView EngineEditorContentDirectoryKey = "engine/editor";

bool AssetIdLess(AssetId left, AssetId right) noexcept {
    return GuidLess(left.value, right.value);
}

bool IsCookBundleTag(const PackageTag& tag) noexcept {
    return tag.key.View().StartsWith(AssetBundleTagPrefix, StringComparison::CaseSensitive);
}

// bundle 태그 하나의 구성원이다(이름이 비었거나 값이 null이 아닌 AssetId가 아니면 null id).
AssetId CookBundleTagMember(const PackageTag& tag) noexcept {
    if (tag.key.View().ByteCount() == AssetBundleTagPrefix.ByteCount()) {
        return AssetId{};
    }

    auto member = AssetId::TryParse(tag.value.View());
    return member ? member.Value() : AssetId{};
}

// 경로 항목 하나의 판정이다(비교 키 — 에셋은 일치, 디렉터리는 접두, 마운트는 그 마운트 키 접두 —
// `/Game/`은 `/Engine` 에셋을 걸지 않는다, Docs/Design/AssetSystem 4.7절).
bool CookPathKeyMatches(CookPathKind kind, StringView key, StringView entryKey) noexcept {
    if (kind == CookPathKind::Asset) {
        return entryKey == key;
    }

    return entryKey.ByteCount() > key.ByteCount() &&
           entryKey.StartsWith(key, StringComparison::CaseSensitive) &&
           entryKey.Data()[key.ByteCount()] == '/';
}

// 규칙 타입 조회다(미등록은 InvalidArgument — 설정 위반).
Result<TypeId> AcquireRuleType(TypeRegistry& types, StringView name) noexcept {
    auto wanted = types.AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()));
    if (!wanted) {
        return Result<TypeId>::Failure(
            wanted.Error() == ErrorCode::NotFound ? ErrorCode::InvalidArgument : wanted.Error());
    }

    return Result<TypeId>::Success(wanted.Value().Id());
}

struct PathMatcher {
    explicit PathMatcher(Allocator& allocator) noexcept : key(allocator) {
    }

    String key;
    CookPathKind kind = CookPathKind::Invalid;

    bool Matches(StringView entryKey) const noexcept {
        return CookPathKeyMatches(kind, key.View(), entryKey);
    }
};

// text의 판정을 만든다. 형식이 틀리면 InvalidArgument다.
Result<void> MakeMatcher(Allocator& allocator, StringView text, PathMatcher& out) noexcept {
    auto kind = ClassifyCookPath(allocator, text);
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    if (kind.Value() == CookPathKind::Invalid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.kind = kind.Value();
    const bool directory = kind.Value() == CookPathKind::Directory;
    const StringView path = directory ? StringView(text.Data(), text.ByteCount() - 1) : text;
    if (directory) {
        AssetMount mount = AssetMount::Game;
        auto isMount = TryParseAssetMount(allocator, path, mount);
        if (!isMount) {
            return Result<void>::Failure(isMount.Error());
        }

        if (isMount.Value()) {
            return out.key.TryAssign(AssetMountKey(mount));
        }
    }

    auto parsed = ParseLogicalPath(allocator, path, nullptr);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    return out.key.TryAssign(parsed.Value().Key());
}

Result<void> MakeMatchers(Allocator& allocator, Span<const String> texts,
                          Array<PathMatcher>& out) noexcept {
    if (auto reserved = out.TryReserve(texts.Size()); !reserved) {
        return reserved;
    }

    for (const String& text : texts) {
        PathMatcher matcher(allocator);
        if (auto made = MakeMatcher(allocator, text.View(), matcher); !made) {
            return made;
        }

        (void)out.TryPushBack(Move(matcher));
    }

    return Result<void>::Success();
}

bool AnyMatches(Span<const PathMatcher> matchers, StringView key) noexcept {
    for (const PathMatcher& matcher : matchers) {
        if (matcher.Matches(key)) {
            return true;
        }
    }

    return false;
}

using AssetIdSet = HashSet<AssetId, SeededHash<AssetId>>;

// 계산 상태다. 진단·대상·제외 목록에 넣는 할당 실패와 TypeRegistry 조회 오류(처리기 찾기·
// EditorOnly 판정)는 error_에 두고 계속한다(호출마다 분기하지 않는다) — Run이 끝에서 확인한다.
class TargetWalk {
public:
    TargetWalk(Allocator& allocator, const CookTargetRequest& request, CookTargetSet& out) noexcept
        : allocator_(allocator), request_(request), out_(out),
          source_(request.mode == CookTargetMode::EditorSource), never_(allocator),
          primary_(allocator), primaryList_(allocator), visited_(allocator), excluded_(allocator),
          queue_(allocator), reversed_(allocator), reverseQueue_(allocator) {
    }

    Result<void> Run() noexcept {
        const CookSettings& settings = *request_.settings;
        if (auto made = MakeMatchers(allocator_, settings.neverCook.View(), never_); !made) {
            return made;
        }

        if (auto marked = MarkPrimaryAssets(); !marked) {
            return marked;
        }

        // 원천은 인자만 뿌리다(22.4절 3 — 엔진 필수·alwaysCook·PrimaryAsset 규칙은 뿌리가 아니다).
        if (source_) {
            for (usize index = 0; index < request_.paths.Size(); ++index) {
                if (auto added = AddSourceRoots(request_.paths[index], static_cast<uint32>(index));
                    !added) {
                    return added;
                }
            }

            for (usize processed = 0; processed < queue_.Size();) {
                Process(*queue_[processed++]);
            }

            if (error_ != ErrorCode::None) {
                return Result<void>::Failure(error_);
            }

            return Finish();
        }

        // 엔진 필수 에셋은 전체·부분 쿠킹 모두 먼저 뿌리다(10.4절 결정 2 — 부분 쿠킹에서도 기존
        // 매니페스트에서 빠지지 않는다).
        const Array<EngineRequiredAsset>& required = request_.engineContent->requiredAssets;
        for (usize index = 0; index < required.Size(); ++index) {
            if (auto added = AddRequired(required[index], static_cast<uint32>(index)); !added) {
                return added;
            }
        }

        const bool partial = !request_.paths.IsEmpty();
        if (partial) {
            for (usize index = 0; index < request_.paths.Size(); ++index) {
                if (auto added = AddRoots(request_.paths[index], static_cast<uint32>(index), false);
                    !added) {
                    return added;
                }
            }

            if (request_.existing != nullptr) {
                AddExistingRoots();
            }
        } else {
            for (usize index = 0; index < settings.alwaysCook.Size(); ++index) {
                if (auto added = AddRoots(settings.alwaysCook[index].View(),
                                          static_cast<uint32>(index), true);
                    !added) {
                    return added;
                }
            }

            for (const AssetIndexEntry* primary : primaryList_) {
                AddRoot(*primary);
            }
        }

        // 폐포를 먼저 비우고 역방향 Build를 하나씩 넓힌다(넓힌 에셋도 폐포를 따른다 — 고정점).
        usize processed = 0;
        usize expanded = 0;
        while (processed < queue_.Size() || expanded < reverseQueue_.Size()) {
            if (processed < queue_.Size()) {
                Process(*queue_[processed++]);
            } else if (auto widened = Expand(*reverseQueue_[expanded++]); !widened) {
                return widened;
            }
        }

        if (partial && request_.existing != nullptr) {
            CheckExisting();
        }

        if (error_ != ErrorCode::None) {
            return Result<void>::Failure(error_);
        }

        return Finish();
    }

private:
    // 여기 오는 실패는 할당 실패와 TypeRegistry 조회 오류(처리기 찾기·EditorOnly 판정)다(처음
    // 것이 아니라 마지막 것을 둔다 — 어느 것이든 함수가 실패한다).
    void Keep(const Result<void>& step) noexcept {
        if (!step) {
            error_ = step.Error();
        }
    }

    void Diagnose(AssetDiagnosticCode code, bool warning, AssetId asset, AssetId related = {},
                  uint32 setting = 0) noexcept {
        Keep(out_.diagnostics.TryPushBack(CookDiagnostic{code, warning, asset, related, setting}));
    }

    // 에디터 전용 엔진 콘텐츠(`/Engine/Editor/` 아래 — 10.5절 EE1)이거나 NeverCook 경로이거나 대표
    // 타입이 EditorOnly 클래스인지다(EditorOnly 에셋은 NeverCook과 같은 규칙 — 결정 4, A4e2b). 대표
    // 타입이 이 프로세스에 없으면(NotFound — 로드되지 않은 모듈) 판정하지 않는다(키 단계가
    // UnsupportedVersion 오류를 낸다). 그 밖의 조회 오류는 함수 오류로 남긴다.
    // 원천 모드는 EditorOnly 클래스만 본다(에디터 프로세스는 neverCook·에디터 콘텐츠를 쓴다
    // — 22.4절 3).
    bool IsNever(const AssetIndexEntry& entry) noexcept {
        if (!source_ && (IsEngineEditorContentKey(entry.key.View()) ||
                         AnyMatches(never_.View(), entry.key.View()))) {
            return true;
        }

        auto editorOnly = IsCookEditorOnlyType(*request_.types, entry.type);
        if (!editorOnly) {
            Keep(Result<void>::Failure(editorOnly.Error()));
            return false;
        }

        return editorOnly.Value();
    }

    // PrimaryAsset 규칙에 맞는 항목을 모은다(전체·부분 모두 — PrimaryAsset 표시에 쓴다).
    Result<void> MarkPrimaryAssets() noexcept {
        for (const PrimaryAssetRule& rule : request_.settings->primaryAssets) {
            const StringView name = rule.type.View();
            auto type =
                request_.types->AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()));
            if (!type) {
                // 없는 타입은 ReadCookSettings가 거부하는 설정 위반이다. 그 밖(종료 뒤
                // ShuttingDown· lease 포화 Overflow)은 TypeRegistry 오류 그대로다.
                return Result<void>::Failure(type.Error() == ErrorCode::NotFound
                                                 ? ErrorCode::InvalidArgument
                                                 : type.Error());
            }

            Array<PathMatcher> directories(allocator_);
            if (auto made = MakeMatchers(allocator_, rule.directories.View(), directories); !made) {
                return made;
            }

            Array<const AssetIndexEntry*> entries(allocator_);
            if (auto listed =
                    request_.index->ListByType(type.Value().Id(), request_.types, entries);
                !listed) {
                return listed;
            }

            for (const AssetIndexEntry* entry : entries) {
                if (!AnyMatches(directories.View(), entry->key.View())) {
                    continue;
                }

                auto added = primary_.Add(entry->id);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                if (added.Value() == InsertOutcome::Inserted) {
                    if (auto pushed = primaryList_.TryPushBack(entry); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        algo::Sort(primaryList_.View(),
                   [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
                       return AssetIdLess(left->id, right->id);
                   });
        return Result<void>::Success();
    }

    // 엔진 필수 에셋 하나를 검사하고 뿌리로 더한다(10.4절 결정 3). 실패는 모두 오류 진단(setting =
    // 항목 순번)과 영어 Log Error 한 줄이다: 없음(마운트 없음 포함)·id 다름 MissingDependency(asset
    // = 기대 id, related = 실제 id), 같은 경로 DuplicatePath, 같은 id DuplicateAssetId, 대표 타입이
    // type의 파생이 아님 TypeMismatch, NeverCook·EditorOnly NeverCookReferenced(alwaysCook과 달리
    // 오류다). 항목 형식은 ReadEngineContentSettings가 검증했다(틀리면 InvalidArgument).
    Result<void> AddRequired(const EngineRequiredAsset& required, uint32 setting) noexcept {
        auto expected = AssetId::TryParse(required.id.View());
        if (!expected) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto path = ParseLogicalPath(allocator_, required.path.View(), nullptr);
        if (!path) {
            return Result<void>::Failure(
                path.Error() == ErrorCode::OutOfMemory ? path.Error() : ErrorCode::InvalidArgument);
        }

        // FindByPath의 오류는 NotFound·AlreadyExists뿐이다.
        auto found = request_.index->FindByPath(path.Value());
        if (!found) {
            const bool duplicate = found.Error() == ErrorCode::AlreadyExists;
            Diagnose(duplicate ? AssetDiagnosticCode::DuplicatePath
                               : AssetDiagnosticCode::MissingDependency,
                     false, expected.Value(), {}, setting);
            Log::Error(LogCookTargets, "Engine required asset {Path} (expected id {Id}) {Reason}",
                       required.path.View(), expected.Value(),
                       duplicate ? StringView("has several package files")
                                 : StringView("is not in the /Engine index"));
            return Result<void>::Success();
        }

        const AssetIndexEntry& entry = *found.Value();
        if (!(entry.id == expected.Value())) {
            Diagnose(AssetDiagnosticCode::MissingDependency, false, expected.Value(), entry.id,
                     setting);
            Log::Error(LogCookTargets,
                       "Engine required asset {Path} has id {Actual}, expected {Expected}",
                       required.path.View(), entry.id, expected.Value());
            return Result<void>::Success();
        }

        if (entry.duplicateId) {
            Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, entry.id, {}, setting);
            Log::Error(LogCookTargets, "Engine required asset {Path} shares its id {Id}",
                       required.path.View(), entry.id);
            return Result<void>::Success();
        }

        const StringView name = required.type.View();
        auto wanted =
            request_.types->AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()));
        if (!wanted) {
            return Result<void>::Failure(wanted.Error() == ErrorCode::NotFound
                                             ? ErrorCode::InvalidArgument
                                             : wanted.Error());
        }

        // 대표 타입이 이 프로세스에 없으면(NotFound — 로드되지 않은 모듈) 판정하지 않는다(키 단계가
        // UnsupportedVersion 오류를 낸다 — IsNever와 같다). 대표 타입이 없는 항목은 다른 타입이다.
        bool derived = false;
        if (entry.type != TypeId{}) {
            auto actual = request_.types->Acquire(entry.type);
            if (actual) {
                derived = actual.Value().IsA(wanted.Value().Id());
            } else if (actual.Error() == ErrorCode::NotFound) {
                derived = true;
            } else {
                return Result<void>::Failure(actual.Error());
            }
        }

        if (!derived) {
            Diagnose(AssetDiagnosticCode::TypeMismatch, false, entry.id, {}, setting);
            Log::Error(LogCookTargets, "Engine required asset {Path} ({Id}) is not a {Type}",
                       required.path.View(), entry.id, name);
            return Result<void>::Success();
        }

        if (IsNever(entry)) {
            // 프로젝트가 엔진 필수 에셋을 뺄 수 없다(10.4절 결정 2).
            Diagnose(AssetDiagnosticCode::NeverCookReferenced, false, entry.id, {}, setting);
            Log::Error(LogCookTargets,
                       "Engine required asset {Path} ({Id}) is excluded by neverCook, an "
                       "editor-only class, or /Engine/Editor",
                       required.path.View(), entry.id);
            return Result<void>::Success();
        }

        Enqueue(entry);
        return Result<void>::Success();
    }

    // text가 가리키는 항목을 뿌리로 더한다. 아무것도 가리키지 않으면 alwaysCook은 경고·인자는
    // 오류 InvalidPath, 에셋 경로가 같은 경로 키 파일 둘 이상이면 오류 DuplicatePath다. 제외 대상
    // 항목은 경고 NeverCookReferenced다 — 다만 항목 자신이 에디터 콘텐츠가 아닌 더 넓은 지정(예:
    // `/Engine/`)이 품은 에디터 콘텐츠는 진단 없이 뺀다(10.5절 결정 3). 부분 쿠킹 인자의 제외
    // 대상은 자신은 넣지 않고 역방향 Build만 넓힌다(원천만 고친 뒤의 부분 쿠킹 — 10.5절 결정 3).
    Result<void> AddRoots(StringView text, uint32 setting, bool fromSettings) noexcept {
        PathMatcher matcher(allocator_);
        if (auto made = MakeMatcher(allocator_, text, matcher); !made) {
            return made;
        }

        Array<const AssetIndexEntry*> entries(allocator_);
        if (auto listed = ListRootEntries(text, matcher, setting, entries, fromSettings); !listed) {
            return listed;
        }

        // 항목 자신이 에디터 콘텐츠인지다: 에셋은 그 키, 디렉터리는 `/Engine/Editor/` 자신이거나 그
        // 아래다(마운트 전체 지정은 아니다).
        const StringView itemKey = matcher.key.View();
        const bool editorItem =
            IsEngineEditorContentKey(itemKey) ||
            (matcher.kind == CookPathKind::Directory && itemKey == EngineEditorContentDirectoryKey);
        for (const AssetIndexEntry* entry : entries) {
            if (entry->duplicateId) {
                Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, entry->id, {}, setting);
            } else if (IsNever(*entry)) {
                if (editorItem || !IsEngineEditorContentKey(entry->key.View())) {
                    // 명시한 에셋이 NeverCook이다 — NeverCook이 이긴다(UE와 같다).
                    Diagnose(AssetDiagnosticCode::NeverCookReferenced, true, entry->id, {},
                             setting);
                }

                if (!fromSettings) {
                    ExpandReverse(*entry);
                }
            } else if (matcher.kind == CookPathKind::Directory && OwnerSkips(*entry)) {
                // 디렉터리가 품은, 소유자가 이 프로파일에서 쓰지 않는 에셋이다(진단 없음 — 10.2절
                // "IG1c1 개정"). 부분 쿠킹 인자면 제외 대상처럼 역방향 Build만 넓힌다.
                if (!fromSettings) {
                    ExpandReverse(*entry);
                }
            } else {
                // 부분 쿠킹의 인자 뿌리는 역방향 Build를 넓힌다(alwaysCook은 아니다).
                if (fromSettings) {
                    Enqueue(*entry);
                } else {
                    MarkReverse(*entry);
                }
            }
        }

        return Result<void>::Success();
    }

    // 원천 모드의 인자 뿌리다(22.4절 3): 에셋 경로만 받고(디렉터리는 InvalidArgument — 준비자
    // Begin은 에셋 하나다), 없음·같은 경로는 게임 부분 쿠킹과 같은 오류 진단이고, EditorOnly
    // 클래스는 오류 NeverCookReferenced다(원천은 그 에셋을 줄 수 없다). 역방향 Build는 넓히지
    // 않는다.
    Result<void> AddSourceRoots(StringView text, uint32 setting) noexcept {
        PathMatcher matcher(allocator_);
        if (auto made = MakeMatcher(allocator_, text, matcher); !made) {
            return made;
        }

        if (matcher.kind != CookPathKind::Asset) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<const AssetIndexEntry*> entries(allocator_);
        if (auto listed = ListRootEntries(text, matcher, setting, entries, false); !listed) {
            return listed;
        }

        for (const AssetIndexEntry* entry : entries) {
            if (entry->duplicateId) {
                Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, entry->id, {}, setting);
            } else if (IsNever(*entry)) {
                Diagnose(AssetDiagnosticCode::NeverCookReferenced, false, entry->id, {}, setting);
            } else {
                Enqueue(*entry);
            }
        }

        return Result<void>::Success();
    }

    // text가 가리키는 항목을 entries에 모은다. 같은 경로 파일 둘 이상이면 오류 DuplicatePath,
    // 아무것도 없으면 InvalidPath(fromSettings면 경고)를 남기고 entries는 빈다.
    Result<void> ListRootEntries(StringView text, const PathMatcher& matcher, uint32 setting,
                                 Array<const AssetIndexEntry*>& entries,
                                 bool fromSettings) noexcept {
        if (matcher.kind == CookPathKind::Asset) {
            auto path = ParseLogicalPath(allocator_, text, nullptr);
            if (!path) {
                return Result<void>::Failure(path.Error());
            }

            // FindByPath의 오류는 NotFound·AlreadyExists뿐이다.
            auto found = request_.index->FindByPath(path.Value());
            if (found) {
                if (auto pushed = entries.TryPushBack(found.Value()); !pushed) {
                    return pushed;
                }
            } else if (found.Error() == ErrorCode::AlreadyExists) {
                // 같은 경로 파일이 둘 이상이다 — 어느 것도 뿌리로 고를 수 없다.
                Diagnose(AssetDiagnosticCode::DuplicatePath, false, {}, {}, setting);
                return Result<void>::Success();
            }
        } else {
            const StringView directory(text.Data(), text.ByteCount() - 1);
            if (auto listed = request_.index->ListUnder(directory, true, entries); !listed) {
                return listed;
            }
        }

        if (entries.IsEmpty()) {
            Diagnose(AssetDiagnosticCode::InvalidPath, fromSettings, {}, {}, setting);
        }

        return Result<void>::Success();
    }

    // PrimaryAsset 규칙으로만 닿은 뿌리다(NeverCook이면 진단 없이 뺀다 — 소유자가 Skip한 에셋도
    // 진단 없이 뺀다).
    void AddRoot(const AssetIndexEntry& entry) noexcept {
        if (entry.duplicateId) {
            Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, entry.id);
        } else if (!IsNever(entry) && !OwnerSkips(entry)) {
            Enqueue(entry);
        }
    }

    // 디렉터리·PrimaryAsset 규칙으로 닿은 뿌리 entry를 ImportOwner 소유자가 이 프로파일에서 쓰지
    // 않는지다(10.2절 "IG1c1 개정" — 자료 옆 디렉터리에 놓인 모바일의 HQ 라이트맵 텍스처). 소유자의
    // 처리기에 소유자의 entry 간선(Hard·Soft)을 판정하게 하고 Skip이면 참이다. 판정하지 않으면
    // (처리기 표 없음·소유자 없음·같은 id 둘·간선 없음) 거짓이다.
    bool OwnerSkips(const AssetIndexEntry& entry) noexcept {
        if (request_.processors == nullptr) {
            return false;
        }

        for (const PackageDependencyEntry& ownerDependency : entry.dependencies) {
            if (ownerDependency.kind != PackageDependencyKind::ImportOwner) {
                continue;
            }

            // FindById의 오류는 NotFound·AlreadyExists뿐이다(둘 다 판정하지 않는다).
            auto owner = request_.index->FindById(ownerDependency.asset);
            if (!owner) {
                continue;
            }

            const AssetIndexEntry& ownerEntry = *owner.Value();
            const CookProcessor* classifier = Classifier(ownerEntry);
            if (classifier == nullptr) {
                continue;
            }

            for (const PackageDependencyEntry& edge : ownerEntry.dependencies) {
                const bool cookEdge = edge.kind == PackageDependencyKind::Hard ||
                                      edge.kind == PackageDependencyKind::Soft;
                if (cookEdge && edge.asset == entry.id &&
                    classifier->ClassifyCookDependency(ownerEntry, *request_.profile, edge) ==
                        CookDependencyRule::Skip) {
                    return true;
                }
            }
        }

        return false;
    }

    // 고유 항목(같은 id 없음)만 들어온다 — 대상 처리가 항목을 다시 찾지 않는다.
    void Enqueue(const AssetIndexEntry& entry) noexcept {
        auto added = visited_.Add(entry.id);
        if (!added) {
            Keep(Result<void>::Failure(added.Error()));
        } else if (added.Value() == InsertOutcome::Inserted) {
            Keep(queue_.TryPushBack(&entry));
        }
    }

    // 의존 하나다(hardLike = Hard·bundle — 없거나 NeverCook이면 오류). FindById의 오류는
    // NotFound·AlreadyExists뿐이다.
    void Follow(AssetId from, AssetId to, bool hardLike) noexcept {
        auto found = request_.index->FindById(to);
        if (!found) {
            if (found.Error() == ErrorCode::NotFound) {
                Diagnose(AssetDiagnosticCode::MissingDependency, !hardLike, from, to);
            } else {
                Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, from, to);
            }
        } else if (IsNever(*found.Value())) {
            if (hardLike) {
                Diagnose(AssetDiagnosticCode::NeverCookReferenced, false, from, to);
            } else {
                auto added = excluded_.Add(to);
                Keep(added ? Result<void>::Success() : Result<void>::Failure(added.Error()));
            }
        } else {
            Enqueue(*found.Value());
        }
    }

    // entry를 대상으로 하고 그 역방향 Build도 넓힌다(인자 뿌리와 역방향으로 더한 에셋 — 폐포로 먼저
    // 들어온 에셋이 뒤에 역방향으로 닿아도 넓힌다).
    void MarkReverse(const AssetIndexEntry& entry) noexcept {
        Enqueue(entry);
        ExpandReverse(entry);
    }

    // entry 자신은 대상에 넣지 않고 그것을 Build로 쓰는 에셋만 넓힌다(제외 대상 인자 뿌리 — 10.5절
    // 결정 3).
    void ExpandReverse(const AssetIndexEntry& entry) noexcept {
        auto added = reversed_.Add(entry.id);
        if (!added) {
            Keep(Result<void>::Failure(added.Error()));
        } else if (added.Value() == InsertOutcome::Inserted) {
            Keep(reverseQueue_.TryPushBack(&entry));
        }
    }

    // entry의 의존 판정 처리기다(10.2절 "IG1c1 개정"). 조회 오류는 함수 오류로 남기고 판정하지
    // 않는다(null — 함수가 어차피 실패한다).
    const CookProcessor* Classifier(const AssetIndexEntry& entry) noexcept {
        auto found = FindCookDependencyClassifier(request_.processors, entry);
        if (!found) {
            Keep(Result<void>::Failure(found.Error()));
            return nullptr;
        }

        return found.Value();
    }

    void Process(const AssetIndexEntry& entry) noexcept {
        const AssetId id = entry.id;
        // 원천은 Soft를 따라가지 않는다(로더가 Soft 대상을 로드하지 않는다 — 22.4절 3). 처리기가
        // Follow로 답한 Soft는 원천에서도 따라간다.
        const bool soft = !source_ && request_.settings->cookSoftReferences;
        const CookProcessor* classifier = Classifier(entry);
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            // Skip한 간선은 진단·excluded 없이 빠진다(다른 대상이 걸면 그 간선으로 대상이 된다).
            if (CookDependencyFollowed(classifier, request_.profile, entry, dependency, soft)) {
                Follow(id, dependency.asset, dependency.kind == PackageDependencyKind::Hard);
            }
        }

        if (primary_.Contains(id)) {
            for (const PackageTag& tag : entry.tags) {
                if (!IsCookBundleTag(tag)) {
                    continue;
                }

                const AssetId member = CookBundleTagMember(tag);
                if (member.IsNull()) {
                    Diagnose(AssetDiagnosticCode::CorruptPackage, false, id);
                } else {
                    Follow(id, member, true);
                }
            }
        }
    }

    // entry를 Build로 의존하는 에셋도 다시 쿠킹한다(원본을 고치면 그것을 묶는 에셋도 — 10절). 제외
    // 대상 참조자는 대상에 넣지 않지만 그 너머로 역방향을 잇는다(제외 대상 중간 단계 — 10.5절 결정
    // 3).
    Result<void> Expand(const AssetIndexEntry& entry) noexcept {
        const AssetId id = entry.id;
        Array<const AssetIndexEntry*> referencers(allocator_);
        if (auto listed = request_.index->Referencers(
                id, DependencyKindBit(PackageDependencyKind::Build), referencers);
            !listed) {
            return listed;
        }

        for (const AssetIndexEntry* referencer : referencers) {
            if (referencer->duplicateId) {
                Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, id, referencer->id);
            } else if (IsNever(*referencer)) {
                ExpandReverse(*referencer);
            } else {
                MarkReverse(*referencer);
            }
        }

        return Result<void>::Success();
    }

    // 부분 쿠킹의 기존 매니페스트 항목도 뿌리다(10절 — cookKey가 달라진 기존 항목을 다시 쿠킹하려고
    // 키를 계산한다, 같으면 A4d가 재사용한다). 폐포만 따르고 역방향 Build는 넓히지 않는다. 색인에
    // 없거나 NeverCook이 된 항목은 사라진 항목이다(다시 게시하지 않는다 — AssetId 순으로 쌓인다).
    // 같은 id가 둘 이상이면 오류 DuplicateAssetId(asset = 그 id)다.
    void AddExistingRoots() noexcept {
        for (const CookedManifestEntry& entry : request_.existing->entries) {
            auto found = request_.index->FindById(entry.asset);
            if (!found) {
                // FindById의 오류는 NotFound·AlreadyExists뿐이다.
                if (found.Error() == ErrorCode::NotFound) {
                    Keep(out_.removed.TryPushBack(entry.asset));
                } else {
                    Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, entry.asset);
                }
            } else if (IsNever(*found.Value())) {
                Keep(out_.removed.TryPushBack(entry.asset));
            } else {
                Enqueue(*found.Value());
            }
        }
    }

    // 이번에 다시 쿠킹하지 않는 남은 기존 항목(대상도 사라진 항목도 아님 — 같은 id 항목)이 사라진
    // 항목을 Hard로 의존하면 오류다. 대상의 의존은 옛 매니페스트가 아니라 색인으로 이미
    // 보았다(Follow).
    void CheckExisting() noexcept {
        const CookedManifest& existing = *request_.existing;
        for (const CookedManifestEntry& entry : existing.entries) {
            if (IsRemoved(entry.asset) || visited_.Contains(entry.asset)) {
                continue;
            }

            for (const CookedManifestDependency& dependency : entry.dependencies) {
                if (dependency.kind == PackageDependencyKind::Hard && IsRemoved(dependency.asset)) {
                    Diagnose(AssetDiagnosticCode::MissingDependency, false, entry.asset,
                             dependency.asset);
                }
            }
        }
    }

    bool IsRemoved(AssetId id) const noexcept {
        return algo::BinarySearch(out_.removed.View(), id,
                                  [](AssetId left, AssetId right) noexcept {
                                      return AssetIdLess(left, right);
                                  }) != algo::NotFound;
    }

    Result<void> Finish() noexcept {
        algo::Sort(queue_.View(),
                   [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
                       return AssetIdLess(left->id, right->id);
                   });
        if (auto reserved = out_.targets.TryReserve(queue_.Size()); !reserved) {
            return reserved;
        }

        for (const AssetIndexEntry* entry : queue_) {
            CookTarget target(allocator_);
            target.id = entry->id;
            target.primary = primary_.Contains(entry->id);
            if (target.primary) {
                if (auto collected = CollectCookBundles(allocator_, *entry, target.bundles);
                    !collected) {
                    return collected;
                }
            }

            (void)out_.targets.TryPushBack(Move(target));
        }

        // NeverCook 에셋은 대상이 되지 않으므로 제외 목록과 대상은 겹치지 않는다.
        if (auto reserved = out_.excluded.TryReserve(excluded_.Count()); !reserved) {
            return reserved;
        }

        excluded_.ForEach([&](const AssetId& id) noexcept { (void)out_.excluded.TryPushBack(id); });

        algo::Sort(out_.excluded.View(),
                   [](AssetId left, AssetId right) noexcept { return AssetIdLess(left, right); });
        algo::Sort(out_.removed.View(),
                   [](AssetId left, AssetId right) noexcept { return AssetIdLess(left, right); });
        algo::Sort(out_.diagnostics.View(), CookDiagnosticBefore);
        return Result<void>::Success();
    }

    Allocator& allocator_;
    const CookTargetRequest& request_;
    CookTargetSet& out_;
    // 에디터 원천 모드인지다(22.4절 3).
    bool source_ = false;
    Array<PathMatcher> never_;
    AssetIdSet primary_;
    Array<const AssetIndexEntry*> primaryList_;
    AssetIdSet visited_;
    AssetIdSet excluded_;
    Array<const AssetIndexEntry*> queue_;
    // 역방향 Build를 넓힐 에셋이다(인자 뿌리와 역방향으로 더한 에셋).
    AssetIdSet reversed_;
    Array<const AssetIndexEntry*> reverseQueue_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace

Result<bool> IsCookEditorOnlyType(TypeRegistry& types, TypeId type) noexcept {
    if (type == TypeId{}) {
        return Result<bool>::Success(false);
    }

    auto acquired = types.Acquire(type);
    if (!acquired) {
        // 이 프로세스에 없는 타입(로드되지 않은 모듈)은 판정하지 않는다(키 단계가
        // UnsupportedVersion을 낸다).
        return acquired.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                       : Result<bool>::Failure(acquired.Error());
    }

    return Result<bool>::Success(HasFlag(acquired.Value().Schema().flags, TypeFlags::EditorOnly));
}

CookPrimaryAssetJudge::CookPrimaryAssetJudge(Allocator& allocator) noexcept
    : allocator_(&allocator), ruleTypes_(allocator), ruleEnds_(allocator), keys_(allocator),
      kinds_(allocator) {
}

Result<void> CookPrimaryAssetJudge::Initialize(TypeRegistry& types,
                                               const CookSettings& settings) noexcept {
    if (ready_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> built = Result<void>::Success();
    for (const PrimaryAssetRule& rule : settings.primaryAssets) {
        auto wanted = AcquireRuleType(types, rule.type.View());
        if (!wanted) {
            built = Result<void>::Failure(wanted.Error());
            break;
        }

        built = ruleTypes_.TryPushBack(wanted.Value());
        for (usize at = 0; built && at < rule.directories.Size(); ++at) {
            PathMatcher matcher(*allocator_);
            built = MakeMatcher(*allocator_, rule.directories[at].View(), matcher);
            if (built) {
                built = kinds_.TryPushBack(matcher.kind);
            }

            if (built) {
                built = keys_.TryPushBack(Move(matcher.key));
            }
        }

        if (built) {
            built = ruleEnds_.TryPushBack(keys_.Size());
        }

        if (!built) {
            break;
        }
    }

    if (!built) {
        ruleTypes_.Clear();
        ruleEnds_.Clear();
        keys_.Clear();
        kinds_.Clear();
        return built;
    }

    types_ = &types;
    ready_ = true;
    return Result<void>::Success();
}

Result<bool> CookPrimaryAssetJudge::Judge(const AssetIndexEntry& entry) const noexcept {
    if (!ready_) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    usize begin = 0;
    for (usize rule = 0; rule < ruleTypes_.Size(); ++rule) {
        const usize end = ruleEnds_[rule];
        // AssetIndex::ListByType와 같은 판정이다(같은 타입, 또는 등록된 타입의 파생).
        bool typed = entry.type == ruleTypes_[rule];
        if (!typed && entry.type != TypeId{}) {
            auto derived = types_->IsA(entry.type, ruleTypes_[rule]);
            if (derived) {
                typed = derived.Value();
            } else if (derived.Error() != ErrorCode::NotFound &&
                       derived.Error() != ErrorCode::TypeMismatch) {
                return Result<bool>::Failure(derived.Error());
            }
        }

        for (usize at = begin; typed && at < end; ++at) {
            if (CookPathKeyMatches(kinds_[at], keys_[at].View(), entry.key.View())) {
                return Result<bool>::Success(true);
            }
        }

        begin = end;
    }

    return Result<bool>::Success(false);
}

Result<bool> IsCookPrimaryAsset(Allocator& scratch, TypeRegistry& types,
                                const CookSettings& settings,
                                const AssetIndexEntry& entry) noexcept {
    // 대상 계산(MarkPrimaryAssets)처럼 모든 규칙의 타입·디렉터리를 본다 — 앞 규칙이 맞아도 뒤
    // 규칙의 설정 위반은 오류다(같은 설정에 같은 오류).
    CookPrimaryAssetJudge judge(scratch);
    if (auto ready = judge.Initialize(types, settings); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    return judge.Judge(entry);
}

bool CookBundleTagsValid(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (IsCookBundleTag(tag) && CookBundleTagMember(tag).IsNull()) {
            return false;
        }
    }

    return true;
}

Result<void> CollectCookBundles(Allocator& allocator, const AssetIndexEntry& entry,
                                Array<CookTargetBundle>& out) noexcept {
    if (!out.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PackageTag& tag : entry.tags) {
        if (!IsCookBundleTag(tag)) {
            continue;
        }

        const AssetId member = CookBundleTagMember(tag);
        if (member.IsNull()) {
            continue;
        }

        const StringView key = tag.key.View();
        const StringView name(key.Data() + AssetBundleTagPrefix.ByteCount(),
                              key.ByteCount() - AssetBundleTagPrefix.ByteCount());
        // 태그는 (키, 값) 순이고 같은 쌍이 없다(PackageTags 형식) — 같은 bundle은 늘 마지막
        // 항목이고 구성원은 겹치지 않는다.
        const usize count = out.Size();
        if (count == 0 || out[count - 1].name.View() != name) {
            CookTargetBundle created(allocator);
            if (auto assigned = created.name.TryAssign(name); !assigned) {
                return assigned;
            }

            if (auto pushed = out.TryPushBack(Move(created)); !pushed) {
                return pushed;
            }
        }

        CookTargetBundle& bundle = out[out.Size() - 1];
        if (auto pushed = bundle.members.TryPushBack(member); !pushed) {
            return pushed;
        }
    }

    // 구성원은 표준 문자열 순으로 왔다 — AssetId 순으로 맞춘다.
    for (CookTargetBundle& bundle : out) {
        algo::Sort(bundle.members.View(),
                   [](AssetId left, AssetId right) noexcept { return AssetIdLess(left, right); });
    }

    return Result<void>::Success();
}

Result<void> ComputeCookTargets(Allocator& allocator, const CookTargetRequest& request,
                                CookTargetSet& out) noexcept {
    out.targets.Clear();
    out.excluded.Clear();
    out.removed.Clear();
    out.diagnostics.Clear();
    if (request.index == nullptr || request.types == nullptr || request.settings == nullptr ||
        request.engineContent == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 원천은 인자만 뿌리이고 재사용은 PlanCookReuse다(22.4절 3).
    if (request.mode == CookTargetMode::EditorSource &&
        (request.paths.IsEmpty() || request.existing != nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (request.mode != CookTargetMode::Game && request.mode != CookTargetMode::EditorSource) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 의존 판정은 처리기 표와 프로파일을 함께 준다(10.2절 "IG1c1 개정").
    if ((request.processors == nullptr) != (request.profile == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TargetWalk walk(allocator, request, out);
    return walk.Run();
}

Result<const CookProcessor*> FindCookDependencyClassifier(const CookProcessorTable* processors,
                                                          const AssetIndexEntry& entry) noexcept {
    if (processors == nullptr || entry.type == TypeId{}) {
        return Result<const CookProcessor*>::Success(nullptr);
    }

    auto found = processors->Find(entry.type);
    if (found || found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::TypeMismatch) {
        return Result<const CookProcessor*>::Success(found ? found.Value() : nullptr);
    }

    return Result<const CookProcessor*>::Failure(found.Error());
}

bool CookDependencyFollowed(const CookProcessor* classifier, const TargetProfile* profile,
                            const AssetIndexEntry& entry, const PackageDependencyEntry& dependency,
                            bool followSoft) noexcept {
    const bool hard = dependency.kind == PackageDependencyKind::Hard;
    if (!hard && dependency.kind != PackageDependencyKind::Soft) {
        return false;
    }

    const CookDependencyRule rule =
        classifier != nullptr && profile != nullptr
            ? classifier->ClassifyCookDependency(entry, *profile, dependency)
            : CookDependencyRule::Default;
    if (rule == CookDependencyRule::Skip) {
        return false;
    }

    return hard || followSoft || rule == CookDependencyRule::Follow;
}

} // namespace rocks
