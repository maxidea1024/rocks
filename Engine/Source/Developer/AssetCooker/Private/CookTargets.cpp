#include <AssetCooker/CookTargets.h>
#include <AssetCooker/CookDerivedEdges.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/LocalizedAssetPath.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Localization/CultureTag.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace {

constexpr LogCategory LogCookTargets{"AssetCooker"};

// 에디터 전용 엔진 콘텐츠 폴더 자신의 비교 키다(디렉터리 지정 `/Engine/Editor/` 판정 — 10.5절).
constexpr StringView EngineEditorContentDirectoryKey = "engine/editor";

bool AssetIdLess(AssetId left, AssetId right) noexcept {
    return GuidLess(left.value, right.value);
}

// 마운트 바로 아래의 지역화 폴더 이름이다(`/<마운트>/Localized` — LocalizedAssetPath.h).
constexpr StringView LocalizedCookFolder = "Localized";

// 원본 하나와 그 판 하나다(원본 AssetId·판 AssetId 순으로 정렬해 원본마다 찾는다).
struct LocalizedCookLink {
    AssetId source{};
    const AssetIndexEntry* variant = nullptr;
};

bool LocalizedCookLinkLess(const LocalizedCookLink& left, const LocalizedCookLink& right) noexcept {
    if (!(left.source == right.source)) {
        return AssetIdLess(left.source, right.source);
    }

    return AssetIdLess(left.variant->id, right.variant->id);
}

// 에셋이 Sparks 클래스를 골랐는지다(ScriptClassTagKey — Docs/Design/ScriptRuntime/54-EI11.ko.md
// 54.8절).
bool ChoosesScriptClass(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == ScriptClassTagKey) {
            return true;
        }
    }

    return false;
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

// 게임 기능 mount의 데이터 에셋 비교 키("fishing/fishing")를 out에 쓴다
// (Docs/Design/ModularGameplay 6.3절).
Result<void> MakeFeatureDataKey(const ProjectLayout& layout, AssetMount mount,
                                String& out) noexcept {
    const StringView key = layout.MountKey(mount);
    if (auto assigned = out.TryAssign(key); !assigned) {
        return assigned;
    }

    if (auto appended = out.TryAppend("/"); !appended) {
        return appended;
    }

    return out.TryAppend(key);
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

// text의 판정을 만든다. 형식이 틀리거나 layout에 없는 마운트면 InvalidArgument다.
Result<void> MakeMatcher(const ProjectLayout& layout, StringView text, PathMatcher& out) noexcept {
    auto kind = ClassifyCookPath(layout, text);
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
        auto mount = layout.ParseMount(path);
        if (!mount) {
            return Result<void>::Failure(mount.Error());
        }

        if (mount.Value() != AssetMount::None) {
            return out.key.TryAssign(layout.MountKey(mount.Value()));
        }
    }

    auto parsed = layout.ParsePath(path);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    return out.key.TryAssign(parsed.Value().Key());
}

