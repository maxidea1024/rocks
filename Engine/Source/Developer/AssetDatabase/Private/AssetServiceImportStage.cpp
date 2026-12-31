#include "AssetDatabaseInternal.h"
#include "AssetImportFailure.h"
#include "AssetImportLog.h"
#include "AssetImportRun.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextJson.h>
#include <Serialization/Record.h>

// 임포터 실행이다(Docs/Design/AssetSystem 7.1절 18·19): 옵션과 원본을 읽어 임포터를 부르고 결과와
// 기록 입력을 만든다.
namespace rocks {

namespace {

using asset_database_detail::EditedAsset;
using asset_database_detail::FailImport;
using asset_database_detail::ImportContext;
using asset_database_detail::ImportGroupMember;
using asset_database_detail::ImportProgressReport;
using asset_database_detail::LoadedSource;
using asset_database_detail::MadeCompanion;
using asset_database_detail::MadeOutput;
using asset_database_detail::OptionsValue;
using reflection_text::AssignmentTarget;
using reflection_text::TextAssignment;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;

// 옵션 Record(schema = 옵션 struct id, version = 그 버전)의 필드다: 옵션 값의 정규 JSON 텍스트
// (리플렉션 JSON 표기 — 재임포트는 기본값 struct에 다시 대입한다, 7.1절 18).
constexpr Guid ImportOptionsTextField{0, 1};
// 옵션 JSON 텍스트의 처음 용량이다(StringBuilder가 늘린다).
constexpr usize OptionsJsonBytes = 512;

// 대입 경로의 첫 이름이다(`.`·`[` 앞).
StringView FirstName(StringView path) noexcept {
    for (usize index = 0; index < path.ByteCount(); ++index) {
        const char c = path.Data()[index];
        if (c == '.' || c == '[') {
            return path.SliceBytes(0, index);
        }
    }

    return path;
}

// 기록 옵션 Record(schema = 옵션 struct, 버전 ≤ 지금 버전, 필드 1 = JSON)를 target에 대입한다.
// 오류: schema·버전·형식 위반(Record 판정의 오류 — 호출자는 InvalidImportOption), JSON 문법
// InvalidArgument, 대입 진단 InvalidArgument(diagnostics), 할당 실패.
Result<void> ApplyRecordedOptions(Allocator& allocator, const AssignmentTarget& target,
                                  const TypeLease& lease, Span<const uint8> record,
                                  const TextCodecOptions& codec,
                                  TextDiagnostics& diagnostics) noexcept {
    auto reader = RecordReader::Open(allocator, record, lease.Id(), 1, lease.Schema().version);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    // 필드 1이 없거나(NotFound) wire가 String이 아니면 형식 위반이다(InvalidArgument).
    auto field = reader.Value().Find(ImportOptionsTextField);
    if (!field && field.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(field.Error());
    }

    if (!field || field.Value().wireType != static_cast<uint32>(WireType::String)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    JsonDocument document(allocator);
    const Span<const uint8> payload = field.Value().payload;
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(payload.Data()), payload.Size()));
    if (!parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    auto prepared = reflection_text::ImportJson(document.Root(), target, codec, diagnostics);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
}

} // namespace

Result<void> AssetService::StageImport(ImportRun& run, Span<const ImportGroupMember> members,
                                       usize memberIndex, Span<const AssetId> before,
                                       Span<const AssetId> groupOwned, TextDiagnostics& diagnostics,
                                       Array<EditorWarning>* warnings,
                                       AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    AssetImportResult& result = *run.result;
    const Span<const TextAssignment> assignments = run.member->assignments;
    AssetImporter* chosen = run.importer;
    const AssetImporterInfo& info = chosen->Info();
    if (auto reserved = run.read.TryReserve(run.ordered.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    if (auto reserved = run.contextSources.TryReserve(run.ordered.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    // 미리 본 임포터가 읽은 주 원본은 하나씩 읽는 임포터에 쓰지 않는다(그 상한도 다르다).
    if (info.readsSourcesOnDemand) {
        run.inspected.Reset();
    }

    uint64 remaining = MaxImportTotalSourceBytes;
    for (usize index = 0; index < run.ordered.Size(); ++index) {
        const AssetImportSourceInput& input = run.ordered[index];
        LoadedSource source(allocator);
        Result<void> step = source.role.TryAssign(input.role);
        if (step) {
            step = source.path.TryAssign(input.path);
        }

        if (!step) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error());
        }

        if (auto located = run.roots.Locate(input.path, source.location); !located) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidSource, located.Error(),
                                    {}, index);
        }

        // 엔진 소유 마운트의 원본은 Engine 루트 아래여야 한다(4.7절 6, 4.8절 4 — 다른 프로젝트에서
        // 재임포트할 수 없는 기록을 막는다).
        if (layout_->IsEngineOwned(layout_->MountOf(*run.path)) &&
            source.location.root.View() != EngineSourceRootName) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidSource,
                                    ErrorCode::InvalidArgument, {}, index);
        }

