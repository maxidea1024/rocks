#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphExport.h"

#include "EditorTextureGraphLog.h"
#include "TextureAssetLoader.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <GraphView/GraphSessionModel.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureGraphGpu/TextureGraphGpuQueue.h>
#include <TextureGraphTools/TextureGraphEvaluator.h>
#include <TextureGraphTools/TextureGraphOutput.h>
#include <TextureGraphTools/TextureOutputEncode.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureGraphEvaluator;
using texturegraph::TextureGraphOutput;

// 내보낼 텍스처 하나다.
struct ExportedTexture {
    explicit ExportedTexture(Allocator& allocator) noexcept : path(allocator), texels(allocator) {
    }

    String path;
    texturegraph::TextureOutputFormat format;
    TextureSource source;
    Array<uint8> texels;
    // 이미 있는 에셋이다(없으면 null id).
    AssetId existing{};
    ObjectHandle object{};
};

void WriteTexture(const ExportedTexture& exported, Texture& texture) noexcept {
    texture.source = exported.source;
    texture.compressionSettings = exported.format.compression;
    texture.srgb = exported.format.srgb ? 1 : 0;
}

// 출력 하나를 계산한다. GPU로 하지 못하면 CPU로 한다.
Result<void> EvaluateOutput(Allocator& allocator, const TextureGraphOutput& output,
                            TextureGraphEvaluator& evaluator,
                            texturegraph::TextureGraphGpuQueue* gpu,
                            texturegraph::TextureImage& image,
                            texturegraph::TextureGraphProblem& problem) noexcept {
    // 이보다 큰 그림은 중간 그림까지 두면 장치 메모리를 1 GiB 넘게 쓴다.
    constexpr uint32 MaxGpuSize = 4096;
    if (gpu != nullptr && gpu->IsSupported() && output.width <= MaxGpuSize &&
        output.height <= MaxGpuSize) {
        texturegraph::TextureGraphProgram program(allocator);
        auto recorded =
            evaluator.Record(output.node, 0, output.width, output.height, program, problem);
        if (!recorded) {
            return recorded;
        }

        if (program.IsConstant()) {
            return image.TrySetConstant(program.color);
        }

        auto computed = gpu->RunAndWait(Move(program), image);
        if (computed) {
            return computed;
        }

        Log::Warning(LogEditorTextureGraph,
                     "The texture '{Name}' is computed on the CPU because the GPU failed ({Error})",
                     output.name.View(), ErrorCodeName(computed.Error()));
    }

    return evaluator.Evaluate(output.node, 0, output.width, output.height, image, problem);
}

bool IsSkipped(const TextureGraphExportArgs& args, Guid output) noexcept {
    for (const Guid skipped : args.skipped) {
        if (skipped == output) {
            return true;
        }
    }

    return false;
}

Result<void> EvaluateOutputs(Allocator& allocator, const TextureGraphExportArgs& args,
                             StringView basePath, Array<ExportedTexture>& out,
                             texturegraph::TextureGraphProblem& problem) noexcept {
    auto read = args.model.Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    // 미리보기와 달리 원본 크기 그대로 읽는다.
    TextureAssetLoader loader(allocator, args.session.Packages(), 0, args.bakery);
    TextureGraphEvaluator evaluator(allocator, args.nodes);
    evaluator.SetLoader(&loader);
    evaluator.SetScheduler(args.scheduler);
    if (auto opened = evaluator.Open(read.Value().Document(), problem); !opened) {
        return opened;
    }

    Array<TextureGraphOutput> outputs(allocator);
    if (auto collected = evaluator.CollectOutputs(outputs, problem); !collected) {
        return collected;
    }

    for (const TextureGraphOutput& output : outputs) {
        if (IsSkipped(args, output.node)) {
            continue;
        }

        ExportedTexture exported(allocator);
        exported.format = texturegraph::TextureOutputFormatOf(output.kind);
        exported.source.format = exported.format.source;
        exported.source.sizeX = output.width;
        exported.source.sizeY = output.height;
        exported.source.numSlices = 1;
        texturegraph::TextureImage image(allocator);
        Result<void> done = EvaluateOutput(allocator, output, evaluator, args.gpu, image, problem);
        if (done) {
            done = texturegraph::EncodeTextureOutput(image, output.width, output.height,
                                                     exported.format, exported.texels);
        }

        if (done) {
            done = exported.path.TryAssign(basePath);
        }

        if (done) {
            done = exported.path.TryAppend("_");
        }

        if (done) {
            done = exported.path.TryAppend(output.name.View());
        }

        if (done) {
            done = out.TryPushBack(Move(exported));
        }

        if (!done) {
            return done;
        }
    }

    return out.IsEmpty() ? Result<void>::Failure(ErrorCode::NotFound) : Result<void>::Success();
}