Result<void> MakeMatchers(const ProjectLayout& layout, Allocator& allocator,
                          Span<const String> texts, Array<PathMatcher>& out) noexcept {
    if (auto reserved = out.TryReserve(texts.Size()); !reserved) {
        return reserved;
    }

    for (const String& text : texts) {
        PathMatcher matcher(allocator);
        if (auto made = MakeMatcher(layout, text.View(), matcher); !made) {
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
        : allocator_(allocator), request_(request), layout_(request.index->Layout()), out_(out),
          source_(request.mode == CookTargetMode::EditorSource), never_(allocator),
          primary_(allocator), primaryList_(allocator), visited_(allocator), excluded_(allocator),
          queue_(allocator), walk_(allocator), followed_(allocator), reversed_(allocator),
          reverseQueue_(allocator), cultures_(allocator), localizedNever_(allocator),
          links_(allocator), added_(allocator), existingDerived_(allocator), ownerEdges_(allocator),
          ownerNumbers_(allocator) {
    }

    Result<void> Run() noexcept {
        const CookSettings& settings = *request_.settings;
        if (auto made = MakeMatchers(layout_, allocator_, settings.neverCook.View(), never_);
            !made) {
            return made;
        }

        if (auto marked = MarkPrimaryAssets(); !marked) {
            return marked;
        }

        // 소스는 인자만 뿌리다(22.4절 3 — 엔진 필수·alwaysCook·PrimaryAsset 규칙은 뿌리가 아니다).
        if (source_) {
            for (usize index = 0; index < request_.paths.Size(); ++index) {
                if (auto added = AddSourceRoots(request_.paths[index], static_cast<uint32>(index));
                    !added) {
                    return added;
                }
            }

            for (AssetId asset : request_.assets) {
                AddSourceAsset(asset);
            }

            for (usize processed = 0; processed < walk_.Size();) {
                Process(walk_[processed++]);
            }

            if (error_ != ErrorCode::None) {
                return Result<void>::Failure(error_);
            }

            return Finish();
        }

        // 언어별 에셋 판을 먼저 가른다(뿌리·폐포가 쓰지 않을 판을 제외 대상으로 안다).
        if (auto scanned = ScanLocalizedVariants(); !scanned) {
            return scanned;
        }

        // 엔진 필수 에셋은 전체·부분 쿠킹 모두 먼저 뿌리다(10.4절 결정 2 — 부분 쿠킹에서도 기존
        // 매니페스트에서 빠지지 않는다).
        const Array<EngineRequiredAsset>& required = request_.engineContent->requiredAssets;
        for (usize index = 0; index < required.Size(); ++index) {
            if (auto added = AddRequired(required[index], static_cast<uint32>(index)); !added) {
                return added;
            }
        }

        for (const AssetId asset : request_.programAssets) {
            AddProgramAsset(asset);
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
        while (processed < walk_.Size() || expanded < reverseQueue_.Size()) {
            if (processed < walk_.Size()) {
                Process(walk_[processed++]);
            } else if (auto widened = Expand(*reverseQueue_[expanded++]); !widened) {
                return widened;
            }
        }

        if (partial && request_.existing != nullptr) {
            RemoveUndeclaredDerived();
            CheckExisting();
        }

        if (error_ != ErrorCode::None) {
            return Result<void>::Failure(error_);
        }

        return Finish();
    }

private:
    // 의존을 따라갈 에셋 하나다. 대상이 아니면 거쳐 가기만 한다.
    struct WalkStep {
        const AssetIndexEntry* entry = nullptr;
        bool isTarget = false;
    };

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

    // 원인을 Error 로그로도 남기는 오류 진단이다. 받은 쪽이 같은 실패를 다시 Error로 남기지 않는다
    // (22.11절).
    void DiagnoseReported(AssetDiagnosticCode code, AssetId asset, AssetId related = {},
                          uint32 setting = 0) noexcept {
        Keep(out_.diagnostics.TryPushBack(
            CookDiagnostic{code, false, asset, related, setting, ErrorCode::None, true}));
    }

    // 에디터 전용 엔진 콘텐츠(`/Engine/Editor/` 아래 — 10.5절 EE1)이거나 NeverCook 경로이거나 대표
    // 타입이 EditorOnly 클래스인지다(EditorOnly 에셋은 NeverCook과 같은 규칙 — 결정 4, A4e2b). 대표
    // 타입이 이 프로세스에 없으면(NotFound — 로드되지 않은 모듈) 판정하지 않는다(키 단계가
    // UnsupportedVersion 오류를 낸다). 그 밖의 조회 오류는 함수 오류로 남긴다.
    // 소스 모드는 EditorOnly 클래스만 본다(에디터 프로세스는 neverCook·에디터 콘텐츠를 쓴다
    // — 22.4절 3).
    // 게임 쿠킹은 쓰지 않을 언어별 에셋 판(지정 밖 언어·경로 오류·원본 오류 —
    // ScanLocalizedVariants)과 대상에서 꺼지는 플러그인의 에셋도 제외 대상이다.
    bool IsNever(const AssetIndexEntry& entry) noexcept {
        if (!source_ && (IsEngineEditorContentKey(entry.key.View()) ||
                         AnyMatches(never_.View(), entry.key.View()) ||
                         localizedNever_.Contains(entry.id) || IsDisabledMount(entry.mount))) {
            return true;
        }

        auto editorOnly = IsCookEditorOnlyType(*request_.types, entry.type);
        if (!editorOnly) {
            Keep(Result<void>::Failure(editorOnly.Error()));
            return false;
        }

        return editorOnly.Value();
    }

    // 쿠킹 대상에서 꺼지는 플러그인의 마운트인지다(AssetSystem 4.8절 8).
    bool IsDisabledMount(AssetMount mount) const noexcept {
        for (const AssetMount disabled : request_.disabledMounts) {
            if (disabled == mount) {
                return true;
            }
        }

        return false;
    }

    // 쿠킹하는 from이 to를 참조해도 되는지다(AssetSystem 4.8절 5·8 — 어기면 오류
    // CrossMountReference와 원인을 적은 Log Error 한 줄). 없는 에셋·같은 id는 Follow가 진단하므로
    // 참이다. 에디터 원천은 보지 않는다(저장이 이미 막았고, 에디터는 켠 플러그인을 모두 본다).
    bool CheckReference(const AssetIndexEntry& from, AssetId to) noexcept {
        if (source_) {
            return true;
        }

        auto found = request_.index->FindById(to);
        if (!found) {
            return true;
        }

        const AssetIndexEntry& target = *found.Value();
        if (IsDisabledMount(target.mount)) {
            Log::Error(LogCookTargets,
                       "Asset {From} references {To}, but plugin mount {Mount} is off for the "
                       "{Platform} game; enable the plugin for that target or remove the reference",
                       from.path.View(), target.path.View(), layout_.MountName(target.mount),
                       request_.profile != nullptr ? request_.profile->id.View() : StringView());
        } else if (!layout_.CanReference(from.mount, target.mount)) {
            Log::Error(LogCookTargets,
                       "Asset {From} references {To}, but {FromMount} may not reference {ToMount}",
                       from.path.View(), target.path.View(), layout_.MountName(from.mount),
                       layout_.MountName(target.mount));
        } else {
            return true;
        }

        DiagnoseReported(AssetDiagnosticCode::CrossMountReference, from.id, to);
        return false;
    }

    // CheckReference의 판정만이다(진단하지 않는다 — 의존을 볼 때 이미 진단했다).
    bool CanFollow(const AssetIndexEntry& from, AssetId to) const noexcept {
        auto found = request_.index->FindById(to);
        return source_ || !found ||
               (!IsDisabledMount(found.Value()->mount) &&
                layout_.CanReference(from.mount, found.Value()->mount));
    }

    // entry의 의존을 보며 to의 참조 방향을 이미 봤는지다(bundle 구성원의 참조를 두 번 진단하지
    // 않는다). 처리기가 Skip한 간선은 보지 않았다.
    bool HasCheckedEdge(const CookProcessor* classifier, const AssetIndexEntry& entry,
                        AssetId to) const noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            if (dependency.asset == to &&
                CookDependencyFollowed(classifier, request_.profile, entry, dependency, true) !=
                    CookDependencyReach::None) {
                return true;
            }
        }

        return false;
    }

    // 마운트마다 `/<마운트>/Localized` 아래 항목을 가른다(Localization 6.5절 "LZ5d2b 구현 규칙").
    // 이미 제외 대상인 항목은 건너뛴다. 경로·언어 폴더 오류는 오류 InvalidPath, 쿠킹하는 언어
    // 폴더가 아닌 판과 원본이 경로 규칙(neverCook·에디터 콘텐츠)으로 빠지는 판은 진단 없이 제외
    // 대상, 원본 없음 InvalidPath·같은 경로 원본 DuplicatePath·타입 다름 TypeMismatch·판 자신이
    // 같은 id DuplicateAssetId(모두 오류 진단과 영어 Log Error 한 줄 — 그 판은 제외 대상)이고,
    // 나머지는 원본 → 판 목록이다. 같은 id 판은 id를 함께 쓰는 다른 항목을 가리지 않도록 제외
    // 집합에 넣지 않는다. 오류: 지정 언어 읽기·폴더 고르기의 오류(설정은 ReadCookSettings가
    // 검증했다), 색인 조회 오류, 할당 실패.
    Result<void> ScanLocalizedVariants() noexcept {
        for (const String& culture : request_.settings->cultures) {
            auto tag = CultureTag::Parse(culture.View());
            if (!tag) {
                return Result<void>::Failure(tag.Error() == ErrorCode::OutOfMemory
                                                 ? tag.Error()
                                                 : ErrorCode::InvalidArgument);
            }

            if (auto pushed = cultures_.TryPushBack(tag.Value()); !pushed) {
                return pushed;
            }
        }

        for (usize index = 0; index < layout_.MountCount(); ++index) {
            const AssetMount mount = AssetMountAt(index);
            if (!layout_.HasMount(mount) || IsDisabledMount(mount)) {
                continue;
            }

            String folder(allocator_);
            const StringView pieces[] = {layout_.MountName(mount), "/", LocalizedCookFolder};
            for (const StringView piece : pieces) {
                if (auto appended = folder.TryAppend(piece); !appended) {
                    return appended;
                }
            }

            Array<const AssetIndexEntry*> entries(allocator_);
            if (auto listed = request_.index->ListUnder(folder.View(), true, entries); !listed) {
                return listed;
            }

            for (const AssetIndexEntry* entry : entries) {
                if (IsNever(*entry)) {
                    continue;
                }

                if (auto judged = JudgeLocalizedVariant(*entry); !judged) {
                    return judged;
                }
            }
        }

        algo::Sort(links_.View(), LocalizedCookLinkLess);
        return error_ != ErrorCode::None ? Result<void>::Failure(error_) : Result<void>::Success();
    }

    // 판 하나를 가른다(ScanLocalizedVariants 주석).
    Result<void> JudgeLocalizedVariant(const AssetIndexEntry& entry) noexcept {
        auto path = ParseLogicalPath(allocator_, entry.path.View(), nullptr);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        const LocalizedAssetPathParts parts = SplitLocalizedAssetPath(path.Value());
        if (parts.kind != LocalizedAssetPathKind::Variant) {
            RejectVariant(entry, AssetDiagnosticCode::InvalidPath, {},
                          parts.kind == LocalizedAssetPathKind::Nested
                              ? StringView("is a localized version of a localized version")
                              : StringView("is not inside a culture folder"));
            return Result<void>::Success();
        }

        const LocalizedCultureFolder verdict = CheckLocalizedAssetCulture(parts.culture);
        if (verdict != LocalizedCultureFolder::Valid) {
            Log::Error(LogCookTargets,
                       "Localized asset {Path} ({Id}) has an invalid culture folder '{Culture}' "
                       "({Verdict})",
                       entry.path.View(), entry.id, parts.culture,
                       LocalizedCultureFolderName(verdict));
            DiagnoseReported(AssetDiagnosticCode::InvalidPath, entry.id, {});
            ExcludeVariant(entry);
            return Result<void>::Success();
        }

        auto staged = IsStagedCulture(parts.culture);
        if (!staged) {
            return Result<void>::Failure(staged.Error());
        }

        if (!staged.Value()) {
            ExcludeVariant(entry);
            return Result<void>::Success();
        }

        auto sourcePath = LocalizedAssetSourcePath(allocator_, path.Value());
        if (!sourcePath) {
            return Result<void>::Failure(sourcePath.Error());
        }

        // FindByPath의 오류는 NotFound·AlreadyExists뿐이다.
        auto source = request_.index->FindByPath(sourcePath.Value());
        if (!source) {
            const bool duplicate = source.Error() == ErrorCode::AlreadyExists;
            RejectVariant(entry,
                          duplicate ? AssetDiagnosticCode::DuplicatePath
                                    : AssetDiagnosticCode::InvalidPath,
                          {},
                          duplicate ? StringView("has several source package files")
                                    : StringView("has no source asset"));
            return Result<void>::Success();
        }

        // 원본이 경로 규칙으로 빠지면 판도 쓰이지 않는다(판 경로는 원본의 neverCook·
        // `/Engine/Editor/` 규칙에 걸리지 않으므로 여기서 가린다). 원본의 EditorOnly 타입은 같은
        // 타입인 판 자신이 이미 제외 대상이다.
        const AssetIndexEntry& original = *source.Value();
        if (IsEngineEditorContentKey(original.key.View()) ||
            AnyMatches(never_.View(), original.key.View())) {
            ExcludeVariant(entry);
            return Result<void>::Success();
        }

        if (original.type != entry.type) {
            RejectVariant(entry, AssetDiagnosticCode::TypeMismatch, original.id,
                          StringView("has a different asset type from its source"));
            return Result<void>::Success();
        }

        // 판을 둘 수 없는 형식이다(LZ5d2c — Prefab·레벨은 원본 id로 다른 자료와 맞물린다).
        if (const CookProcessor* processor = Classifier(entry);
            processor != nullptr && !processor->AcceptsLocalizedVariants()) {
            RejectVariant(entry, AssetDiagnosticCode::LocalizedVariantTypeNotSupported, original.id,
                          StringView("has an asset type that cannot have localized versions"));
            return Result<void>::Success();
        }

        if (entry.duplicateId) {
            RejectVariant(entry, AssetDiagnosticCode::DuplicateAssetId, original.id,
                          StringView("shares its asset id with another package file"));
            return Result<void>::Success();
        }

        // 같은 id 원본은 그 id로 닿을 때 진단된다(짝은 짓지 않는다).
        if (original.duplicateId) {
            return Result<void>::Success();
        }

        return links_.TryPushBack(LocalizedCookLink{original.id, &entry});
    }

    // 쓰지 않을 판이다: 오류 진단·영어 Log Error 한 줄을 남기고 제외 대상으로 둔다.
    void RejectVariant(const AssetIndexEntry& entry, AssetDiagnosticCode code, AssetId related,
                       StringView reason) noexcept {
        DiagnoseReported(code, entry.id, related);
        Log::Error(LogCookTargets, "Localized asset {Path} ({Id}) {Reason}", entry.path.View(),
                   entry.id, reason);
        ExcludeVariant(entry);
    }

    // 판을 제외 대상으로 둔다. 같은 id 판은 id를 함께 쓰는 다른 항목을 가리지 않도록 넣지 않는다
    // (그 id로 닿으면 Follow·AddExisting이 같은 id를 진단한다).
    void ExcludeVariant(const AssetIndexEntry& entry) noexcept {
        if (entry.duplicateId) {
            return;
        }

        auto added = localizedNever_.Add(entry.id);
        Keep(added ? Result<void>::Success() : Result<void>::Failure(added.Error()));
    }

    // 판 언어 폴더를 지정 언어 하나라도 실행 중에 고를 수 있는지다(SelectCultureFolders — LZ5d3과
    // 같은 판정). folder는 Valid 판정을 지난 이름이다. 오류: 태그 읽기·폴더 고르기의 오류.
    Result<bool> IsStagedCulture(StringView folder) const noexcept {
        auto tag = CultureTag::Parse(folder);
        if (!tag) {
            return Result<bool>::Failure(tag.Error());
        }

        const CultureTag folders[] = {tag.Value()};
        for (const CultureTag& culture : cultures_) {
            auto selected = SelectCultureFolders(culture, folders);
            if (!selected) {
                return Result<bool>::Failure(selected.Error());
            }

            if (selected.Value().count != 0) {
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    // 원본 id의 판들을 대상으로 넣는다(UE FRequestCluster::GetLocalizationReferences — 판의 의존도
    // 폐포가 따라간다). 에디터 소스는 판을 넣지 않는다(LZ5d5).
    void EnqueueLocalizedVariants(AssetId source) noexcept {
        usize at = algo::LowerBound(links_.View(), source,
                                    [](const LocalizedCookLink& link, AssetId key) noexcept {
                                        return AssetIdLess(link.source, key);
                                    });
        for (; at < links_.Size() && links_[at].source == source; ++at) {
            Enqueue(*links_[at].variant);
        }
    }

    // entry를 PrimaryAsset으로 표시한다(두 번 표시해도 한 번이다).
    Result<void> MarkPrimary(const AssetIndexEntry& entry) noexcept {
        auto added = primary_.Add(entry.id);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        return added.Value() == InsertOutcome::Inserted ? primaryList_.TryPushBack(&entry)
                                                        : Result<void>::Success();
    }

    // 게임 기능 마운트의 데이터 에셋 `/<기능>/<기능>`을 PrimaryAsset으로 표시한다
    // (Docs/Design/ModularGameplay 6.3절). 전체 쿠킹에서 없거나(같은 경로 파일이 둘이어도)
    // 제외 대상이면 오류 진단과 Log Error 한 줄이다. 부분 쿠킹과 에디터 원천은 표시만 한다.
    // 대상에서 꺼지는 플러그인은 보지 않는다.
    Result<void> MarkGameFeatureData() noexcept {
        const bool full = !source_ && request_.paths.IsEmpty();
        for (usize index = 0; index < layout_.MountCount(); ++index) {
            const AssetMount mount = AssetMountAt(index);
            if (!layout_.IsGameFeature(mount) || IsDisabledMount(mount)) {
                continue;
            }

            const StringView name = layout_.MountName(mount);
            String text(allocator_);
            if (!text.TryAssign(name) || !text.TryAppend(name)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            auto path = layout_.ParsePath(text.View());
            if (!path) {
                return Result<void>::Failure(path.Error());
            }

            // FindByPath의 오류는 NotFound·AlreadyExists뿐이다.
            auto found = request_.index->FindByPath(path.Value());
            if (!found) {
                if (full) {
                    DiagnoseReported(AssetDiagnosticCode::MissingDependency, {}, {},
                                     static_cast<uint32>(index));
                    Log::Error(LogCookTargets, "Game feature mount {Mount} {Reason} {Path}", name,
                               found.Error() == ErrorCode::AlreadyExists
                                   ? StringView("has several package files for its data asset")
                                   : StringView("has no data asset"),
                               text.View());
                }

                continue;
            }

            const AssetIndexEntry& entry = *found.Value();
            if (full && !entry.duplicateId && IsNever(entry)) {
                DiagnoseReported(AssetDiagnosticCode::NeverCookReferenced, entry.id, {},
                                 static_cast<uint32>(index));
                Log::Error(LogCookTargets,
                           "The data asset {Path} of game feature mount {Mount} is excluded by "
                           "neverCook or an editor-only class",
                           entry.path.View(), name);
            }

            if (auto marked = MarkPrimary(entry); !marked) {
                return marked;
            }
        }

        return Result<void>::Success();
    }

    // 처리기가 늘 PrimaryAsset이라고 답한 타입의 항목을 표시한다(CookProcessor::AlwaysPrimary).
    Result<void> MarkAlwaysPrimary() noexcept {
        if (request_.processors == nullptr) {
            return Result<void>::Success();
        }

        Array<TypeId> types(allocator_);
        if (auto listed = request_.processors->AppendAlwaysPrimaryTypes(*request_.profile, types);
            !listed) {
            return listed;
        }

        Array<const AssetIndexEntry*> entries(allocator_);
        for (const TypeId type : types) {
            if (auto listed = request_.index->ListByType(type, request_.types, entries); !listed) {
                return listed;
            }
        }

        for (const AssetIndexEntry* entry : entries) {
            if (auto marked = MarkPrimary(*entry); !marked) {
                return marked;
            }
        }

        return Result<void>::Success();
    }

    // PrimaryAsset 규칙에 맞는 항목, 게임 기능의 데이터 에셋, 늘 PrimaryAsset인 타입의 항목을
    // 모은다(전체·부분 모두 — PrimaryAsset 표시에 쓴다).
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
            if (auto made = MakeMatchers(layout_, allocator_, rule.directories.View(), directories);
                !made) {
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

                if (auto marked = MarkPrimary(*entry); !marked) {
                    return marked;
                }
            }
        }

        if (auto marked = MarkGameFeatureData(); !marked) {
            return marked;
        }

        if (auto marked = MarkAlwaysPrimary(); !marked) {
            return marked;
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
            DiagnoseReported(duplicate ? AssetDiagnosticCode::DuplicatePath
                                       : AssetDiagnosticCode::MissingDependency,
                             expected.Value(), {}, setting);
            Log::Error(LogCookTargets, "Engine required asset {Path} (expected id {Id}) {Reason}",
                       required.path.View(), expected.Value(),
                       duplicate ? StringView("has several package files")
                                 : StringView("is not in the /Engine index"));
            return Result<void>::Success();
        }

        const AssetIndexEntry& entry = *found.Value();
        if (!(entry.id == expected.Value())) {
            DiagnoseReported(AssetDiagnosticCode::MissingDependency, expected.Value(), entry.id,
                             setting);
            Log::Error(LogCookTargets,
                       "Engine required asset {Path} has id {Actual}, expected {Expected}",
                       required.path.View(), entry.id, expected.Value());
            return Result<void>::Success();
        }

        if (entry.duplicateId) {
            DiagnoseReported(AssetDiagnosticCode::DuplicateAssetId, entry.id, {}, setting);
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
            DiagnoseReported(AssetDiagnosticCode::TypeMismatch, entry.id, {}, setting);
            Log::Error(LogCookTargets, "Engine required asset {Path} ({Id}) is not a {Type}",
                       required.path.View(), entry.id, name);
            return Result<void>::Success();
        }

        if (IsNever(entry)) {
            // 프로젝트가 엔진 필수 에셋을 뺄 수 없다(10.4절 결정 2).
            DiagnoseReported(AssetDiagnosticCode::NeverCookReferenced, entry.id, {}, setting);
            Log::Error(LogCookTargets,
                       "Engine required asset {Path} ({Id}) is excluded by neverCook, an "
                       "editor-only class, /Engine/Editor, or the localized version rules",
                       required.path.View(), entry.id);
            return Result<void>::Success();
        }

        Enqueue(entry);
        return Result<void>::Success();
    }

    // Sparks 프로그램이 가리키는 에셋 하나를 뿌리로 더한다. 실패는 오류 진단과 영어 Log Error 한
    // 줄이다(참조한 쪽이 에셋이 아니라서 진단의 asset이 대상 자신이다).
    void AddProgramAsset(AssetId asset) noexcept {
        // FindById의 오류는 NotFound·AlreadyExists뿐이다.
        auto found = request_.index->FindById(asset);
        if (!found) {
            const bool missing = found.Error() == ErrorCode::NotFound;
            DiagnoseReported(missing ? AssetDiagnosticCode::MissingDependency
                                     : AssetDiagnosticCode::DuplicateAssetId,
                             asset);
            Log::Error(LogCookTargets, "The Sparks program uses asset {Id}, which {Reason}", asset,
                       missing ? StringView("is not in the asset index")
                               : StringView("has several package files"));
            return;
        }

        const AssetIndexEntry& entry = *found.Value();
        if (IsNever(entry)) {
            DiagnoseReported(AssetDiagnosticCode::NeverCookReferenced, asset);
            Log::Error(LogCookTargets,
                       "The Sparks program uses asset {Path} ({Id}), which is excluded by "
                       "neverCook, an editor-only class, /Engine/Editor, or the localized version "
                       "rules",
                       entry.path.View(), asset);
            return;
        }

        Enqueue(entry);
    }

    // text가 가리키는 항목을 뿌리로 더한다. 아무것도 가리키지 않으면 alwaysCook은 경고·인자는
    // 오류 InvalidPath, 에셋 경로가 같은 경로 키 파일 둘 이상이면 오류 DuplicatePath다. 제외 대상
    // 항목은 경고 NeverCookReferenced다 — 다만 항목 자신이 에디터 콘텐츠가 아닌 더 넓은 지정(예:
    // `/Engine/`)이 품은 에디터 콘텐츠는 진단 없이 뺀다(10.5절 결정 3). 부분 쿠킹 인자의 제외
    // 대상은 자신은 넣지 않고 역방향 Build만 넓힌다(소스만 고친 뒤의 부분 쿠킹 — 10.5절 결정 3).
    Result<void> AddRoots(StringView text, uint32 setting, bool fromSettings) noexcept {
        PathMatcher matcher(allocator_);
        if (auto made = MakeMatcher(layout_, text, matcher); !made) {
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
                // 디렉터리가 품은 쓰지 않을 언어별 에셋 판도 진단 없이 뺀다(지정 밖 언어 — 오류
                // 판은 ScanLocalizedVariants가 이미 진단했다).
                // 디렉터리가 품은, 대상에서 꺼지는 플러그인의 에셋도 같다.
                const bool quietEntry =
                    matcher.kind == CookPathKind::Directory &&
                    (localizedNever_.Contains(entry->id) || IsDisabledMount(entry->mount));
                if ((editorItem || !IsEngineEditorContentKey(entry->key.View())) && !quietEntry) {
                    // 명시한 에셋이 NeverCook이다 — NeverCook이 이긴다(UE와 같다).
                    Diagnose(AssetDiagnosticCode::NeverCookReferenced, true, entry->id, {},
                             setting);
                }

                if (!fromSettings) {
                    ExpandReverse(*entry);
                }
            } else if (matcher.kind == CookPathKind::Directory && IsRuleRootExcluded(*entry)) {
                // 디렉터리가 품은, 규칙으로는 뿌리가 되지 않는 에셋이다(진단 없음). 부분 쿠킹
                // 인자면 제외 대상처럼 역방향 Build만 넓힌다.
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

    // 소스 모드의 인자 뿌리다(22.4절 3): 에셋 경로만 받고(디렉터리는 InvalidArgument — 준비자
    // Begin은 에셋 하나다), 없음·같은 경로는 게임 부분 쿠킹과 같은 오류 진단이고, EditorOnly
    // 클래스는 오류 NeverCookReferenced다(소스는 그 에셋을 줄 수 없다). 역방향 Build는 넓히지
    // 않는다.
    Result<void> AddSourceRoots(StringView text, uint32 setting) noexcept {
        PathMatcher matcher(allocator_);
        if (auto made = MakeMatcher(layout_, text, matcher); !made) {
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

    // 소스 모드의 id 뿌리다. 색인의 가상 항목도 받는다.
    void AddSourceAsset(AssetId asset) noexcept {
        auto found = request_.index->FindById(asset);
        if (!found) {
            // FindById의 오류는 NotFound·AlreadyExists뿐이다.
            Diagnose(found.Error() == ErrorCode::NotFound ? AssetDiagnosticCode::MissingDependency
                                                          : AssetDiagnosticCode::DuplicateAssetId,
                     false, asset);
        } else if (IsNever(*found.Value())) {
            Diagnose(AssetDiagnosticCode::NeverCookReferenced, false, asset);
        } else if (found.Value()->duplicatePath) {
            // 경로 뿌리와 같다: 같은 경로 파일이 둘 이상이면 어느 것도 고를 수 없다.
            Diagnose(AssetDiagnosticCode::DuplicatePath, false, asset);
        } else {
            Enqueue(*found.Value());
        }
    }

    // text가 가리키는 항목을 entries에 모은다. 같은 경로 파일 둘 이상이면 오류 DuplicatePath,
    // 아무것도 없으면 InvalidPath(fromSettings면 경고)를 남기고 entries는 빈다.
    Result<void> ListRootEntries(StringView text, const PathMatcher& matcher, uint32 setting,
                                 Array<const AssetIndexEntry*>& entries,
                                 bool fromSettings) noexcept {
        if (matcher.kind == CookPathKind::Asset) {
            auto path = layout_.ParsePath(text);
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

    // PrimaryAsset 규칙으로만 닿은 뿌리다(NeverCook이거나 IsRuleRootExcluded면 진단 없이 뺀다).
    void AddRoot(const AssetIndexEntry& entry) noexcept {
        if (entry.duplicateId) {
            Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, entry.id);
        } else if (!IsNever(entry) && !IsRuleRootExcluded(entry)) {
            Enqueue(entry);
        }
    }

    // 디렉터리·PrimaryAsset 규칙으로 닿은 entry를 뿌리로 넣지 않는지다(10.2절 "IG1c1 개정"과 "HL2
    // 개정"). 하나라도 맞으면 참이다:
    // - entry의 처리기가 규칙으로는 뿌리가 되지 않는다고 답한다(CookProcessor::CanBeRuleRoot).
    // - ImportOwner 소유자의 처리기가 entry 간선을 Skip이나 Through로 답한다(예: 모바일의 HQ
    //   라이트맵 텍스처).
    // - 도구가 원본 없이 만든 소유자가 entry를 가리키지 않는다(다시 구우면서 버린 에셋).
    // 처리기 테이블이 없으면 거짓이다. 소유자가 없거나, 색인에 없거나, 같은 id가 둘이면 소유자로는
    // 판정하지 않는다.
    bool IsRuleRootExcluded(const AssetIndexEntry& entry) noexcept {
        if (request_.processors == nullptr) {
            return false;
        }

        const CookProcessor* own = Classifier(entry);
        if (own != nullptr && !own->CanBeRuleRoot()) {
            return true;
        }

        for (const PackageDependencyEntry& ownerDependency : entry.dependencies) {
            if (ownerDependency.kind != PackageDependencyKind::ImportOwner ||
                ownerDependency.asset == entry.id) {
                continue;
            }

            // FindById의 오류는 NotFound·AlreadyExists뿐이다(둘 다 판정하지 않는다).
            auto owner = request_.index->FindById(ownerDependency.asset);
            if (!owner) {
                continue;
            }

            const OwnerEdges* edges = EdgesOf(*owner.Value());
            if (edges == nullptr) {
                continue;
            }

            const bool* dropped = edges->dropped.Find(entry.id);
            if (dropped != nullptr ? *dropped : owner.Value()->importRecord.generated) {
                return true;
            }
        }

        return false;
    }

    // 소유자 하나의 Hard·Soft 간선이다. 값은 처리기가 Skip이나 Through로 답한 간선이 있는지다.
    struct OwnerEdges {
        explicit OwnerEdges(Allocator& allocator) noexcept : dropped(allocator) {
        }

        HashMap<AssetId, bool, SeededHash<AssetId>> dropped;
    };

    // owner의 간선 표다. 출력이 수십만 개인 소유자도 있어 소유자마다 한 번만 만든다. 할당 실패는
    // 남기고 null이다.
    const OwnerEdges* EdgesOf(const AssetIndexEntry& owner) noexcept {
        if (const uint32* known = ownerNumbers_.Find(owner.id)) {
            return &ownerEdges_[*known];
        }

        OwnerEdges edges(allocator_);
        const CookProcessor* classifier = Classifier(owner);
        for (const PackageDependencyEntry& edge : owner.dependencies) {
            if (edge.kind != PackageDependencyKind::Hard &&
                edge.kind != PackageDependencyKind::Soft) {
                continue;
            }

            const CookDependencyRule rule =
                classifier != nullptr
                    ? classifier->ClassifyCookDependency(owner, *request_.profile, edge)
                    : CookDependencyRule::Default;
            const bool dropped =
                rule == CookDependencyRule::Skip || rule == CookDependencyRule::Through;
            if (bool* known = edges.dropped.Find(edge.asset)) {
                *known = *known || dropped;
            } else if (auto inserted = edges.dropped.Insert(edge.asset, dropped); !inserted) {
                Keep(Result<void>::Failure(inserted.Error()));
                return nullptr;
            }
        }

        const uint32 number = static_cast<uint32>(ownerEdges_.Size());
        if (auto pushed = ownerEdges_.TryPushBack(Move(edges)); !pushed) {
            Keep(pushed);
            return nullptr;
        }

        if (auto inserted = ownerNumbers_.Insert(owner.id, number); !inserted) {
            Keep(Result<void>::Failure(inserted.Error()));
            return nullptr;
        }

        return &ownerEdges_[number];
    }

    // 고유 항목(같은 id 없음)만 들어온다 — 대상 처리가 항목을 다시 찾지 않는다.
    void Enqueue(const AssetIndexEntry& entry) noexcept {
        auto added = visited_.Add(entry.id);
        if (!added) {
            Keep(Result<void>::Failure(added.Error()));
        } else if (added.Value() == InsertOutcome::Inserted) {
            Keep(queue_.TryPushBack(&entry));
            Keep(walk_.TryPushBack(WalkStep{&entry, true}));
        }
    }

    // entry를 거쳐 간다(CookDependencyRule::Through). 이미 대상이면 할 일이 없다. 뒤에 다른 간선이
    // 걸면 Enqueue가 대상으로 올린다.
    void PassThrough(const AssetIndexEntry& entry) noexcept {
        if (!visited_.Contains(entry.id)) {
            Keep(walk_.TryPushBack(WalkStep{&entry, false}));
        }
    }

    // 의존 하나다. Soft가 아니면 없거나 NeverCook일 때 오류다(bundle 구성원은 Hard로 준다).
    // FindById의 오류는 NotFound·AlreadyExists뿐이다. isThrough면 대상으로 삼지 않고 거쳐 간다.
    // Build로 거쳐 가는 에셋은 쿠킹에서 빠지는 타입이어도 된다(내용이 from에 펼쳐진다).
    void Follow(AssetId from, AssetId to, PackageDependencyKind kind,
                bool isThrough = false) noexcept {
        const bool hardLike = kind != PackageDependencyKind::Soft;
        auto found = request_.index->FindById(to);
        if (!found) {
            if (found.Error() == ErrorCode::NotFound) {
                Diagnose(AssetDiagnosticCode::MissingDependency, !hardLike, from, to);
            } else {
                Diagnose(AssetDiagnosticCode::DuplicateAssetId, false, from, to);
            }
        } else if (isThrough && kind == PackageDependencyKind::Build) {
            PassThrough(*found.Value());
        } else if (IsNever(*found.Value())) {
            if (hardLike) {
                Diagnose(AssetDiagnosticCode::NeverCookReferenced, false, from, to);
            } else {
                auto added = excluded_.Add(to);
                Keep(added ? Result<void>::Success() : Result<void>::Failure(added.Error()));
            }
        } else if (isThrough) {
            PassThrough(*found.Value());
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

    // entry가 선언한 파생 에셋 하나다(24.5절). 풀린 것은 Hard처럼 따라가고(이 프로파일이 쿠킹하지
    // 않는 생성기의 것은 빼고), 풀리지 않은 것은 프로파일과 무관하게 entry의 오류다. 원본을
    // 원본의 문제는 파생 항목이 진단하고(CheckDerivedSource), 여기서는 어느 패키지의 선언인지를
    // 로그로 남긴다.
    void FollowDerived(const AssetIndexEntry& entry, const DerivedAssetEdge& edge) noexcept {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        StringView reason;
        switch (edge.problem) {
        case DerivedAssetProblem::None:
            break;
        case DerivedAssetProblem::InvalidTag:
            code = AssetDiagnosticCode::CorruptPackage;
            reason = "is malformed";
            break;
        case DerivedAssetProblem::RejectedValue:
            code = AssetDiagnosticCode::CorruptPackage;
            reason = "has a value that its generator rejects";
            break;
        case DerivedAssetProblem::UnknownGenerator:
            code = AssetDiagnosticCode::UnsupportedVersion;
            reason = "names a generator that is not registered";
            break;
        case DerivedAssetProblem::IdCollision:
            code = AssetDiagnosticCode::DuplicateAssetId;
            reason = "has the id of a package on disk";
            break;
        }

        if (code != AssetDiagnosticCode::None) {
            DiagnoseReported(code, entry.id, edge.derived);
            Log::Error(LogCookTargets,
                       "The derived asset declaration {Tag} of {Path} ({Id}) {Reason}",
                       edge.tag.View(), entry.path.View(), entry.id, reason);
            return;
        }

        // 원본의 마운트가 꺼졌거나 entry가 볼 수 없으면 만들지 않는다.
        if (!CheckReference(entry, edge.derived)) {
            return;
        }

        if (!CookDerivedEdges(*request_.index, request_.processors, request_.profile)
                 .Follows(edge)) {
            return;
        }

        Follow(entry.id, edge.derived, PackageDependencyKind::Hard);
        const DerivedAssetRecipe& recipe = *request_.index->FindDerivedRecipe(edge.derived);
        auto source = request_.index->FindById(recipe.source);
        auto derived = request_.index->FindById(edge.derived);
        const bool dependsOnSource = derived && HasDependency(*derived.Value(), recipe.source);
        if (!source || (dependsOnSource && IsNever(*source.Value()))) {
            Log::Error(LogCookTargets,
                       "The derived asset {Id} (generator {Generator}) declared by {Path} cannot "
                       "be cooked because its source {Source} {Reason}",
                       edge.derived, recipe.generator.View(), entry.path.View(), recipe.source,
                       source ? StringView("is never cooked")
                              : StringView("is missing or shares its id"));
        }
    }

    static bool HasDependency(const AssetIndexEntry& entry, AssetId asset) noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            if (dependency.asset == asset) {
                return true;
            }
        }

        return false;
    }

    // entry가 원본을 의존으로 내지 않는 파생 에셋이면 원본이 있는지 본다. 의존으로 내면 그 간선이
    // 진단한다. 쿠킹하지 않는 원본도 열어서 만들므로 있기만 하면 된다.
    void CheckDerivedSource(const AssetIndexEntry& entry) noexcept {
        const DerivedAssetRecipe* recipe = request_.index->FindDerivedRecipe(entry.id);
        if (recipe == nullptr || HasDependency(entry, recipe->source)) {
            return;
        }

        if (auto source = request_.index->FindById(recipe->source); !source) {
            Diagnose(source.Error() == ErrorCode::NotFound ? AssetDiagnosticCode::MissingDependency
                                                           : AssetDiagnosticCode::DuplicateAssetId,
                     false, entry.id, recipe->source);
        }
    }

    void Process(const WalkStep& step) noexcept {
        // walk_가 자라면 step의 자리가 옮겨진다.
        const AssetIndexEntry& entry = *step.entry;
        const bool isTarget = step.isTarget;
        FollowDependencies(entry);
        if (isTarget) {
            ProcessTarget(entry);
        }
    }

    // entry의 의존을 따라간다. 거쳐 간 에셋이 뒤에 대상이 되어도 한 번만 한다.
    void FollowDependencies(const AssetIndexEntry& entry) noexcept {
        const AssetId id = entry.id;
        auto first = followed_.Add(id);
        if (!first) {
            Keep(Result<void>::Failure(first.Error()));
            return;
        }

        if (first.Value() != InsertOutcome::Inserted) {
            return;
        }

        CheckDerivedSource(entry);

        // 소스는 Soft를 따라가지 않는다(로더가 Soft 대상을 로드하지 않는다 — 22.4절 3). 처리기가
        // Follow로 답한 Soft는 소스에서도 따라간다.
        const bool soft = !source_ && request_.settings->cookSoftReferences;
        const CookProcessor* classifier = Classifier(entry);
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            // 참조 방향은 따라가지 않는 Soft도 본다(실행 중에 로드하지 못한다 — 4.8절 5). Skip한
            // 간선은 쿠킹 결과가 쓰지 않으므로 보지 않는다.
            if (CookDependencyFollowed(classifier, request_.profile, entry, dependency, true) !=
                    CookDependencyReach::None &&
                !CheckReference(entry, dependency.asset)) {
                continue;
            }

            // Skip한 간선은 진단·excluded 없이 빠진다(다른 대상이 걸면 그 간선으로 대상이 된다).
            const CookDependencyReach reach = CookDependencyFollowed(
                classifier, request_.profile, entry, dependency, soft, request_.index);
            if (reach != CookDependencyReach::None) {
                Follow(id, dependency.asset, dependency.kind,
                       reach == CookDependencyReach::Through);
            }
        }

        if (classifier != nullptr) {
            FollowAdded(*classifier, entry);
        }

        for (const DerivedAssetEdge& edge : request_.index->DerivedAssetsOf(id)) {
            FollowDerived(entry, edge);
        }
    }

    // 대상에만 있는 일이다: bundle 구성원과 언어별 판.
    void ProcessTarget(const AssetIndexEntry& entry) noexcept {
        const AssetId id = entry.id;
        if (primary_.Contains(id)) {
            const CookProcessor* classifier = Classifier(entry);
            for (const PackageTag& tag : entry.tags) {
                if (!IsCookBundleTag(tag)) {
                    continue;
                }

                const AssetId member = CookBundleTagMember(tag);
                if (member.IsNull()) {
                    Diagnose(AssetDiagnosticCode::CorruptPackage, false, id);
                } else if (HasCheckedEdge(classifier, entry, member)
                               ? CanFollow(entry, member)
                               : CheckReference(entry, member)) {
                    Follow(id, member, PackageDependencyKind::Hard);
                }
            }
        }

        if (!source_) {
            EnqueueLocalizedVariants(id);
        }
    }

    // 처리기가 entry에 더하는 Hard 의존을 따라가고 기억한다(Finish가 대상에 나눠 준다).
    void FollowAdded(const CookProcessor& processor, const AssetIndexEntry& entry) noexcept {
        Array<AssetId> assets(allocator_);
        if (auto collected = CollectAddedCookDependencies(*request_.processors, processor, entry,
                                                          *request_.index, assets);
            !collected) {
            Keep(collected);
            return;
        }

        for (const AssetId asset : assets) {
            Follow(entry.id, asset, PackageDependencyKind::Hard);
            Keep(added_.TryPushBack(AddedEdge{entry.id, asset}));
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
            } else if (found.Value()->derived) {
                // 뿌리로 넣으면 쿠킹하지 않는 레벨의 낡은 선언이 매니페스트에 남는다(24.5절).
                Keep(existingDerived_.TryPushBack(entry.asset));
            } else if (IsNever(*found.Value())) {
                Keep(out_.removed.TryPushBack(entry.asset));
            } else {
                Enqueue(*found.Value());
            }
        }
    }

    // 걷기가 끝난 뒤 어느 대상의 선언으로도 닿지 않은 기존 파생 항목을 사라진 항목으로 둔다.
    void RemoveUndeclaredDerived() noexcept {
        for (AssetId asset : existingDerived_) {
            if (!visited_.Contains(asset)) {
                Keep(out_.removed.TryPushBack(asset));
            }
        }

        // IsRemoved가 이분 탐색한다.
        algo::Sort(out_.removed.View(), AssetIdLess);
    }

    // 이번에 다시 쿠킹하지 않는 남은 기존 항목(대상도 사라진 항목도 아님 — 같은 id 항목)이 사라진
    // 항목을 Hard로 의존하면 오류다. 대상의 의존은 옛 매니페스트가 아니라 색인으로 이미
    // 보았다(Follow).
    void CheckExisting() noexcept {
        const CookedManifest& existing = *request_.existing;
        bool programs = false;
        for (const CookedManifestArtifact& artifact : existing.artifacts) {
            programs = programs || artifact.kind == CookArtifactKind::ScriptProgram;
        }

        if (programs && request_.keepsScriptPrograms && !out_.removed.IsEmpty()) {
            Log::Error(LogCookTargets,
                       "This partial cook would keep the Sparks program of the previous cook, but "
                       "{Count} assets are gone since then (the first is {Id}). Give the Sparks "
                       "program again (--sparks-program)",
                       static_cast<uint64>(out_.removed.Size()), out_.removed[0]);
            DiagnoseReported(AssetDiagnosticCode::IncompatibleCook, out_.removed[0]);
        }

        // Sparks 클래스를 고른 에셋은 프로그램 없이 쿠킹할 수 없다(키에 클래스 코드가 들고, 모르는
        // 클래스의 값은 읽지 못한다). 처리기의 알기 어려운 실패 대신 여기서 알린다.
        if (programs && request_.keepsScriptPrograms) {
            const AssetIndexEntry* first = nullptr;
            uint64 count = 0;
            for (const AssetIndexEntry* entry : queue_) {
                if (ChoosesScriptClass(*entry)) {
                    first = first == nullptr || AssetIdLess(entry->id, first->id) ? entry : first;
                    ++count;
                }
            }

            if (first != nullptr) {
                Log::Error(LogCookTargets,
                           "This partial cook has no Sparks program, but {Count} assets to cook "
                           "choose Sparks classes (the first is {Path}). Give the Sparks program "
                           "again (--sparks-program)",
                           count, first->path.View());
                DiagnoseReported(AssetDiagnosticCode::IncompatibleCook, first->id);
            }
        }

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

        // 더한 간선도 대상과 같은 순서로 둔다(대상마다의 간선이 이어진다).
        algo::Sort(added_.View(), [](const AddedEdge& left, const AddedEdge& right) noexcept {
            return left.from == right.from ? AssetIdLess(left.to, right.to)
                                           : AssetIdLess(left.from, right.from);
        });
        usize edge = 0;
        for (const AssetIndexEntry* entry : queue_) {
            CookTarget target(allocator_);
            target.id = entry->id;
            // 거쳐 가기만 한 에셋의 간선은 받을 대상이 없다.
            while (edge < added_.Size() && AssetIdLess(added_[edge].from, entry->id)) {
                ++edge;
            }

            for (; edge < added_.Size() && added_[edge].from == entry->id; ++edge) {
                if (auto pushed = target.added.TryPushBack(added_[edge].to); !pushed) {
                    return pushed;
                }
            }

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
    const ProjectLayout& layout_;
    CookTargetSet& out_;
    // 에디터 소스 모드인지다(22.4절 3).
    bool source_ = false;
    Array<PathMatcher> never_;
    AssetIdSet primary_;
    Array<const AssetIndexEntry*> primaryList_;
    AssetIdSet visited_;
    AssetIdSet excluded_;
    // 대상이다.
    Array<const AssetIndexEntry*> queue_;
    // 의존을 따라갈 에셋이다(대상과 거쳐 가는 에셋 — 닿은 순서).
    Array<WalkStep> walk_;
    // 의존을 이미 따라간 에셋이다.
    AssetIdSet followed_;
    // 역방향 Build를 넓힐 에셋이다(인자 뿌리와 역방향으로 더한 에셋).
    AssetIdSet reversed_;
    Array<const AssetIndexEntry*> reverseQueue_;
    // 쿠킹할 언어(CookSettings::cultures를 읽은 태그)다.
    Array<CultureTag> cultures_;
    // 쓰지 않을 언어별 에셋 판이다(지정 밖 언어·경로 오류·원본 오류 — 제외 대상).
    AssetIdSet localizedNever_;
    // 원본 → 판(LocalizedCookLinkLess 순)이다.
    Array<LocalizedCookLink> links_;
    // 처리기가 더한 Hard 간선이다.
    struct AddedEdge {
        AssetId from{};
        AssetId to{};
    };
    Array<AddedEdge> added_;
    // 기존 매니페스트에 있는 가상 항목이다.
    Array<AssetId> existingDerived_;
    // 간선 표를 만든 소유자와 그 번호다.
    Array<OwnerEdges> ownerEdges_;
    HashMap<AssetId, uint32, SeededHash<AssetId>> ownerNumbers_;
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
    : allocator_(&allocator), alwaysTypes_(allocator), ruleTypes_(allocator), ruleEnds_(allocator),
      keys_(allocator), kinds_(allocator), featureKeys_(allocator) {
}

Result<void> CookPrimaryAssetJudge::Initialize(const ProjectLayout& layout, TypeRegistry& types,
                                               const CookSettings& settings,
                                               const CookProcessorTable* processors,
                                               const TargetProfile* profile) noexcept {
    if (ready_ || (processors == nullptr) != (profile == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> built = processors != nullptr
                             ? processors->AppendAlwaysPrimaryTypes(*profile, alwaysTypes_)
                             : Result<void>::Success();
    for (const PrimaryAssetRule& rule : settings.primaryAssets) {
        if (!built) {
            break;
        }

        auto wanted = AcquireRuleType(types, rule.type.View());
        if (!wanted) {
            built = Result<void>::Failure(wanted.Error());
            break;
        }

        built = ruleTypes_.TryPushBack(wanted.Value());
        for (usize at = 0; built && at < rule.directories.Size(); ++at) {
            PathMatcher matcher(*allocator_);
            built = MakeMatcher(layout, rule.directories[at].View(), matcher);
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

    for (usize index = 0; built && index < layout.MountCount(); ++index) {
        const AssetMount mount = AssetMountAt(index);
        if (!layout.IsGameFeature(mount)) {
            continue;
        }

        String key(*allocator_);
        built = MakeFeatureDataKey(layout, mount, key);
        if (built) {
            built = featureKeys_.TryPushBack(Move(key));
        }
    }

    if (!built) {
        alwaysTypes_.Clear();
        ruleTypes_.Clear();
        ruleEnds_.Clear();
        keys_.Clear();
        kinds_.Clear();
        featureKeys_.Clear();
        return built;
    }

    types_ = &types;
    ready_ = true;
    return Result<void>::Success();
}

Result<bool> CookPrimaryAssetJudge::IsOfType(const AssetIndexEntry& entry,
                                             TypeId type) const noexcept {
    if (entry.type == type) {
        return Result<bool>::Success(true);
    }

    if (entry.type == TypeId{}) {
        return Result<bool>::Success(false);
    }

    auto derived = types_->IsA(entry.type, type);
    if (!derived &&
        (derived.Error() == ErrorCode::NotFound || derived.Error() == ErrorCode::TypeMismatch)) {
        return Result<bool>::Success(false);
    }

    return derived;
}

Result<bool> CookPrimaryAssetJudge::Judge(const AssetIndexEntry& entry) const noexcept {
    if (!ready_) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    for (const String& key : featureKeys_) {
        if (entry.key.View() == key.View()) {
            return Result<bool>::Success(true);
        }
    }

    for (const TypeId type : alwaysTypes_) {
        auto typed = IsOfType(entry, type);
        if (!typed || typed.Value()) {
            return typed;
        }
    }

    usize begin = 0;
    for (usize rule = 0; rule < ruleTypes_.Size(); ++rule) {
        const usize end = ruleEnds_[rule];
        auto typed = IsOfType(entry, ruleTypes_[rule]);
        if (!typed) {
            return typed;
        }

        for (usize at = begin; typed.Value() && at < end; ++at) {
            if (CookPathKeyMatches(kinds_[at], keys_[at].View(), entry.key.View())) {
                return Result<bool>::Success(true);
            }
        }

        begin = end;
    }

    return Result<bool>::Success(false);
}

Result<bool> IsCookPrimaryAsset(Allocator& scratch, const ProjectLayout& layout,
                                TypeRegistry& types, const CookSettings& settings,
                                const AssetIndexEntry& entry, const CookProcessorTable* processors,
                                const TargetProfile* profile) noexcept {
    // 대상 계산(MarkPrimaryAssets)처럼 모든 규칙의 타입·디렉터리를 본다 — 앞 규칙이 맞아도 뒤
    // 규칙의 설정 위반은 오류다(같은 설정에 같은 오류).
    CookPrimaryAssetJudge judge(scratch);
    if (auto ready = judge.Initialize(layout, types, settings, processors, profile); !ready) {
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

    // 소스는 인자만 뿌리이고 재사용은 PlanCookReuse다(22.4절 3).
    if (request.mode == CookTargetMode::EditorSource &&
        ((request.paths.IsEmpty() && request.assets.IsEmpty()) || request.existing != nullptr ||
         !request.programAssets.IsEmpty())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (request.mode == CookTargetMode::Game && !request.assets.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (request.mode != CookTargetMode::Game && request.mode != CookTargetMode::EditorSource) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 의존 판정은 처리기 테이블과 프로파일을 함께 준다(10.2절 "IG1c1 개정").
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

Result<void> CollectAddedCookDependencies(const CookProcessorTable& processors,
                                          const CookProcessor& processor,
                                          const AssetIndexEntry& entry, const AssetIndex& index,
                                          Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto appended = processor.AppendCookDependencies(entry, out); !appended) {
        return appended;
    }

    if (auto appended = processor.AppendIndexedCookDependencies(entry, index, out); !appended) {
        return appended;
    }

    if (auto appended = processors.AppendScriptClassAssets(entry, out); !appended) {
        return appended;
    }

    algo::Sort(out.View(),
               [](AssetId left, AssetId right) noexcept { return AssetIdLess(left, right); });
    usize kept = 0;
    for (usize at = 0; at < out.Size(); ++at) {
        const AssetId asset = out[at];
        bool skip = asset.IsNull() || asset == entry.id || (kept > 0 && out[kept - 1] == asset);
        for (const PackageDependencyEntry& saved : entry.dependencies) {
            skip = skip || (saved.kind == PackageDependencyKind::Hard && saved.asset == asset);
        }

        if (!skip) {
            out[kept++] = asset;
        }
    }

    // 줄이기는 실패하지 않는다.
    return out.TryResize(kept);
}

CookDependencyReach CookDependencyFollowed(const CookProcessor* classifier,
                                           const TargetProfile* profile,
                                           const AssetIndexEntry& entry,
                                           const PackageDependencyEntry& dependency,
                                           bool followSoft, const AssetIndex* index) noexcept {
    if (dependency.kind == PackageDependencyKind::Build) {
        if (classifier == nullptr || profile == nullptr || index == nullptr) {
            return CookDependencyReach::None;
        }

        // FindById의 오류는 NotFound·AlreadyExists뿐이다(내용을 읽는 처리기가 진단한다).
        auto target = index->FindById(dependency.asset);
        if (!target) {
            return CookDependencyReach::None;
        }

        const CookDependencyRule rule =
            classifier->ClassifyBuildDependency(entry, *profile, *target.Value());
        if (rule == CookDependencyRule::Through) {
            return CookDependencyReach::Through;
        }

        return rule == CookDependencyRule::Follow ? CookDependencyReach::Target
                                                  : CookDependencyReach::None;
    }

    const bool hard = dependency.kind == PackageDependencyKind::Hard;
    if (!hard && dependency.kind != PackageDependencyKind::Soft) {
        return CookDependencyReach::None;
    }

    const CookDependencyRule rule =
        classifier != nullptr && profile != nullptr
            ? classifier->ClassifyCookDependency(entry, *profile, dependency)
            : CookDependencyRule::Default;
    if (rule == CookDependencyRule::Skip) {
        return CookDependencyReach::None;
    }

    if (rule == CookDependencyRule::Through) {
        return CookDependencyReach::Through;
    }

    return hard || followSoft || rule == CookDependencyRule::Follow ? CookDependencyReach::Target
                                                                    : CookDependencyReach::None;
}

} // namespace rocks
