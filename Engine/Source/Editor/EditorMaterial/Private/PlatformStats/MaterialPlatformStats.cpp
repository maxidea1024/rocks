#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformStats.h"

#include "../EditorMaterialLog.h"
#include "../MaterialDiagnosticPlace.h"
#include "../MaterialShaderReport.h"
#include "MaterialPlatformChoice.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectRegistry.h>
#include <RendererShaders/RendererShaderTypes.h>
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

// 셰이더를 만들 정점 입력이다. StaticMesh는 늘 있다(미리보기와 레벨의 기본 메시).
Result<void> CollectPlatformVertexInputs(NamePool& names, const AssetIndex& index,
                                         const MaterialTranslationPrepared& prepared,
                                         Array<shader::VertexInputTypeId>& out) noexcept {
    Result<void> collected =
        CollectMaterialVertexInputs(names, *prepared.Root(), &index, prepared.RootId(), out);
    if (collected) {
        collected = AddImpliedVertexInputs(out);
    }

    return collected ? AddVertexInputOnce(out, render::StaticMeshVertexInputName.hash)
                     : Move(collected);
}

} // namespace

MaterialPlatformStats::MaterialPlatformStats(Allocator& allocator, Sources&& sources) noexcept
    : allocator_(allocator), sources_(Move(sources)), client_(sources_.table.AddClient()),
      shown_(allocator) {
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
    return {.materialName = shown_.materialName.View(),
            .shaders = shown_.shaders.View(),
            .columns = shown_.columns.View(),
            .hasPlatform = shown_.hasPlatform,
            .hasQuality = shown_.hasQuality,
            .isServed = isServed_};
}

bool MaterialPlatformStats::IsWorking() const noexcept {
    if (next_ || startedMaterial_ == 0) {
        return true;
    }

    for (const MaterialPlatformColumn& column : shown_.columns) {
        if (column.IsWaiting()) {
            return true;
        }
    }

    return false;
}

bool MaterialPlatformStats::WantsBatch(uint64 materialRevision, uint64 now) const noexcept {
    if (materialRevision == 0) {
        return false;
    }

    // 고른 것을 바꾸면 하던 것을 버리고 바로 시작한다.
    if (startedMaterial_ == 0 || sources_.choice.Revision() != startedChoice_) {
        return true;
    }

    // 하던 것은 끝낸다. 편집마다 버리면 열이 많을 때 끝나지 않는다.
    return !next_ && materialRevision != startedMaterial_ &&
           now - startedAt_ >= RestartIntervalNanoseconds;
}

bool MaterialPlatformStats::NeedsFrames(uint64 materialRevision, bool canRead, bool isShown,
                                        uint64 now) const noexcept {
    if (client_ == 0) {
        return false;
    }

    if (!isShown) {
        return isSubmitted_;
    }

    return (canRead && (next_ || WantsBatch(materialRevision, now))) ||
           (!next_ && startedMaterial_ != 0 && !isSubmitted_) ||
           sources_.table.Revision() != seenAnswers_;
}

