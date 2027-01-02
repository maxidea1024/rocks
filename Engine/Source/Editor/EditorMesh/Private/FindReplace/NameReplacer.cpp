#include "NameReplacer.h"
#include "../Extensions/MeshEditorExtensions.h"

#include "../EditorMeshLog.h"
#include "NameTextTable.h"
#include "NamedAssetEdit.h"
#include "NamedAssetReader.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Guid.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Progress/ItemProgress.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace name_replacer_file {

namespace {

// AnimationNameKind의 차례다.
constexpr TextLiteral ReplacingTexts[] = {
    Loc("NameFind.Replacing.Curves", "Replacing Curves in {Count} Assets..."),
    Loc("NameFind.Replacing.Notifies", "Replacing Notifies in {Count} Assets..."),
    Loc("NameFind.Replacing.SyncMarkers", "Replacing Sync Markers in {Count} Assets..."),
};
constexpr TextLiteral RemovingTexts[] = {
    Loc("NameFind.Removing.Curves", "Removing Curves in {Count} Assets..."),
    Loc("NameFind.Removing.Notifies", "Removing Notifies in {Count} Assets..."),
    Loc("NameFind.Removing.SyncMarkers", "Removing Sync Markers in {Count} Assets..."),
};
constexpr StringView ReplaceTitles[] = {"Replace Curves", "Replace Notifies",
                                        "Replace Sync Markers"};
constexpr StringView RemoveTitles[] = {"Remove Curves", "Remove Notifies", "Remove Sync Markers"};

using AssetSet = HashSet<AssetId, SeededHash<AssetId>>;

// out에 없던 id면 더한다. 새로 더했으면 참이다.
Result<bool> AddOnce(AssetSet& known, AssetId id) noexcept {
    if (known.Contains(id)) {
        return Result<bool>::Success(false);
    }

    return known.Add(id) ? Result<bool>::Success(true)
                         : Result<bool>::Failure(ErrorCode::OutOfMemory);
}

// Run 하나의 일이다.
class Replacement {
public:
    Replacement(Allocator& allocator, const NameReplacer::Args& args,
                const NameReplaceRequest& request) noexcept
        : allocator_(allocator), history_(*args.history), packages_(*args.packages),
          parameters_(args.parameters), request_(request),
          title_((request.remove ? RemoveTitles : ReplaceTitles)[static_cast<usize>(request.kind)]),
          rule_{.kind = request.kind,
                .match = request.settings.Match(),
                .replace = request.settings.replace.View(),
                .remove = request.remove,
                .morphTargets = request.settings.morphTargets},
          before_(allocator), targets_(allocator), edits_(allocator), failed_(allocator) {
    }

    Result<NameReplaceOutcome> Run() noexcept {
        auto done = packages_.CollectOpen(before_);
        if (done) {
            done = CollectTargets();
        }

        if (done) {
            done = Open();
        }

        if (done && !outcome_.cancelled) {
            done = Plan();
        }

        if (done && !outcome_.cancelled) {
            OpenMaterials();
        }

        if (!done || outcome_.cancelled) {
            edits_.Clear();
        }

        // 취소하기 전에 센 것은 버린다: 아무것도 하지 않았으므로 고치지 못한 것도 없다.
        if (outcome_.cancelled) {
            outcome_ = {.cancelled = true};
            failed_.Clear();
        }

        CloseUnchanged();
        if (done) {
            done = Record();
        }

        outcome_.failedAssets = failed_.Count();
        return done ? Result<NameReplaceOutcome>::Success(outcome_)
                    : Result<NameReplaceOutcome>::Failure(done.Error());
    }

private:
    struct Target {
        AssetId id{};
        // 찾은 이름의 수다. 열지 못했을 때 센다.
        usize names = 0;
    };

    // ---- 대상 ----

