#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformStats.h"

#include "../EditorMaterialLog.h"
#include "../MaterialShaderAllocator.h"
#include "../Instances/MaterialInstanceAssets.h"
#include "../MaterialShaderReport.h"
#include "MaterialPlatformChoice.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Object/ObjectRegistry.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <ShaderCompiler/ShaderDiagnostics.h>

namespace rocks::editor {

namespace {

Result<void> PushPlatformError(StringView text, Array<String>& out) noexcept {
    String copy(out.GetAllocator());
    if (auto copied = copy.TryAssign(text); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

// 아직 없는 셰이더만 더한다. 인스턴스가 셰이딩 모델을 덮으면 머티리얼과 행이 다르다.
Result<void> MergePlatformShaders(Span<const MaterialPlatformShader> found,
                                  Array<MaterialPlatformShader>& out) noexcept {
    for (const MaterialPlatformShader& item : found) {
        bool isKnown = false;
        for (const MaterialPlatformShader& known : out) {
            isKnown = isKnown || known.slot == item.slot;
        }

        if (isKnown) {
            continue;
        }

        if (auto added = out.TryPushBack(item); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

MaterialPlatformStats::MaterialPlatformStats(Allocator& allocator, Sources&& sources) noexcept
    : allocator_(allocator), sources_(Move(sources)), derived_(allocator),
      client_(sources_.table.AddClient()), shown_(allocator) {
    // 첫 결과가 나오기 전에 고른 것이 없다고 알리지 않는다.
    shown_.hasPlatform = true;
    shown_.hasQuality = true;
}

MaterialPlatformStats::~MaterialPlatformStats() noexcept {
    Stop();
}

void MaterialPlatformStats::Stop() noexcept {
    if (client_ != 0) {
        sources_.table.RemoveClient(client_);
        client_ = 0;
    }

    next_.Reset();
    isSubmitted_ = false;
}

MaterialPlatformStatsView MaterialPlatformStats::View() const noexcept {
    const Span<const MaterialPlatformColumn> columns = shown_.columns.View();
    const usize listed = shown_.listedColumns;
    return {.shaders = shown_.shaders.View(),
            .columns = columns.Slice(0, listed),
            .checked = columns.Slice(listed, columns.Size() - listed),
            .hasPlatform = shown_.hasPlatform,
            .hasQuality = shown_.hasQuality,
            .isServed = isServed_};
}

bool MaterialPlatformStats::FollowsDerived() const noexcept {
    return sources_.listDerived.IsBound() &&
           sources_.choice.DerivedInstances() != MaterialDerivedInstanceStats::Ignore;
}

bool MaterialPlatformStats::HasDerivedChanges() const noexcept {
    return FollowsDerived() && (sources_.translation.index.Revision() != derivedIndex_ ||
                                derived_.HasChanges(sources_.translation.packages));
}

bool MaterialPlatformStats::IsWorking(uint64 materialRevision) const noexcept {
    if (next_ || isMixed_ || HasDerivedChanges() || startedMaterial_ == 0 ||
        startedMaterial_ != materialRevision || startedChoice_ != sources_.choice.Revision()) {
        return true;
    }

    for (const MaterialPlatformColumn& column : shown_.columns) {
        if (column.IsWaiting()) {
            return true;
        }
    }

    return false;
}

bool MaterialPlatformStats::WantsBatch(uint64 materialRevision, uint64 documentRevision,
                                       uint64 now) const noexcept {
    if (materialRevision == 0) {
        return false;
    }

    // 고른 것을 바꾸면 하던 것을 버리고 바로 시작한다.
    if (startedMaterial_ == 0 || sources_.choice.Revision() != startedChoice_) {
        return true;
    }

    const bool isStale =
        (next_ ? documentRevision != startedDocument_ : isMixed_) || HasDerivedChanges();
    if (materialRevision == startedMaterial_ && !isStale) {
        return false;
    }

    return next_ ? restarts_ < MaximumRestarts : now - startedAt_ >= RestartIntervalNanoseconds;
}

bool MaterialPlatformStats::NeedsFrames(uint64 materialRevision, uint64 documentRevision,
                                        bool canRead, bool isShown, uint64 now) const noexcept {
    if (client_ == 0) {
        return false;
    }

    if (!isShown) {
        return isSubmitted_;
    }

    return (canRead && (next_ || WantsBatch(materialRevision, documentRevision, now))) ||
           (!next_ && startedMaterial_ != 0 && !isSubmitted_) ||
           sources_.table.Revision() != seenAnswers_;
}

void MaterialPlatformStats::Update(uint64 materialRevision, uint64 documentRevision, bool canRead,
                                   bool isShown, uint64 now) noexcept {
    if (client_ == 0) {
        return;
    }

    if (!isShown) {
        Withdraw();
        return;
    }

    if (canRead && WantsBatch(materialRevision, documentRevision, now)) {
        // 고른 것을 바꾼 것은 횟수에 들지 않는다.
        restarts_ = next_ && startedChoice_ == sources_.choice.Revision() ? restarts_ + 1 : 0;
        // 실패해도 다음 변경까지 되풀이하지 않는다.
        startedMaterial_ = materialRevision;
        startedDocument_ = documentRevision;
        isMixed_ = false;
        startedChoice_ = sources_.choice.Revision();
        startedAt_ = now;
        if (auto begun = BeginBatch(); !begun) {
            next_.Reset();
            Log::Error(LogEditorMaterial, "The material platform stats could not be made ({Error})",
                       ErrorCodeName(begun.Error()));
        }
    }

    if (canRead && next_ && nextColumn_ < next_->columns.Size()) {
        if (auto translated = TranslateColumn(next_->columns[nextColumn_]); !translated) {
            next_.Reset();
            Log::Error(LogEditorMaterial, "The material platform stats could not be made ({Error})",
                       ErrorCodeName(translated.Error()));
        }

        ++nextColumn_;
    }

    if (next_ && nextColumn_ >= next_->columns.Size()) {
        isMixed_ = documentRevision != startedDocument_ && !next_->columns.IsEmpty();
        if (auto finished = FinishBatch(); !finished) {
            next_.Reset();
            Log::Error(LogEditorMaterial, "The material platform stats could not be made ({Error})",
                       ErrorCodeName(finished.Error()));
        }
    }

    if (!next_ && startedMaterial_ != 0 && !isSubmitted_) {
        Submit();
    }

    ReadAnswers();
}

Result<void> MaterialPlatformStats::BeginBatch() noexcept {
    next_.Emplace(allocator_);
    nextColumn_ = 0;
    Batch& batch = *next_;
    if (auto collected = CollectSubjects(batch); !collected) {
        return collected;
    }

    for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
        batch.hasQuality = batch.hasQuality || sources_.choice.IsShown(quality);
    }

    for (const MaterialPlatform& platform : sources_.translation.platforms->items) {
        batch.hasPlatform = batch.hasPlatform || sources_.choice.IsShown(platform);
    }

    if (auto added = AddColumns(batch, 0, batch.listedSubjects); !added) {
        return added;
    }

    batch.listedColumns = batch.columns.Size();
    return AddColumns(batch, batch.listedSubjects, batch.subjects.Size());
}

Result<void> MaterialPlatformStats::CollectSubjects(Batch& batch) noexcept {
    MaterialPlatformSubject root(allocator_);
    if (sources_.readName.IsBound() && !sources_.readName.Execute(root.name)) {
        root.name.Clear();
    }

    if (auto added = batch.subjects.TryPushBack(Move(root)); !added) {
        return added;
    }

    batch.listedSubjects = 1;
    if (!FollowsDerived()) {
        return Result<void>::Success();
    }

    // 읽기 전의 색인을 적는다. 읽는 사이 바뀌면 다시 한다.
    derivedIndex_ = sources_.translation.index.Revision();
    if (auto listed = sources_.listDerived.Execute(batch.subjects); !listed) {
        return listed;
    }

    if (sources_.choice.DerivedInstances() == MaterialDerivedInstanceStats::Show) {
        batch.listedSubjects = batch.subjects.Size();
    }

    Array<AssetId> watched(allocator_);
    for (usize subject = 1; subject < batch.subjects.Size(); ++subject) {
        if (auto added = watched.TryPushBack(batch.subjects[subject].asset); !added) {
            return added;
        }
    }

    return derived_.Track(sources_.translation.packages, watched.View());
}

Result<void> MaterialPlatformStats::AddColumns(Batch& batch, usize first,
                                               usize end) const noexcept {
    for (const MaterialPlatform& platform : sources_.translation.platforms->items) {
        if (!sources_.choice.IsShown(platform)) {
            continue;
        }

        for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
            if (!sources_.choice.IsShown(quality)) {
                continue;
            }

            for (usize subject = first; subject < end; ++subject) {
                MaterialPlatformColumn column(allocator_);
                column.subject = subject;
                column.platform = &platform;
                column.quality = quality;
                Result<void> added =
                    column.materialName.TryAssign(batch.subjects[subject].name.View());
                if (added) {
                    added = batch.columns.TryPushBack(Move(column));
                }

                if (!added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialPlatformStats::TranslateColumn(MaterialPlatformColumn& column) noexcept {
    ++translations_;
    MaterialPlatformSources translation = sources_.translation;
    if (column.subject != 0) {
        // 열 사이에 닫혔을 수 있어 번역할 때마다 연다.
        const Result<ObjectHandle> object =
            OpenMaterialAsset(translation.packages, next_->subjects[column.subject].asset);
        if (!object) {
            Log::Warning(LogEditorMaterial,
                         "The material instance {Asset} could not be opened ({Error})",
                         next_->subjects[column.subject].asset, ErrorCodeName(object.Error()));
            return PushPlatformError(
                "The material instance could not be opened. See the Output Log", column.errors);
        }

        translation.material = object.Value();
    }

    Array<MaterialPlatformShader> shaders(allocator_);
    if (auto translated =
            TranslateMaterialPlatform(allocator_, translation, *column.platform, column.quality,
                                      column.statistics, column.errors, &shaders);
        !translated) {
        return translated;
    }

    return MergePlatformShaders(shaders.View(), next_->shaders);
}

Result<void> MaterialPlatformStats::MakeRequest(MaterialPlatformColumn& column) const noexcept {
    // 답도 이 allocator로 만든다. 공급자의 스레드가 창과 모듈보다 오래 쥘 수 있다.
    Allocator& lasting = MaterialShaderAllocator();
    auto request = SharedPtr<shader::ShaderStatisticsRequest>::TryMake(lasting, lasting);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    request.Value()->bundle = column.statistics.bundle;
    request.Value()->renderPaths = sources_.translation.platforms->renderPaths;
    for (const MaterialPlatformShader& item : next_->shaders) {
        if (auto added = request.Value()->slots.TryPushBack(item.slot); !added) {
            return added;
        }
    }

    column.request = SharedPtr<const shader::ShaderStatisticsRequest>(Move(request.Value()));
    return Result<void>::Success();
}

Result<void> MaterialPlatformStats::DropSameInstances(Batch& batch) const noexcept {
    const usize subjects = batch.subjects.Size();
    const usize cells = batch.columns.Size() / subjects;
    if (cells == 0) {
        return Result<void>::Success();
    }

    const auto isSame = [&](usize left, usize right) noexcept {
        for (usize cell = 0; cell < cells; ++cell) {
            const auto& a = batch.columns[batch.ColumnOf(cell, left)].request;
            const auto& b = batch.columns[batch.ColumnOf(cell, right)].request;
            if (!a || !b || !a->IsSame(*b)) {
                return false;
            }
        }

        return true;
    };
    Array<bool> isDropped(allocator_);
    for (usize subject = 0; subject < subjects; ++subject) {
        bool isKnown = false;
        for (usize other = 1; !isKnown && other < subject; ++other) {
            isKnown = !isDropped[other] && isSame(other, subject);
        }

        if (auto added = isDropped.TryPushBack(isKnown); !added) {
            return added;
        }
    }

    for (usize index = batch.columns.Size(); index > 0; --index) {
        if (!isDropped[batch.columns[index - 1].subject]) {
            continue;
        }

        if (auto removed = batch.columns.TryRemoveAt(index - 1); !removed) {
            return removed;
        }

        batch.listedColumns -= index - 1 < batch.listedColumns ? 1 : 0;
    }

    return Result<void>::Success();
}

Result<void> MaterialPlatformStats::FinishBatch() noexcept {
    Batch& batch = *next_;
    // 칸은 모든 대상의 셰이더를 모은 뒤에 정해진다.
    for (MaterialPlatformColumn& column : batch.columns) {
        if (column.IsBroken()) {
            continue;
        }

        if (auto made = MakeRequest(column); !made) {
            return made;
        }
    }

    if (auto dropped = DropSameInstances(batch); !dropped) {
        return dropped;
    }

    shown_ = Move(batch);
    next_.Reset();
    // 앞 결과의 요청을 새것으로 바꾼다. 같은 셰이더의 답은 표에 남아 있다.
    isSubmitted_ = false;
    ++revision_;
    return Result<void>::Success();
}

void MaterialPlatformStats::Submit() noexcept {
    // 올리지 못해도 다음 변경까지 되풀이하지 않는다.
    isSubmitted_ = true;
    // 새 요청에 이미 있는 답을 이번에 읽는다.
    seenAnswers_ = 0;
    Array<SharedPtr<const shader::ShaderStatisticsRequest>> requests(allocator_);
    Result<void> submitted = Result<void>::Success();
    for (const MaterialPlatformColumn& column : shown_.columns) {
        if (submitted && column.request) {
            submitted = requests.TryPushBack(column.request);
        }
    }

    if (submitted) {
        submitted = sources_.table.Submit(client_, requests.View());
    }

    if (submitted) {
        return;
    }

    Log::Error(LogEditorMaterial,
               "The shaders of the material platform stats could not be requested ({Error})",
               ErrorCodeName(submitted.Error()));
    for (MaterialPlatformColumn& column : shown_.columns) {
        if (!column.request) {
            continue;
        }

        // 오지 않을 답을 기다린다고 보이지 않는다.
        column.request = nullptr;
        (void)PushPlatformError("The shaders could not be requested. See the Output Log",
                                column.errors);
    }

    ++revision_;
}

void MaterialPlatformStats::Withdraw() noexcept {
    if (!isSubmitted_) {
        return;
    }

    isSubmitted_ = false;
    if (auto withdrawn = sources_.table.Submit(client_, {}); !withdrawn) {
        Log::Warning(LogEditorMaterial,
                     "The shaders of the material platform stats could not be withdrawn ({Error})",
                     ErrorCodeName(withdrawn.Error()));
    }
}

void MaterialPlatformStats::ReadAnswers() noexcept {
    const uint64 answers = sources_.table.Revision();
    if (answers == seenAnswers_) {
        return;
    }

    // 읽는 사이 또 바뀌면 다음에 다시 본다.
    seenAnswers_ = answers;
    bool isChanged = isServed_ != sources_.table.IsServed();
    isServed_ = sources_.table.IsServed();
    for (MaterialPlatformColumn& column : shown_.columns) {
        if (!column.request) {
            continue;
        }

        SharedPtr<const shader::ShaderStatisticsAnswer> answer =
            sources_.table.Find(*column.request);
        if (answer == column.answer) {
            continue;
        }

        column.answer = Move(answer);
        isChanged = true;
        if (auto read = ReadShaderErrors(column); !read) {
            Log::Warning(LogEditorMaterial,
                         "The shader errors of the material platform stats could not be read "
                         "({Error})",
                         ErrorCodeName(read.Error()));
        }
    }

    revision_ += isChanged ? 1 : 0;
}

Result<void>
MaterialPlatformStats::ReadShaderErrors(MaterialPlatformColumn& column) const noexcept {
    column.shaderErrors.Clear();
    if (!column.answer) {
        return Result<void>::Success();
    }

    StringBuilder<> text(allocator_);
    if (column.answer->error != ErrorCode::None) {
        Result<void> written = text.TryAppendFormat("The shaders could not be compiled ({})",
                                                    ErrorCodeName(column.answer->error));
        return written ? PushPlatformError(text.View(), column.shaderErrors) : Move(written);
    }

    Array<MaterialErrorLine> errors(allocator_);
    for (const shader::MaterialShaderSlotResult& slot : column.answer->report.slots) {
        if (slot.status != shader::MaterialShaderSlotStatus::Failed) {
            continue;
        }

        Array<shader::ShaderDiagnostic> found(allocator_);
        if (auto parsed = shader::ParseShaderDiagnostics(slot.diagnostics.View(), found); !parsed) {
            return parsed;
        }

        auto added =
            AppendMaterialShaderErrors(found.View(), column.statistics.locations.View(), errors);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (!added.Value()) {
            // 컴파일러가 까닭을 적지 않은 실패도 알린다.
            if (auto told = PushPlatformError("A shader could not be compiled. See the Output Log",
                                              column.shaderErrors);
                !told) {
                return told;
            }
        }
    }

    if (errors.IsEmpty()) {
        return Result<void>::Success();
    }

    const MaterialPlatformSources& translation = sources_.translation;
    ObjectRegistry& registry = translation.packages.Registry();
    // 파생 인스턴스의 그래프도 창의 에셋과 같은 머티리얼의 것이다.
    const Result<ObjectHandle> material = FindMaterialPlatformRoot(allocator_, translation);
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    auto borrow = registry.Resolve<Material>(translation.packages.Access(), material.Value());
    auto root = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    for (const MaterialErrorLine& error : errors) {
        if (auto added =
                AddMaterialPlatformError(allocator_, translation, root.Value()->graph,
                                         column.statistics.expandedSites.View(), error.node,
                                         error.message.View(), column.shaderErrors);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