// 이미 있는 에셋을 찾아 연다. 바꿔도 되는 텍스처인지 본다.
Result<void> OpenExisting(Allocator& allocator, EditorPackageSet& packages,
                          ExportedTexture& exported, bool& nameTaken) noexcept {
    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto path = ParseLogicalPath(allocator, exported.path.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto entry = index->FindByPath(path.Value());
    if (!entry) {
        return entry.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(entry.Error());
    }

    // 파일에서 임포트한 텍스처는 다시 임포트하면 이 그림이 사라지므로 바꾸지 않는다.
    const AssetId id = entry.Value()->id;
    if (entry.Value()->type != ObjectTypeIdOf<Texture2D>() || entry.Value()->importRecord.present) {
        nameTaken = true;
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (packages.Find(id) == nullptr) {
        if (auto opened = packages.Open(id); !opened) {
            return Result<void>::Failure(opened.Error());
        }
    }

    auto object = packages.Registry().FindChild(packages.Access(), packages.Find(id)->package, "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    exported.existing = id;
    exported.object = object.Value();
    return Result<void>::Success();
}

Result<void> CreateTexture(Allocator& allocator, EditorAssetSession& session,
                           ExportedTexture& exported) noexcept {
    const auto fill = [&exported](const AssetCreateInitArgs& args) noexcept {
        auto bulk = args.packages.StageBulk(args.asset, Move(exported.texels));
        if (!bulk) {
            return Result<void>::Failure(bulk.Error());
        }

        exported.source.bulk = bulk.Value();
        return WriteObject<Texture>(args.packages.Registry(), args.packages.Access(), args.object,
                                    [&exported](Texture& texture) noexcept {
                                        WriteTexture(exported, texture);
                                        return Result<void>::Success();
                                    });
    };
    const auto init =
        AssetCreateInitializer::CreateLambda([&fill](const AssetCreateInitArgs& args) noexcept {
            auto filled = fill(args);
            if (!filled && args.failure != nullptr) {
                *args.failure = AssetDiagnostic{};
                args.failure->error = filled.Error();
                args.failure->asset = args.asset;
            }

            return filled;
        });
    AssetOperationReport report(allocator);
    auto created = session.CreateAsset(exported.path.View(), ObjectTypeIdOf<Texture2D>(), init,
                                       report, AssetNameChoice::Exact);
    if (!created) {
        Log::Error(LogEditorTextureGraph,
                   "The texture '{Path}' could not be created ({Error}, {Diagnostic})",
                   exported.path.View(), ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
    }

    return created;
}

// 있는 텍스처를 실행 취소 기록 하나로 모두 바꾼다.
Result<void> UpdateTextures(Allocator& allocator, const TextureGraphExportArgs& args,
                            Array<ExportedTexture>& textures, uint32& updated) noexcept {
    EditorPackageSet& packages = args.session.Packages();
    Array<ObjectHandle> objects(allocator);
    for (const ExportedTexture& exported : textures) {
        if (!exported.object.IsNull()) {
            if (auto added = objects.TryPushBack(exported.object); !added) {
                return added;
            }
        }
    }

    if (objects.IsEmpty()) {
        return Result<void>::Success();
    }

    bool reverted = true;
    Result<void> done = Result<void>::Success();
    usize staged = 0;
    for (; staged < textures.Size() && done; ++staged) {
        ExportedTexture& exported = textures[staged];
        if (exported.object.IsNull()) {
            continue;
        }

        auto bulk = packages.StageBulk(exported.existing, Move(exported.texels));
        if (!bulk) {
            done = Result<void>::Failure(bulk.Error());
            break;
        }

        exported.source.bulk = bulk.Value();
    }

    if (done) {
        done = EditRecorded(args.history, packages, "Export Textures", objects.View(),
                            RecordedWrite::CreateLambda([&]() noexcept {
                                for (const ExportedTexture& exported : textures) {
                                    if (exported.object.IsNull()) {
                                        continue;
                                    }

                                    auto written = WriteObject<Texture>(
                                        packages.Registry(), packages.Access(), exported.object,
                                        [&exported](Texture& texture) noexcept {
                                            WriteTexture(exported, texture);
                                            return Result<void>::Success();
                                        });
                                    if (!written) {
                                        return written;
                                    }
                                }

                                return Result<void>::Success();
                            }),
                            &reverted);
    }

    if (done) {
        updated = static_cast<uint32>(objects.Size());
        return done;
    }

    for (usize at = 0; reverted && at < staged; ++at) {
        if (!textures[at].object.IsNull()) {
            (void)packages.UnstageBulk(textures[at].existing, textures[at].source.bulk);
        }
    }

    return done;
}

} // namespace

Result<void> ExportTextureGraph(Allocator& allocator, const TextureGraphExportArgs& args,
                                TextureGraphExportResult& result) noexcept {
    result = {};
    EditorPackageSet& packages = args.session.Packages();
    const AssetIndex* index = packages.Index();
    auto entry = index != nullptr ? index->FindById(args.graph)
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotReady);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    // 여는 동안 색인이 바뀔 수 있어 먼저 옮겨 적는다.
    String path(allocator);
    if (auto copied = path.TryAssign(entry.Value()->path.View()); !copied) {
        return copied;
    }

    Array<ExportedTexture> textures(allocator);
    if (auto evaluated = EvaluateOutputs(allocator, args, path.View(), textures, result.problem);
        !evaluated) {
        return evaluated;
    }

    for (ExportedTexture& exported : textures) {
        if (auto opened = OpenExisting(allocator, packages, exported, result.nameTaken); !opened) {
            Log::Error(LogEditorTextureGraph,
                       "The texture '{Path}' could not be replaced ({Error})", exported.path.View(),
                       ErrorCodeName(opened.Error()));
            return opened;
        }
    }

    if (auto updated = UpdateTextures(allocator, args, textures, result.updated); !updated) {
        return updated;
    }

    for (ExportedTexture& exported : textures) {
        if (!exported.object.IsNull()) {
            continue;
        }

        if (auto created = CreateTexture(allocator, args.session, exported); !created) {
            return created;
        }

        ++result.created;
    }

    return Result<void>::Success();
}

Result<void> ListTextureGraphOutputs(Allocator& allocator, const TextureGraphExportArgs& args,
                                     Array<TextureGraphOutput>& out,
                                     texturegraph::TextureGraphProblem& problem) noexcept {
    auto read = args.model.Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    TextureAssetLoader loader(allocator, args.session.Packages(), 0, args.bakery);
    TextureGraphEvaluator evaluator(allocator, args.nodes);
    evaluator.SetLoader(&loader);
    auto opened = evaluator.Open(read.Value().Document(), problem);
    return opened ? evaluator.CollectOutputs(out, problem) : Move(opened);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
