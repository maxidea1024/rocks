#include "AssetAdvancedCopyPlan.h"

#include "../AssetBrowserLog.h"
#include "../AssetBrowserWritablePath.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>

// Asset Browser Advanced Copy Here의 계획이다(Docs/Design/RocksStrata 36장 36.3절 23).
namespace rocks::editor {

namespace {

// 계획이 보는 의존 종류다(UE GetDependencies의 Package 의존 — Build·ImportOwner는 뺀다).
bool IsAdvancedCopyDependencyKind(PackageDependencyKind kind) noexcept {
    return kind == PackageDependencyKind::Hard || kind == PackageDependencyKind::Soft ||
           kind == PackageDependencyKind::EditorOnly;
}

struct AdvancedCopyIdHash {
    uint64 operator()(const AssetId& id) const noexcept {
        return Hash<Guid>{}(id.value);
    }
};

using AdvancedCopyRowMap = HashMap<AssetId, uint32, AdvancedCopyIdHash>;

// 의존 깊이 우선 걷기의 한 칸이다(행과 다음에 볼 의존 번호).
struct AdvancedCopyWalkStep {
    uint32 row = 0;
    usize next = 0;
};

// path를 '/'로 나눈 구성 요소다(앞 '/'는 건너뛴다).
Result<void> SplitAdvancedCopyComponents(StringView path, Array<StringView>& out) noexcept {
    out.Clear();
    usize start = 0;
    const usize count = path.ByteCount();
    for (usize at = 0; at <= count; ++at) {
        if (at != count && path.Data()[at] != '/') {
            continue;
        }

        if (at > start) {
            if (auto pushed = out.TryPushBack(path.SliceBytes(start, at - start)); !pushed) {
                return pushed;
            }
        }

        start = at + 1;
    }

    return Result<void>::Success();
}

char FoldAdvancedCopyAscii(char symbol) noexcept {
    return symbol >= 'A' && symbol <= 'Z' ? static_cast<char>(symbol - 'A' + 'a') : symbol;
}

// text의 at에서 find가 ASCII 대소문자 무시로 맞는지다.
bool MatchesAdvancedCopyAt(StringView text, usize at, StringView find) noexcept {
    if (text.ByteCount() - at < find.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < find.ByteCount(); ++index) {
        if (FoldAdvancedCopyAscii(text.Data()[at + index]) !=
            FoldAdvancedCopyAscii(find.Data()[index])) {
            return false;
        }
    }

    return true;
}

// 계획을 만드는 동안의 상태다(색인·행·id 표).
class AdvancedCopyPlanBuilder {
public:
    AdvancedCopyPlanBuilder(Allocator& allocator, const AssetIndex& index,
                            Array<AssetAdvancedCopyRow>& rows, Array<uint32>& roots) noexcept
        : allocator_(allocator), index_(index), rows_(rows), roots_(roots), byId_(allocator),
          rootKeys_(allocator), rowRoot_(allocator), rootComponents_(allocator),
          keyComponents_(allocator), textComponents_(allocator) {
    }