    Result<void> CollectTargets() noexcept {
        AssetSet chosen(allocator_);
        for (const AssetId asset : request_.assets) {
            if (auto added = AddOnce(chosen, asset); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        AssetSet materials(allocator_);
        for (const NameFindResult& result : request_.results) {
            if (!chosen.Contains(result.id)) {
                continue;
            }

            // 파라미터만 맞은 메시는 고칠 것이 없다.
            if (const usize names = result.names.Size() + result.morphs.Size(); names != 0) {
                if (auto added = targets_.TryPushBack({.id = result.id, .names = names}); !added) {
                    return added;
                }
            }

            for (const AssetId material : result.materials) {
                const auto fresh = AddOnce(materials, material);
                auto added = fresh ? Result<void>::Success() : Result<void>::Failure(fresh.Error());
                if (added && fresh.Value()) {
                    added = AddMaterial(material);
                }

                if (!added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddMaterial(AssetId material) noexcept {
        NameTextTable texts(allocator_);
        Array<NameTextId> names(allocator_);
        NamedAssetReader reader(allocator_, packages_, texts);
        if (auto read = reader.ReadParameters(material, names); !read) {
            return read;
        }

        Target target{.id = material};
        for (const NameTextId name : names) {
            target.names += rule_.match.Matches(texts.At(name)) ? 1u : 0u;
        }

        return targets_.TryPushBack(target);
    }

    // ---- 열기 ----

    StringView PathOf(AssetId id) const noexcept {
        const AssetIndex* const index = packages_.Index();
        const auto entry = index != nullptr
                               ? index->FindById(id)
                               : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotReady);
        return entry ? entry.Value()->path.View() : StringView();
    }

    Result<void> Open() noexcept {
        usize closed = 0;
        for (const Target& target : targets_) {
            closed += packages_.Find(target.id) == nullptr ? 1u : 0u;
        }

        bool warned = false;
        const TextLiteral& title =
            (request_.remove ? RemovingTexts : ReplacingTexts)[static_cast<usize>(request_.kind)];
        ItemProgress progress(
            Text::Format(title, {{"Count", static_cast<uint64>(targets_.Size())}}), closed, 0,
            warned);
        for (const Target& target : targets_) {
            // 앞에서 연 에셋이 가리켜 함께 열렸을 수 있다.
            if (packages_.Find(target.id) == nullptr) {
                if (TakeCancel(progress)) {
                    return Result<void>::Success();
                }

                progress.EnterItem(Text::FromValue(PathOf(target.id)));
                AssetDiagnostic diagnostic;
                if (auto opened = packages_.Open(target.id, nullptr, &diagnostic); !opened) {
                    Log::Warning(LogEditorMesh,
                                 "The asset '{Path}' could not be opened to {Action} "
                                 "({Error}, {Diagnostic})",
                                 PathOf(target.id), title_, ErrorCodeName(opened.Error()),
                                 AssetDiagnosticName(diagnostic.code));
                }

                progress.FinishItem();
            }

            const EditorPackageInfo* const info = packages_.Find(target.id);
            const bool writable = info != nullptr && !info->readOnly && !info->writeProtected;
            if (info != nullptr && !writable) {
                Log::Warning(LogEditorMesh, "{Action} leaves out the read-only asset '{Path}'",
                             title_, PathOf(target.id));
            }

            if (!writable) {
                if (auto counted = Fail(target.id, target.names); !counted) {
                    return counted;
                }
            }
        }

        // 마지막 에셋을 여는 동안 누른 취소다.
        (void)TakeCancel(progress);
        return Result<void>::Success();
    }

    // 취소를 눌렀으면 적고 참을 준다.
    bool TakeCancel(ItemProgress& progress) noexcept {
        if (!progress.IsCancellationRequested()) {
            return false;
        }

        progress.MarkCancelled();
        outcome_.cancelled = true;
        return true;
    }

    Result<void> Fail(AssetId asset, usize names) noexcept {
        outcome_.failedNames += names;
        const auto added = AddOnce(failed_, asset);
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    // ---- 계획 ----

    Result<void> Plan() noexcept {
        for (const Target& target : targets_) {
            if (failed_.Contains(target.id)) {
                continue;
            }

            NamedAssetEdit edit(allocator_, target.id);
            const auto object = packages_.Registry().FindChild(
                packages_.Access(), packages_.Find(target.id)->package, StringView());
            auto planned =
                object ? edit.Plan(packages_.Registry(), packages_.Access(), object.Value(), rule_)
                       : Result<void>::Failure(object.Error());
            if (!planned && planned.Error() == ErrorCode::OutOfMemory) {
                return planned;
            }

            if (!planned) {
                Log::Warning(LogEditorMesh,
                             "The asset '{Path}' could not be read to {Action} "
                             "({Error})",
                             PathOf(target.id), title_, ErrorCodeName(planned.Error()));
                planned = Fail(target.id, target.names);
            } else {
                if (edit.RefusedCount() != 0) {
                    planned = Fail(target.id, edit.RefusedCount());
                }

                if (planned && edit.Count() != 0) {
                    planned = edits_.TryPushBack(Move(edit));
                }
            }

            if (!planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

    // 그래프 세션은 기록을 열기 전에만 열 수 있다. 열지 못한 머티리얼은 계획에서 뺀다.
    void OpenMaterials() noexcept {
        for (usize index = edits_.Size(); index > 0; --index) {
            const NamedAssetEdit& edit = edits_[index - 1];
            if (!edit.IsMaterial()) {
                continue;
            }

            const auto opened = parameters_ != nullptr ? parameters_->Open(edit.Asset())
                                                       : Result<void>::Failure(ErrorCode::NotReady);
            if (opened) {
                continue;
            }

            Log::Warning(LogEditorMesh,
                         "The graph of the material '{Path}' could not be opened to "
                         "{Action} ({Error})",
                         PathOf(edit.Asset()), title_, ErrorCodeName(opened.Error()));
            // 할당에 실패하면 에셋 수만 하나 적게 보인다.
            (void)Fail(edit.Asset(), edit.Count());
            (void)edits_.TryRemoveAt(index - 1);
        }
    }

    // ---- 닫기 ----

    // 이 호출이 연 것 가운데 고칠 것과, 고칠 것이 가리키는 것을 뺀 나머지를 닫는다. 실패하면 열린
    // 채 둔다: 이름을 고치는 데는 지장이 없다.
    void CloseUnchanged() noexcept {
        Array<AssetId> keep(allocator_);
        auto done = CollectKept(keep);
        if (done) {
            done = packages_.CloseTemporary(keep.View());
        }

        if (!done) {
            Log::Warning(LogEditorMesh, "The assets opened to {Action} stay open ({Error})", title_,
                         ErrorCodeName(done.Error()));
        }
    }

    Result<void> CollectKept(Array<AssetId>& keep) noexcept {
        AssetSet known(allocator_);
        const auto add = [&](AssetId id) noexcept {
            const auto fresh = AddOnce(known, id);
            if (!fresh) {
                return Result<void>::Failure(fresh.Error());
            }

            return fresh.Value() ? keep.TryPushBack(id) : Result<void>::Success();
        };
        auto done = Result<void>::Success();
        for (const AssetId id : before_) {
            if (done) {
                done = add(id);
            }
        }

        // 전부터 열려 있던 것이 가리키는 것은 전부터 열려 있었다. 고칠 것부터 따라간다.
        usize next = keep.Size();
        for (const NamedAssetEdit& edit : edits_) {
            if (done) {
                done = add(edit.Asset());
            }
        }

        Array<AssetId> direct(allocator_);
        for (; done && next < keep.Size(); ++next) {
            done = packages_.References(keep[next], direct);
            for (const AssetId id : direct) {
                if (done) {
                    done = add(id);
                }
            }
        }

        keep.Sort([](const AssetId& left, const AssetId& right) noexcept {
            return GuidLess(left.value, right.value);
        });
        return done;
    }

    // ---- 기록 ----

    Result<void> Record() noexcept {
        Array<ObjectHandle> objects(allocator_);
        for (const NamedAssetEdit& edit : edits_) {
            if (edit.IsMaterial()) {
                continue;
            }

            if (auto added = objects.TryPushBack(edit.Object()); !added) {
                return added;
            }
        }

        auto done = Result<void>::Success();
        if (!objects.IsEmpty()) {
            done = EditRecorded(history_, packages_, title_, objects.View(),
                                RecordedWrite::CreateLambda([this]() noexcept { return Write(); }));
        } else if (!edits_.IsEmpty()) {
            done = RecordMaterials();
        }

        for (const NamedAssetEdit& edit : edits_) {
            outcome_.changedNames += done ? edit.Count() : 0;
        }

        return done;
    }

    // 바뀌는 것이 머티리얼뿐이면 통째로 기록할 객체가 없으므로 기록을 직접 연다.
    Result<void> RecordMaterials() noexcept {
        const auto begun = history_.Begin(title_);
        if (!begun) {
            return Result<void>::Failure(begun.Error());
        }

        if (auto written = Write(); !written) {
            (void)CancelFailedEdit(history_, begun.Value(), title_);
            return written;
        }

        // 이름은 이미 바뀌었다. 기록을 닫지 못한 것을 실패로 알리지 않는다(EditRecorded와 같다).
        if (auto ended = history_.End(begun.Value()); !ended) {
            Log::Error(LogEditorMesh, "The transaction '{Title}' could not be closed ({Error})",
                       title_, ErrorCodeName(ended.Error()));
        }

        return Result<void>::Success();
    }

    Result<void> Write() noexcept {
        for (const NamedAssetEdit& edit : edits_) {
            auto written = edit.IsMaterial()
                               ? parameters_->Change(edit.Asset(), edit.Parameters(), title_)
                               : edit.Apply(packages_.Registry(), packages_.Access());
            if (!written) {
                Log::Warning(LogEditorMesh,
                             "The names in the asset '{Path}' could not be changed "
                             "({Error})",
                             PathOf(edit.Asset()), ErrorCodeName(written.Error()));
                return written;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    TransactionHistory& history_;
    EditorPackageSet& packages_;
    MaterialParameterEditor* parameters_;
    const NameReplaceRequest& request_;
    StringView title_;
    NameEditRule rule_;
    // 부르기 전에 열려 있던 것이다(id 순).
    Array<AssetId> before_;
    Array<Target> targets_;
    Array<NamedAssetEdit> edits_;
    AssetSet failed_;
    NameReplaceOutcome outcome_{};
};

} // namespace

} // namespace name_replacer_file

using namespace name_replacer_file;

Result<NameReplaceOutcome> NameReplacer::Run(const NameReplaceRequest& request) noexcept {
    if (args_.history == nullptr || args_.packages == nullptr) {
        return Result<NameReplaceOutcome>::Failure(ErrorCode::NotReady);
    }

    // 에셋을 다 연 뒤에 거절되지 않게 먼저 본다.
    auto idle = args_.history->CheckIdle();
    if (idle) {
        idle = args_.history->CheckCommandEntry();
    }

    // 이 창의 메시에서 morph target 이름도 바뀔 수 있다.
    if (idle && args_.extensions != nullptr) {
        idle = args_.extensions->BeforeMeshEdit("Replace");
    }

    return idle ? Replacement(allocator_, args_, request).Run()
                : Result<NameReplaceOutcome>::Failure(idle.Error());
}

} // namespace rocks::editor