void MaterialPlatformStats::Update(uint64 materialRevision, bool canRead, bool isShown,
                                   uint64 now) noexcept {
    if (client_ == 0) {
        return;
    }

    if (!isShown) {
        Withdraw();
        return;
    }

    if (canRead && WantsBatch(materialRevision, now)) {
        // 실패해도 다음 변경까지 되풀이하지 않는다.
        startedMaterial_ = materialRevision;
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
        FinishBatch();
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
    if (sources_.readName.IsBound() && !sources_.readName.Execute(batch.materialName)) {
        batch.materialName.Clear();
    }

    for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
        batch.hasQuality = batch.hasQuality || sources_.choice.IsShown(quality);
    }

    for (const MaterialPlatform& platform : sources_.platforms->items) {
        if (!sources_.choice.IsShown(platform)) {
            continue;
        }

        batch.hasPlatform = true;
        for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
            if (!sources_.choice.IsShown(quality)) {
                continue;
            }

            MaterialPlatformColumn column(allocator_);
            column.platform = &platform;
            column.quality = quality;
            if (auto added = batch.columns.TryPushBack(Move(column)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialPlatformStats::TranslateColumn(MaterialPlatformColumn& column) noexcept {
    ++translations_;
    const auto fail = [&column](ErrorCode error) noexcept {
        Log::Warning(LogEditorMaterial,
                     "The material could not be translated for its platform stats ({Error})",
                     ErrorCodeName(error));
        StringBuilder<> text(column.errors.GetAllocator());
        Result<void> written =
            text.TryAppendFormat("The material could not be translated ({})", ErrorCodeName(error));
        return written ? PushPlatformError(text.View(), column.errors) : Move(written);
    };
    ObjectRegistry& registry = sources_.packages.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return fail(ErrorCode::NotReady);
    }

    // 연 의존 패키지는 열어 둔다(MaterialDiagnosis와 같다).
    uint64 opens = 0;
    EditorDependencyOpener opener(sources_.packages, opens);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = sources_.packages.Access(), .opener = &opener};
    MaterialTranslationPrepared prepared(allocator_);
    if (auto ready = prepared.Prepare(gather, sources_.catalog, sources_.material); !ready) {
        return fail(ready.Error());
    }

    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    if (!HasMaterialOutput(document, *names)) {
        return PushPlatformError(MissingMaterialOutputMessage, column.errors);
    }

    Array<shader::VertexInputTypeId> inputs(allocator_);
    if (auto collected = CollectPlatformVertexInputs(*names, sources_.index, prepared, inputs);
        !collected) {
        return fail(collected.Error());
    }

    if (next_->shaders.IsEmpty()) {
        if (auto listed =
                CollectMaterialPlatformShaders(prepared.Traits(), inputs.View(), next_->shaders);
            !listed) {
            return listed;
        }
    }

    const MaterialPlatform& platform = *column.platform;
    if (auto built = BuildMaterialPlatformStatistics(
            allocator_,
            {.names = *names,
             .catalog = sources_.catalog,
             .prepared = prepared,
             .formatId = platform.facts.FormatId(),
             .target = sources_.platforms->TargetOf(platform, column.quality),
             .vertexInputTypes = inputs.View()},
            column.statistics);
        !built) {
        return fail(built.Error());
    }

    for (const nodegraph::GraphDiagnostic& error : column.statistics.errors.items) {
        if (auto added =
                AddError(document, column, error.node, error.message.View(), column.errors);
            !added) {
            return added;
        }
    }

    return column.IsBroken() ? Result<void>::Success() : MakeRequest(column);
}

Result<void> MaterialPlatformStats::MakeRequest(MaterialPlatformColumn& column) const noexcept {
    auto request = SharedPtr<shader::ShaderStatisticsRequest>::TryMake(allocator_, allocator_);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    request.Value()->bundle = column.statistics.bundle;
    request.Value()->renderPaths = sources_.platforms->renderPaths;
    for (const MaterialPlatformShader& item : next_->shaders) {
        if (auto added = request.Value()->slots.TryPushBack(item.slot); !added) {
            return added;
        }
    }

    column.request = SharedPtr<const shader::ShaderStatisticsRequest>(Move(request.Value()));
    return Result<void>::Success();
}

Result<void> MaterialPlatformStats::AddError(const nodegraph::GraphDocument& document,
                                             const MaterialPlatformColumn& column, Guid node,
                                             StringView message,
                                             Array<String>& out) const noexcept {
    const MaterialDiagnosticSite site =
        FindMaterialSite(column.statistics.expandedSites.View(), node);
    StringBuilder<> text(allocator_);
    if (const nodegraph::GraphNode* found = FindMaterialNode(document, site.node).node) {
        const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
        nodegraph::GraphNodeTitle title(allocator_);
        if (auto read = ReadMaterialNodeTitle(allocator_, sources_.titles, view, *found, title);
            !read) {
            return read;
        }

        if (auto written = text.TryAppendFormat("{}: ", title.name.View()); !written) {
            return written;
        }
    }

    if (auto written = text.TryAppendFormat("{}{}", site.path, message); !written) {
        return written;
    }

    return PushPlatformError(text.View(), out);
}

void MaterialPlatformStats::FinishBatch() noexcept {
    shown_ = Move(*next_);
    next_.Reset();
    // 앞 결과의 요청을 새것으로 바꾼다. 같은 셰이더의 답은 표에 남아 있다.
    isSubmitted_ = false;
    ++revision_;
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
        if (auto parsed = shader::ParseShaderDiagnostics(slot.diagnostics.View(), found);
            !parsed) {
            return parsed;
        }

        auto added = AppendMaterialShaderErrors(found.View(), column.statistics.locations.View(),
                                                errors);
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

    ObjectRegistry& registry = sources_.packages.Registry();
    auto borrow = registry.Resolve<Material>(sources_.packages.Access(), sources_.material);
    auto root = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    for (const MaterialErrorLine& error : errors) {
        if (auto added = AddError(root.Value()->graph, column, error.node, error.message.View(),
                                  column.shaderErrors);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