    // input 하나의 맨 위 행을 만든다.
    Result<void> AddInput(StringView input) noexcept {
        auto parsed = ParseLogicalPath(allocator_, input);
        if (!parsed) {
            Log::Warning(LogAssetBrowser,
                         "The Advanced Copy source '{Path}' is not a logical path ({Error})", input,
                         ErrorCodeName(parsed.Error()));
            return Result<void>::Failure(parsed.Error());
        }

        const LogicalPath& path = parsed.Value();
        auto found = index_.FindByPath(path);
        if (found) {
            // 에셋 입력: 뿌리는 에셋 경로 자체다(UE SetPackageThatInitiatedCopy).
            auto root = PushRoot(path.Key());
            if (!root) {
                return Result<void>::Failure(root.Error());
            }

            return AddTopRow(*found.Value(), root.Value());
        }

        if (found.Error() == ErrorCode::AlreadyExists) {
            Log::Warning(LogAssetBrowser,
                         "The Advanced Copy source '{Path}' has more than one package with the "
                         "same path; it is skipped",
                         path.Text());
            return Result<void>::Success();
        }

        if (found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }

        // 폴더 입력: 뿌리는 그 부모다. 그 아래 에셋 전부(경로 키 순 — UE GetAssetsByPath 재귀)다.
        const StringView key = path.Key();
        usize cut = key.ByteCount();
        while (cut > 0 && key.Data()[cut - 1] != '/') {
            --cut;
        }

        auto root = PushRoot(key.SliceBytes(0, cut > 0 ? cut - 1 : 0));
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        Array<const AssetIndexEntry*> entries(allocator_);
        if (auto listed = index_.ListUnder(path.Text(), true, entries); !listed) {
            return listed;
        }

        for (const AssetIndexEntry* entry : entries) {
            if (auto added = AddTopRow(*entry, root.Value()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 맨 위 행마다 의존을 깊이 우선으로 단다(UE RecursiveGetDependenciesAdvanced).
    Result<void> AddDependencies() noexcept {
        Array<AdvancedCopyWalkStep> stack(allocator_);
        const usize topCount = roots_.Size();
        for (usize top = 0; top < topCount; ++top) {
            stack.Clear();
            if (auto pushed = stack.TryPushBack({roots_[top], 0}); !pushed) {
                return pushed;
            }

            while (!stack.IsEmpty()) {
                AdvancedCopyWalkStep& step = stack[stack.Size() - 1];
                auto entry = index_.FindById(rows_[step.row].id);
                if (!entry) {
                    // 맨 위 행·단 행은 색인에서 찾은 것이다(Build 동안 색인은 바뀌지 않는다).
                    return Result<void>::Failure(entry.Error());
                }

                const Array<PackageDependencyEntry>& dependencies = entry.Value()->dependencies;
                if (step.next >= dependencies.Size()) {
                    (void)stack.TryPopBack();
                    continue;
                }

                const PackageDependencyEntry& dependency = dependencies[step.next++];
                const uint32 parent = step.row;
                if (!IsAdvancedCopyDependencyKind(dependency.kind) ||
                    byId_.Contains(dependency.asset)) {
                    continue;
                }

                auto child = index_.FindById(dependency.asset);
                if (!child) {
                    if (child.Error() == ErrorCode::AlreadyExists) {
                        Log::Warning(LogAssetBrowser,
                                     "A dependency of '{Path}' has more than one package with "
                                     "the same id; it is skipped",
                                     rows_[parent].source.View());
                        continue;
                    }

                    if (child.Error() == ErrorCode::NotFound) {
                        // 색인에 없는 의존(missing)은 행이 없다(UE 기본 거름).
                        continue;
                    }

                    return Result<void>::Failure(child.Error());
                }

                auto made = AddRow(*child.Value(), rowRoot_[parent], parent);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                if (made.Value() == AssetAdvancedCopyNoParent) {
                    continue;
                }

                if (auto pushed = stack.TryPushBack({made.Value(), 0}); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 자식 행을 원본 경로 순으로 둔다.
    void SortChildren() noexcept {
        Array<AssetAdvancedCopyRow>& rows = rows_;
        for (AssetAdvancedCopyRow& row : rows) {
            row.children.Sort([&rows](uint32 left, uint32 right) noexcept {
                return StringView::CompareBytes(rows[left].source.View(),
                                                rows[right].source.View()) < 0;
            });
        }
    }

private:
    // 뿌리 키를 더하고 그 번호다.
    Result<uint32> PushRoot(StringView key) noexcept {
        String copy(allocator_);
        if (auto assigned = copy.TryAssign(key); !assigned) {
            return Result<uint32>::Failure(assigned.Error());
        }

        if (auto pushed = rootKeys_.TryPushBack(Move(copy)); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(rootKeys_.Size() - 1));
    }

    Result<void> AddTopRow(const AssetIndexEntry& entry, uint32 root) noexcept {
        if (byId_.Contains(entry.id)) {
            return Result<void>::Success();
        }

        auto made = AddRow(entry, root, AssetAdvancedCopyNoParent);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (made.Value() == AssetAdvancedCopyNoParent) {
            return Result<void>::Success();
        }

        rows_[made.Value()].checked = true;
        return roots_.TryPushBack(made.Value());
    }

    // entry의 행을 만든다(걸러지면 AssetAdvancedCopyNoParent).
    Result<uint32> AddRow(const AssetIndexEntry& entry, uint32 root, uint32 parent) noexcept {
        // 기본 거름(UE UAdvancedCopyCustomization): 엔진 콘텐츠, 레벨, 같은 id·경로가 여럿인 항목.
        if (!IsEditableContentMount(index_.Layout(), entry.mount) ||
            entry.type == GeneratedType<LevelAsset>::Id()) {
            return Result<uint32>::Success(AssetAdvancedCopyNoParent);
        }

        if (entry.duplicateId || entry.duplicatePath) {
            Log::Warning(LogAssetBrowser,
                         "The Advanced Copy skips '{Path}' because another package has the same "
                         "id or path",
                         entry.path.View());
            return Result<uint32>::Success(AssetAdvancedCopyNoParent);
        }

        AssetAdvancedCopyRow row(allocator_);
        row.id = entry.id;
        row.parent = parent;
        if (auto assigned = row.source.TryAssign(entry.path.View()); !assigned) {
            return Result<uint32>::Failure(assigned.Error());
        }

        if (auto relative = MakeRelative(entry, root, row.relative); !relative) {
            return Result<uint32>::Failure(relative.Error());
        }

        const auto at = static_cast<uint32>(rows_.Size());
        if (auto reserved = rowRoot_.TryReserve(rows_.Size() + 1); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (parent != AssetAdvancedCopyNoParent) {
            if (auto pushed = rows_[parent].children.TryPushBack(at); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

        if (auto pushed = rows_.TryPushBack(Move(row)); !pushed) {
            if (parent != AssetAdvancedCopyNoParent) {
                (void)rows_[parent].children.TryPopBack();
            }

            return Result<uint32>::Failure(pushed.Error());
        }

        (void)rowRoot_.TryPushBack(root);
        if (auto inserted = byId_.Insert(entry.id, at); !inserted) {
            return Result<uint32>::Failure(inserted.Error());
        }

        return Result<uint32>::Success(at);
    }

    // 행 에셋 디렉터리와 뿌리 폴더의 공통 앞 구성 요소(비교 키)를 뗀 나머지 + 이름이다(UE
    // GenerateAdvancedCopyDestinations — Rocks는 구성 요소로 비교한다, 36.6절 40).
    Result<void> MakeRelative(const AssetIndexEntry& entry, uint32 root, String& out) noexcept {
        if (auto split = SplitAdvancedCopyComponents(rootKeys_[root].View(), rootComponents_);
            !split) {
            return split;
        }

        if (auto split = SplitAdvancedCopyComponents(entry.key.View(), keyComponents_); !split) {
            return split;
        }

        if (auto split = SplitAdvancedCopyComponents(entry.path.View(), textComponents_); !split) {
            return split;
        }

        // 키와 철자는 같은 정규화 경로에서 나와 구성 요소 수가 같다(다르면 색인 계약 위반).
        if (keyComponents_.Size() != textComponents_.Size() || keyComponents_.IsEmpty()) {
            Log::Error(LogAssetBrowser,
                       "The index entry '{Path}' has a key '{Key}' that does not match its path",
                       entry.path.View(), entry.key.View());
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const usize directoryCount = keyComponents_.Size() - 1;
        usize common = 0;
        while (common < directoryCount && common < rootComponents_.Size() &&
               keyComponents_[common] == rootComponents_[common]) {
            ++common;
        }

        out.Clear();
        for (usize at = common; at < textComponents_.Size(); ++at) {
            if (at != common) {
                if (auto appended = out.TryAppend("/"); !appended) {
                    return appended;
                }
            }

            if (auto appended = out.TryAppend(textComponents_[at]); !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    const AssetIndex& index_;
    Array<AssetAdvancedCopyRow>& rows_;
    Array<uint32>& roots_;
    AdvancedCopyRowMap byId_;
    // 입력마다 뿌리 폴더 비교 키다("game/props").
    Array<String> rootKeys_;
    // 행마다 그 행을 만든 입력의 뿌리 번호다.
    Array<uint32> rowRoot_;
    Array<StringView> rootComponents_;
    Array<StringView> keyComponents_;
    Array<StringView> textComponents_;
};

} // namespace

AssetAdvancedCopyPlan::AssetAdvancedCopyPlan(Allocator& allocator) noexcept
    : allocator_(allocator), target_(allocator), rows_(allocator), roots_(allocator) {
}

Result<void> AssetAdvancedCopyPlan::Build(const AssetIndex& index, Span<const StringView> paths,
                                          StringView targetFolder,
                                          bool generateDependencies) noexcept {
    rows_.Clear();
    roots_.Clear();
    target_.Clear();
    dependencies_ = generateDependencies;
    if (!IsAssetBrowserWritablePath(index.Layout(), targetFolder)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = target_.TryAssign(targetFolder); !assigned) {
        return assigned;
    }

    AdvancedCopyPlanBuilder builder(allocator_, index, rows_, roots_);
    Result<void> built = Result<void>::Success();
    for (usize at = 0; built && at < paths.Size(); ++at) {
        built = builder.AddInput(paths[at]);
    }

    if (built && generateDependencies) {
        built = builder.AddDependencies();
    }

    if (!built) {
        rows_.Clear();
        roots_.Clear();
        return built;
    }

    builder.SortChildren();
    return built;
}

void AssetAdvancedCopyPlan::SetChecked(uint32 row, bool checked, bool recursive) noexcept {
    if (row >= rows_.Size()) {
        Log::Warning(LogAssetBrowser, "The Advanced Copy row {Row} is out of range ({Count} rows)",
                     row, rows_.Size());
        return;
    }

    rows_[row].checked = checked;
    if (!recursive) {
        return;
    }

    // 자손은 행 번호가 부모보다 크다(만들 때 부모가 먼저다) — 앞에서부터 부모가 바뀐 행을 따라간다.
    for (usize at = row + 1; at < rows_.Size(); ++at) {
        uint32 parent = rows_[at].parent;
        while (parent != AssetAdvancedCopyNoParent && parent != row) {
            parent = rows_[parent].parent;
        }

        if (parent == row) {
            rows_[at].checked = checked;
        }
    }
}

bool AssetAdvancedCopyPlan::HasChecked() const noexcept {
    for (const AssetAdvancedCopyRow& row : rows_) {
        if (row.checked) {
            return true;
        }
    }

    return false;
}

Result<void> AssetAdvancedCopyPlan::ApplyReplace(StringView relative, StringView find,
                                                 StringView replace, String& out) noexcept {
    out.Clear();
    if (find.IsEmpty()) {
        return out.TryAssign(relative);
    }

    usize start = 0;
    usize at = 0;
    while (at < relative.ByteCount()) {
        if (!MatchesAdvancedCopyAt(relative, at, find)) {
            ++at;
            continue;
        }

        if (auto kept = out.TryAppend(relative.SliceBytes(start, at - start)); !kept) {
            return kept;
        }

        if (auto replaced = out.TryAppend(replace); !replaced) {
            return replaced;
        }

        at += find.ByteCount();
        start = at;
    }

    return out.TryAppend(relative.SliceBytes(start, relative.ByteCount() - start));
}

Result<void> AssetAdvancedCopyPlan::DirectoryShown(StringView relative, String& out) noexcept {
    usize cut = relative.ByteCount();
    while (cut > 0 && relative.Data()[cut - 1] != '/') {
        --cut;
    }

    if (auto assigned = out.TryAssign("."); !assigned || cut == 0) {
        return assigned;
    }

    if (auto slash = out.TryAppend("/"); !slash) {
        return slash;
    }

    return out.TryAppend(relative.SliceBytes(0, cut - 1));
}

Result<void> AssetAdvancedCopyPlan::ResolveRequests(EditorAssetSession& session, StringView find,
                                                    StringView replace, Array<String>& sources,
                                                    Array<String>& targets,
                                                    Array<AssetCopyRequest>& requests,
                                                    AssetOperationReport& report) const noexcept {
    report.Clear();
    sources.Clear();
    targets.Clear();
    requests.Clear();
    if (!HasChecked()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 앞 행 대상의 비교 키다(FindFreePath reserved).
    Array<String> reservedKeys(allocator_);
    Array<StringView> reserved(allocator_);
    String replaced(allocator_);
    String wanted(allocator_);
    for (const AssetAdvancedCopyRow& row : rows_) {
        if (!row.checked) {
            continue;
        }

        if (auto applied = ApplyReplace(row.relative.View(), find, replace, replaced); !applied) {
            return applied;
        }

        if (auto built = wanted.TryAssign(target_.View()); !built) {
            return built;
        }

        if (auto built = wanted.TryAppend("/"); !built) {
            return built;
        }

        if (auto built = wanted.TryAppend(replaced.View()); !built) {
            return built;
        }

        // 고친 대상이 경로 규칙을 어기면 FindFreePath가 InvalidPath 진단과 함께 거부한다.
        reserved.Clear();
        for (const String& key : reservedKeys) {
            if (auto pushed = reserved.TryPushBack(key.View()); !pushed) {
                return pushed;
            }
        }

        String target(allocator_);
        if (auto free = session.FindFreePath(wanted.View(), reserved.View(), target, report);
            !free) {
            if (report.path.IsEmpty()) {
                (void)report.path.TryAssign(wanted.View());
            }

            return free;
        }

        auto parsed = ParseLogicalPath(allocator_, target.View());
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        String key(allocator_);
        String source(allocator_);
        if (auto assigned = key.TryAssign(parsed.Value().Key()); !assigned) {
            return assigned;
        }

        if (auto assigned = source.TryAssign(row.source.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = reservedKeys.TryPushBack(Move(key)); !pushed) {
            return pushed;
        }

        if (auto pushed = sources.TryPushBack(Move(source)); !pushed) {
            return pushed;
        }

        if (auto pushed = targets.TryPushBack(Move(target)); !pushed) {
            return pushed;
        }
    }

    // 문자열 배열이 다 찬 뒤 가리킨다(배열이 자라며 옮기지 않게).
    if (auto reservedRequests = requests.TryReserve(sources.Size()); !reservedRequests) {
        return reservedRequests;
    }

    for (usize at = 0; at < sources.Size(); ++at) {
        (void)requests.TryPushBack(AssetCopyRequest{sources[at].View(), targets[at].View()});
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