        source.number = index < run.numbers.Size() ? run.numbers[index] : NoImportSourceNumber;
        const uint64 limit = remaining < info.maxSourceBytes ? remaining : info.maxSourceBytes;
        if (info.readsSourcesOnDemand) {
            // 임포터가 ReadSource로 읽는다(digest·크기는 그때 정한다).
        } else if (index == 0 && run.inspected.HasValue()) {
            // 미리 보기가 읽은 주 원본이다. 미리 본 임포터와 맡은 임포터의 상한이 다를 수 있다.
            if (run.inspected->bytes.Size() > limit) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidSource,
                                        ErrorCode::CapacityExceeded, {}, index);
            }

            source.bytes = rocks::Move(run.inspected->bytes);
            source.digest = run.inspected->digest;
        } else if (auto loaded = ReadImportSource(*files_, input.path, source.bytes, source.digest,
                                                  limit, failure);
                   !loaded) {
            if (failure != nullptr) {
                failure->detail = index;
            }

            return loaded;
        }

        remaining -= source.bytes.Size();
        source.size = source.bytes.Size();
        source.wasRead = !info.readsSourcesOnDemand;
        // 번호로 찾은 파일은 주 원본과 같은 폴더라 주 원본의 경고 하나로 알린다.
        const bool sequel = index != 0 && source.number != NoImportSourceNumber;
        if (source.location.absolute && !sequel && warnings != nullptr) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::ImportWarning;
            warning.diagnostic.code = AssetDiagnosticCode::AbsoluteSourcePath;
            warning.diagnostic.asset = run.mainId;
            warning.diagnostic.detail = index;
            if (auto pushed = run.pending.TryPushBack(warning); !pushed) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        (void)run.read.TryPushBack(rocks::Move(source));
    }

    for (const LoadedSource& source : run.read) {
        (void)run.contextSources.TryPushBack(AssetImportSource{
            source.role.View(), source.path.View(), source.bytes.View(), source.number});
    }

    // 옵션과 설정을 첫 이름으로 나눈다(등록이 이름 충돌을 막았다 — 타입 lease는 표가 쥔다).
    const TypeLease& output = *importers_->OutputType(*chosen);
    OptionsValue& options = run.options;
    if (const TypeLease* optionsType = importers_->OptionsType(*chosen); optionsType != nullptr) {
        if (auto made = options.Make(*optionsType); !made) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, made.Error());
        }
    }

    Array<TextAssignment> optionAssignments(allocator);
    Array<TextAssignment> settingAssignments(allocator);
    if (auto reserved = optionAssignments.TryReserve(assignments.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    if (auto reserved = settingAssignments.TryReserve(assignments.Size()); !reserved) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, reserved.Error());
    }

    for (const TextAssignment& assignment : assignments) {
        const StringView name = FirstName(assignment.path);
        PropertyPathBuffer probe;
        if (options.Get() != nullptr && ParsePropertyPath(options.Lease(), name, probe)) {
            (void)optionAssignments.TryPushBack(assignment);
        } else if (run.gate == nullptr && ParsePropertyPath(output, name, probe)) {
            // 열린 채 재임포트는 설정을 받지 않는다(Details가 실행 취소되는 편집으로 고친다).
            (void)settingAssignments.TryPushBack(assignment);
        } else {
            return FailImport<void>(failure, AssetDiagnosticCode::UnknownProperty,
                                    ErrorCode::InvalidArgument, {}, assignment.sourceIndex);
        }
    }

    AssetTextResolver resolver(allocator, set_, index_, warnings);
    resolver.SetAliases(&aliasLookup_);
    const TextCodecOptions codec = asset_database_detail::CodecOptions(set_, resolver);
    if (options.Get() != nullptr) {
        const AssignmentTarget target = AssignmentTarget::Value(
            set_.Registry(), set_.Access(), options.Lease(), options.Get(), allocator);
        // 재임포트: 기록 옵션(JSON)을 먼저 대입한다(명시 대입만 바꾼다 — 16.1절).
        if (!run.recordedOptions.IsEmpty()) {
            if (auto applied = ApplyRecordedOptions(allocator, target, options.Lease(),
                                                    run.recordedOptions, codec, diagnostics);
                !applied) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                        applied.Error());
            }
        }

        if (!optionAssignments.IsEmpty()) {
            auto prepared = reflection_text::PrepareAssignments(target, optionAssignments.View(),
                                                                codec, diagnostics);
            if (!prepared) {
                return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                        prepared.Error());
            }

            if (auto published = prepared.Value().Publish(); !published) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, published.Error());
            }
        }

        StringBuilder<OptionsJsonBytes> text(allocator);
        JsonWriter writer(text);
        Result<void> written = reflection_text::ExportJson(target, writer, codec);
        if (written) {
            written = writer.Finish();
        }

        if (!written) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, written.Error());
        }

        RecordBuilder record(allocator, options.Lease().Id(), options.Lease().Schema().version);
        if (auto added = record.AddField(
                ImportOptionsTextField, WireType::String,
                Span<const uint8>(reinterpret_cast<const uint8*>(text.View().Data()),
                                  text.View().ByteCount()));
            !added) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, added.Error());
        }

        auto built = record.Build();
        if (!built) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, built.Error());
        }

        run.optionsRecord = rocks::Move(built.Value());
    } else if (!run.recordedOptions.IsEmpty()) {
        // 옵션 없는 임포터에 옵션 기록이 있다(임포터 버전이 옵션을 뺐다 — 다시 임포트한다).
        return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument);
    }

    // 임포터 호출(실패하면 묶음이 이번에 연 것을 닫는다).
    auto createdContext = UniquePtr<ImportContext>::TryMake(
        allocator, allocator, set_, *types_, index_, *run.aliases, run.path->Text(), info,
        run.contextSources.View(), static_cast<const void*>(options.Get()), run.mainId,
        warnings != nullptr ? &run.pending : nullptr, run.member->reimport, run.previousTags);
    if (!createdContext) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, createdContext.Error(),
                                run.mainId);
    }

    run.context = rocks::Move(createdContext.Value());
    ImportContext& context = *run.context;
    context.SetSourceFiles(*files_, run.read.View(), importBulkBytes_);
    context.SetGroup(members, memberIndex);
    context.SetWriteGate(run.gate);
    context.SetOpenBefore(before);
    context.SetGroupOwned(groupOwned);
    context.SetRequestedOutputs(run.member->ids.outputs);
    for (const ImportRun::Existing& existing : run.existing) {
        if (auto added = context.AddExisting(existing.key.View(), existing.path.View(), existing.id,
                                             existing.type, existing.asset, existing.created);
            !added) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, added.Error(), run.mainId);
        }
    }

    Result<void> imported = Result<void>::Success();
    {
        struct PathOwner {
            AssetService* service;
            const AssetAliasTable* aliases;
        };
        PathOwner paths{this, run.aliases};
        context.SetCompanionPaths(
            {&paths,
             [](void* state, const LogicalPath& path, AssetDiagnostic* taken) noexcept {
                 const PathOwner& owner = *static_cast<PathOwner*>(state);
                 return owner.service->NewPathFree(path, *owner.aliases, taken);
             }},
            run.member->reservedKeys);
        ImportProgressReport progress;
        context.SetProgress(&progress);
        imported = chosen->Import(context);
        context.SetProgress(nullptr);
        context.SetCompanionPaths({}, {});
    }

    if (!imported) {
        AssetDiagnostic diagnostic = context.LastFailure();
        if (diagnostic.error != imported.Error()) {
            diagnostic = AssetDiagnostic{};
            diagnostic.error = imported.Error();
            diagnostic.asset = run.mainId;
        }

        if (failure != nullptr) {
            *failure = diagnostic;
        }

        return Result<void>::Failure(diagnostic.error);
    }

    // 임포터가 쓰기 거부를 삼켰어도 실패다(기록하지 않은 쓰기나 빠진 출력이 성공으로 남지 않게).
    if (run.gate != nullptr && run.gate->Refusal() != nullptr) {
        const AssetDiagnostic& refusal = *run.gate->Refusal();
        if (failure != nullptr) {
            *failure = refusal;
        }

        return Result<void>::Failure(refusal.error);
    }

    // 읽지 않은 원본은 기록에 쓸 digest가 없다(임포터의 잘못이다).
    for (usize index = 0; index < run.read.Size(); ++index) {
        if (!run.read[index].wasRead) {
            Log::Error(LogAssetImport, "The importer {Importer} did not read '{Source}'", info.name,
                       run.read[index].path.View());
            return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    run.mainId, index);
        }
    }

    const MadeOutput* main = nullptr;
    for (const MadeOutput& made : context.Outputs()) {
        main = made.key.IsEmpty() && made.used ? &made : main;
    }

    if (main == nullptr) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                run.mainId);
    }

    // 지정 출력 키는 모두 그 id로 새로 만들어졌어야 한다(7.1절 22 A2g — 조용히 무시하지 않는다,
    // 저장·전파 전이라 아무것도 쓰지 않는다).
    const Span<const AssetImportOutputId> requested = run.member->ids.outputs;
    for (usize index = 0; index < requested.Size(); ++index) {
        bool made = false;
        for (const MadeOutput& output : context.Outputs()) {
            made = made || (output.used && output.key.View() == requested[index].key &&
                            output.id == requested[index].id);
        }

        if (!made) {
            return FailImport<void>(failure, AssetDiagnosticCode::InvalidImportOption,
                                    ErrorCode::InvalidArgument, run.mainId, index);
        }
    }

    // 기록 원본이 잠시 없어 이번에 만들지 못한 출력일 수 있으면 기록에 남긴다(어느 출력이 어느
    // 원본의 것인지는 임포터만 안다 — 온전한 재임포트가 정리한다, MeshEditor 10.12절 6).
    auto keeps = [&run](const MadeOutput& made) noexcept {
        bool kept = false;
        for (const ImportOutput& output : run.recorded.outputs) {
            kept = kept || output.asset == made.id;
        }

        return kept && !run.keptSources.IsEmpty();
    };

    // 재임포트: 기록에 있는데 이번에 청하지 않은 기존 출력은 고아다(그 패키지는 그대로 — 16.1절).
    if (warnings != nullptr) {
        for (const MadeOutput& made : context.Outputs()) {
            if (made.used || made.key.IsEmpty() || keeps(made)) {
                continue;
            }

            EditorWarning warning;
            warning.kind = EditorWarningKind::OrphanedOutput;
            warning.diagnostic.code = AssetDiagnosticCode::OrphanedOutput;
            warning.diagnostic.asset = made.id;
            warning.diagnostic.related = run.mainId;
            if (auto pushed = run.pending.TryPushBack(warning); !pushed) {
                return FailImport<void>(failure, AssetDiagnosticCode::None, pushed.Error(),
                                        run.mainId);
            }
        }
    }

    // 설정(주 출력의 저장 속성).
    if (!settingAssignments.IsEmpty()) {
        auto prepared = reflection_text::PrepareAssignments(
            AssignmentTarget::Live(set_.Registry(), set_.Access(), main->asset),
            settingAssignments.View(), codec, diagnostics);
        if (!prepared) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, prepared.Error(),
                                    run.mainId);
        }

        if (auto published = prepared.Value().Publish(); !published) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, published.Error(),
                                    run.mainId);
        }

        // 사용자 설정 대입은 override 집합에 기록한다(A5b — 임포터가 쓴 출력은 기록하지 않는다). 이
        // 단계의 실패는 임포트 실패라 아무것도 저장하지 않는다.
        OverrideSet pending(allocator);
        auto lease = set_.Registry().AcquireType(set_.Access(), main->asset);
        Result<void> recorded = lease ? asset_database_detail::PlanAssignmentOverrides(
                                            lease.Value(), settingAssignments.View(), pending)
                                      : Result<void>::Failure(lease.Error());
        if (recorded) {
            recorded = set_.ReserveOverrides(main->asset, pending);
        }

        if (!recorded) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, recorded.Error(),
                                    run.mainId);
        }

        set_.MergeOverrides(main->asset, pending);
    }

    // 설정 정규화(12.12절 — UE ValidateSettingsAfterImportOrEdit): 임포터의 기본값·재임포트 규칙과
    // 사용자 설정 대입 뒤, 검증·저장 전이다(대입이 없어도 부른다).
    {
        Array<StringView> assigned(allocator);
        Result<void> normalized =
            asset_database_detail::CollectAssignedFields(settingAssignments.View(), assigned);
        if (normalized) {
            normalized = set_.NormalizeSettings(main->asset, run.mainId, assigned.View());
        }

        if (!normalized) {
            return FailImport<void>(failure, AssetDiagnosticCode::None, normalized.Error(),
                                    run.mainId);
        }
    }

    // 결과·기록 입력·소유 기록 byte를 만든다(저장 사이에 할당이 실패하지 않게).
    Result<void> step = run.recordSources.TryReserve(run.read.Size() + run.keptSources.Size());
    if (step) {
        step = run.recordOutputs.TryReserve(context.Outputs().Size());
    }

    if (step) {
        step = run.recordTags.TryReserve(context.Tags().Size());
    }

    if (step) {
        step = result.path.TryAssign(main->path.View());
    }

    if (step) {
        step = result.outputs.TryReserve(context.Outputs().Size());
    }

    if (step) {
        step = result.edited.TryReserve(context.Edited().Size());
    }

    if (step) {
        step = result.companions.TryReserve(context.Companions().Size());
    }

    for (const MadeCompanion& made : context.Companions()) {
        AssetImportOutput entry(allocator);
        if (step) {
            step = entry.key.TryAssign(made.suffix.View());
        }

        if (step) {
            step = entry.path.TryAssign(made.path.View());
        }

        entry.id = made.id;
        if (step) {
            (void)result.companions.TryPushBack(rocks::Move(entry));
        }
    }

    // 고친 다른 에셋(7.1절 20 A2f4 — 경로는 색인 항목의 논리 경로, EditAsset이 고유함을 확인했다).
    for (const EditedAsset& edited : context.Edited()) {
        if (!step) {
            break;
        }

        // 저장하지 않은 새 패키지와 파일이 사라졌다고 표시한 패키지는 색인에 없다(열린 채
        // 재임포트만 고친다).
        const EditorPackageInfo* info = set_.Find(edited.id);
        AssetImportOutput entry(allocator);
        if (info != nullptr && info->unsaved) {
            step = entry.path.TryAssign(info->logicalPath.View());
        } else if (info != nullptr && info->missing) {
            auto path = layout_->TryMakeLogicalPath(info->mount, info->fileName.View());
            step = path ? entry.path.TryAssign(path.Value().Text())
                        : Result<void>::Failure(path.Error());
        } else if (auto found = index_.FindById(edited.id); found) {
            step = entry.path.TryAssign(found.Value()->path.View());
        } else {
            step = Result<void>::Failure(found.Error());
        }

        entry.id = edited.id;
        if (step) {
            (void)result.edited.TryPushBack(rocks::Move(entry));
        }
    }

    for (const MadeOutput& made : context.Outputs()) {
        if (!step || made.key.IsEmpty() || !made.used) {
            continue;
        }

        AssetImportOutput entry(allocator);
        step = entry.key.TryAssign(made.key.View());
        if (step) {
            step = entry.path.TryAssign(made.path.View());
        }

        entry.id = made.id;
        if (step) {
            (void)result.outputs.TryPushBack(rocks::Move(entry));
        }
    }

    if (!step) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, step.Error(), run.mainId);
    }

    for (const LoadedSource& source : run.read) {
        (void)run.recordSources.TryPushBack(
            ImportSourceInput{source.role.View(), source.location.root.View(),
                              source.location.relative.View(), source.digest, source.size});
    }

    for (const ImportSource* source : run.keptSources) {
        (void)run.recordSources.TryPushBack(
            ImportSourceInput{source->role.View(), source->root.View(), source->relativePath.View(),
                              source->hash, source->bytes});
    }

    for (const MadeOutput& made : context.Outputs()) {
        if (made.used || keeps(made)) {
            (void)run.recordOutputs.TryPushBack(
                ImportOutputInput{made.key.View(), made.id, made.type});
        }
    }

    // 임포터 태그(A2f3a)를 기록 입력으로 옮긴다.
    for (const ImportTag& tag : context.Tags()) {
        (void)run.recordTags.TryPushBack(ImportTagInput{tag.key.View(), tag.value.View()});
    }

    ImportRecordInput owned;
    owned.owner = run.mainId;
    owned.tags = run.recordTags.View();
    owned.importerId = info.id;
    owned.importerName = info.name;
    owned.tagPrefix = info.tagPrefix;
    owned.importerVersion = info.version;
    owned.sources = run.recordSources.View();
    owned.options = run.optionsRecord.View();
    owned.outputs = run.recordOutputs.View();
    auto record = WriteImportRecord(allocator, run.mainId, owned);
    if (!record) {
        return FailImport<void>(failure, AssetDiagnosticCode::None, record.Error(), run.mainId);
    }

    run.ownedRecord = rocks::Move(record.Value());
    return Result<void>::Success();
}

} // namespace rocks
