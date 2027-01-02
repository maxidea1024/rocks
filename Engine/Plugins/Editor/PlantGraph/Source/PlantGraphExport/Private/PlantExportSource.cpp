#include "PlantExportSource.h"

#include "PlantAssetAccess.h"
#include "PlantRecordKeeping.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialInstance.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraphInstance.generated.h>

namespace rocks::plant {

namespace {

constexpr StringView SheetMaterialIdDomain = "Rocks.PlantGraph.InstanceMaterial.v1";

// 그래프의 시트다. 인스턴스의 것과 견준다.
struct GraphSheets {
    explicit GraphSheets(Allocator& allocator) noexcept : resolved(allocator), baked(allocator) {
    }

    PlantResolvedDocument resolved;
    bool isResolved = false;
    // 그래프가 끝까지 구운 시트의 노드다.
    Array<Guid> baked;
};

const nodegraph::GraphNode* FindSourceNode(const nodegraph::GraphDocument& document,
                                           const Guid& id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

class SourceReader {
public:
    SourceReader(AssetService& service, const PlantGraphNodeRegistry& nodes, AssetId id,
                 bool isCheck, PlantExportSource& out) noexcept
        : service_(service), packages_(service.Packages()), nodes_(nodes), id_(id),
          isCheck_(isCheck), out_(out), allocator_(out.records.GetAllocator()),
          overrides_(allocator_), graph_(allocator_), outputFolder_(allocator_),
          outputSuffix_(allocator_), ownerPath_(allocator_), graphPath_(allocator_),
          shared_(allocator_) {
    }

    Result<void> Run() noexcept {
        auto owner = OpenObject(id_);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        out_.owner = owner.Value();
        auto type = packages_.Registry().AcquireType(packages_.Access(), out_.owner);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        out_.isInstance = type.Value().Id() == GeneratedType<PlantGraphInstance>::Id();
        auto step = Result<void>::Success();
        ObjectHandle graph = out_.owner;
        if (out_.isInstance) {
            step = ReadInstance(graph);
        }

        if (step) {
            step = ReadGraph(graph);
        }

        if (step) {
            step = TellProblems();
        }

        if (step) {
            step = ListPlantExports(nodes_, packages_.Registry(), packages_.Access(),
                                    out_.resolved.Document(), out_.exports);
        }

        if (step) {
            step = ListSheets();
        }

        return step && out_.isInstance ? MoveToInstance() : Move(step);
    }

private:
    Result<ObjectHandle> OpenObject(AssetId id) noexcept {
        auto package = packages_.Open(id);
        return package ? packages_.Registry().FindChild(packages_.Access(), package.Value(), "")
                       : Move(package);
    }

    Result<void> ReadInstance(ObjectHandle& graph) noexcept {
        auto read = ReadPlantAsset<PlantGraphInstance>(
            packages_.Registry(), packages_.Access(), out_.owner,
            [&](const PlantGraphInstance& instance) noexcept {
                auto step = CopyPlantRecords(instance.exports, out_.records);
                if (step) {
                    step = CopyPlantRecords(instance.barkSheets, out_.sheetRecords);
                }

                if (step) {
                    step = graph_.TryAssign(instance.graph);
                }

                if (step) {
                    step = outputFolder_.TryAssign(instance.outputFolder.View());
                }

                if (step) {
                    step = outputSuffix_.TryAssign(instance.outputSuffix.View());
                }

                for (const PlantParameterOverride& value : instance.overrides) {
                    PlantParameterOverride copy(allocator_);
                    copy.id = value.id;
                    copy.type = value.type;
                    copy.number = value.number;
                    if (step) {
                        step = copy.object.TryAssign(value.object);
                    }

                    if (step) {
                        step = overrides_.TryPushBack(Move(copy));
                    }
                }

                return step;
            });
        if (!read) {
            return read;
        }

        if (graph_.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto opened = OpenPlantAsset(packages_, graph_);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        graph = opened.Value();
        return Result<void>::Success();
    }

    Result<void> ReadGraph(ObjectHandle graph) noexcept {
        ObjectRegistry& registry = packages_.Registry();
        return ReadPlantAsset<PlantGraph>(
            registry, packages_.Access(), graph,
            [&](const PlantGraph& value) noexcept -> Result<void> {
                if (!out_.isInstance) {
                    auto copied = CopyPlantRecords(value.exports, out_.records);
                    if (copied) {
                        copied = CopyPlantRecords(value.barkSheets, out_.sheetRecords);
                    }

                    if (!copied) {
                        return copied;
                    }
                }

                auto built =
                    out_.resolved.Build(nodes_, registry, packages_.Access(), value.document,
                                        value.parameters.View(), overrides_.View(), out_.problems);
                return built && out_.isInstance ? ReadShared(value) : Move(built);
            });
    }

    // 그래프가 제 값으로 굽는 시트다.
    Result<void> ReadShared(const PlantGraph& graph) noexcept {
        for (const PlantBarkRecord& record : graph.barkSheets) {
            if (record.graph != graph_.asset.value || record.fingerprint == ContentHash{}) {
                continue;
            }

            if (auto added = shared_.baked.TryPushBack(record.node); !added) {
                return added;
            }
        }

        Array<PlantGraphProblem> problems(allocator_);
        auto built = shared_.resolved.Build(nodes_, packages_.Registry(), packages_.Access(),
                                            graph.document, graph.parameters.View(), {}, problems);
        shared_.isResolved = built.IsOk();
        return built || built.Error() != ErrorCode::OutOfMemory ? Result<void>::Success()
                                                                : Move(built);
    }

    Result<void> Warn(StringView text) noexcept {
        for (const String& warning : out_.warnings) {
            if (warning.View() == text) {
                return Result<void>::Success();
            }
        }

        String warning(allocator_);
        auto made = warning.TryAssign(text);
        return made ? out_.warnings.TryPushBack(Move(warning)) : Move(made);
    }

    Result<void> TellProblems() noexcept {
        for (const PlantGraphProblem& problem : out_.problems) {
            if (!problem.IsWarning()) {
                continue;
            }

            if (auto told = Warn(PlantGraphProblemMessage(problem.kind)); !told) {
                return told;
            }
        }

        return Result<void>::Success();
    }

    // 시트의 설정이 그래프의 것과 같은지다.
    bool IsShared(const Guid& sheet) const noexcept {
        if (!out_.isInstance || !shared_.isResolved) {
            return false;
        }

        const nodegraph::GraphNode* const ours = FindSourceNode(out_.resolved.Document(), sheet);
        const nodegraph::GraphNode* const theirs =
            FindSourceNode(shared_.resolved.Document(), sheet);
        if (ours == nullptr || theirs == nullptr) {
            return false;
        }

        const Span<const uint8> left = ours->properties.bytes.View();
        const Span<const uint8> right = theirs->properties.bytes.View();
        bool isSame = left.Size() == right.Size();
        for (usize at = 0; isSame && at < left.Size(); ++at) {
            isSame = left[at] == right[at];
        }

        return isSame;
    }

    Result<void> ListSheets() noexcept {
        for (usize index = 0; index < out_.exports.Size(); ++index) {
            Array<PlantBarkSheetNode> found(allocator_);
            if (auto listed =
                    ListPlantBarkSheets(nodes_, packages_.Registry(), packages_.Access(),
                                        out_.resolved.Document(), out_.exports[index].node, found);
                !listed) {
                return listed;
            }

            for (PlantBarkSheetNode& sheet : found) {
                if (IsShared(sheet.node)) {
                    if (!sheet.settings.material.IsNull() && !shared_.baked.Contains(sheet.node)) {
                        if (auto told = Warn("the bark sheet is the one of the plant graph, which "
                                             "has not baked it yet; export the plant graph too");
                            !told) {
                            return told;
                        }
                    }

                    continue;
                }

                usize at = 0;
                while (at < out_.sheets.Size() && out_.sheets[at].node != sheet.node) {
                    ++at;
                }

                auto added = out_.sheetUses.TryPushBack({.exportNode = index, .sheet = at});
                if (added && at == out_.sheets.Size()) {
                    added = out_.sheets.TryPushBack(Move(sheet));
                }

                if (!added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 만들 것의 자리를 인스턴스의 것으로 바꾼다.
    Result<void> MoveToInstance() noexcept {
        auto step = NamePlantAsset(service_, id_, ownerPath_);
        if (step) {
            step = NamePlantAsset(service_, graph_.asset, graphPath_);
        }

        if (!step) {
            return step;
        }

        auto owner = packages_.Layout().ParsePath(ownerPath_.View());
        auto graph = packages_.Layout().ParsePath(graphPath_.View());
        if (!owner || !graph) {
            return Result<void>::Failure(!owner ? owner.Error() : graph.Error());
        }

        const StringView folder =
            outputFolder_.IsEmpty() ? owner.Value().Directory() : outputFolder_.View();
        const StringView suffix =
            outputSuffix_.IsEmpty() ? owner.Value().Name() : outputSuffix_.View();
        // 이름이 없는 것의 바탕이다.
        StringBuilder base(allocator_);
        step = outputSuffix_.IsEmpty()
                   ? base.TryAppendFormat("{}", suffix)
                   : base.TryAppendFormat("{}_{}", graph.Value().Name(), suffix);
        for (PlantExportNode& node : out_.exports) {
            if (step) {
                step = Rename(node.settings.folder, node.settings.assetName, folder, suffix,
                              base.View(), "Mesh");
            }
        }

        for (PlantBarkSheetNode& sheet : out_.sheets) {
            if (step) {
                step = Rename(sheet.settings.folder, sheet.settings.assetName, folder, suffix,
                              base.View(), "Bark");
            }

            PlantSheetMaterial material(allocator_);
            if (step) {
                step = PlaceMaterial(sheet, folder, suffix, material);
            }

            if (step && !material.id.IsNull() && !material.isThere) {
                step = out_.missingMaterials.TryPushBack(material.id);
            }

            if (step) {
                step = out_.sheetMaterials.TryPushBack(Move(material));
            }
        }

        return step;
    }

    Result<void> Rename(String& folder, String& name, StringView newFolder, StringView suffix,
                        StringView base, StringView kind) noexcept {
        StringBuilder text(allocator_);
        auto step = name.IsEmpty() ? text.TryAppendFormat("{}_{}", base, kind)
                                   : text.TryAppendFormat("{}_{}", name, suffix);
        if (step) {
            step = name.TryAssign(text.View());
        }

        return step ? folder.TryAssign(newFolder) : Move(step);
    }

    bool IsFree(AssetId id) const noexcept {
        return packages_.Find(id) == nullptr && !service_.Index().FindById(id);
    }

    Result<void> PlaceMaterial(PlantBarkSheetNode& sheet, StringView folder, StringView suffix,
                               PlantSheetMaterial& out) noexcept {
        if (sheet.error != ErrorCode::None || sheet.settings.material.IsNull()) {
            return Result<void>::Success();
        }

        if (auto assigned = out.parent.TryAssign(sheet.settings.material); !assigned) {
            return assigned;
        }

        // 사람이 옮긴 것도 전에 만든 것이면 쓴다.
        const PlantBarkRecord* const record =
            FindPlantRecord(out_.sheetRecords, id_.value, sheet.node);
        const AssetId recorded = record != nullptr ? record->material.asset : AssetId{};
        auto known = service_.Index().FindById(recorded);
        if (!recorded.IsNull() && known &&
            known.Value()->type == GeneratedType<MaterialInstance>::Id()) {
            out.id = recorded;
            out.isThere = true;
            auto named = out.path.TryAssign(known.Value()->path.View());
            return named ? UseMaterial(sheet, out) : Move(named);
        }

        String parentPath(allocator_);
        if (auto named = NamePlantAsset(service_, out.parent.asset, parentPath); !named) {
            return named;
        }

        auto parsed = packages_.Layout().ParsePath(parentPath.View());
        if (!parsed) {
            // 굽는 쪽이 없는 머티리얼을 알린다.
            return parsed.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(parsed.Error())
                                                            : Result<void>::Success();
        }

        StringBuilder path(allocator_);
        PlantExportTarget target(allocator_);
        PlantAssetPlaces places(service_, out.problem);
        auto step = path.TryAppendFormat("{}/{}_{}", folder, parsed.Value().Name(), suffix);
        if (step) {
            step = places.Place(path.View(), target);
        }

        if (step) {
            step = out.path.TryAssign(target.path.View());
        }

        if (!step || places.HasIssue()) {
            return step;
        }

        auto made = NewMaterialId(target.path.View(), sheet.node);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const AssetIndexEntry* entry = nullptr;
        step = places.FindExisting(target, GeneratedType<MaterialInstance>::Id(), entry);
        if (!step || places.HasIssue()) {
            return step;
        }

        if (entry != nullptr) {
            if (entry->id != made.Value()) {
                return places.Stop(PlantExportIssue::NotOurs, target);
            }

            out.id = entry->id;
            out.isThere = true;
        } else {
            // 지워진 것은 같은 번호로 다시 만든다. 그것을 가리키던 메시가 끊기지 않는다.
            out.id = !recorded.IsNull() && IsFree(recorded) ? recorded : made.Value();
        }

        return UseMaterial(sheet, out);
    }

    // 기록을 남기지 못했어도 다음에 우리 것인 줄 안다.
    Result<AssetId> NewMaterialId(StringView path, const Guid& node) const noexcept {
        auto parsed = packages_.Layout().ParsePath(path);
        if (!parsed) {
            return Result<AssetId>::Failure(parsed.Error());
        }

        const StringView key = parsed.Value().Key();
        const GuidByteArray owner = GuidBytes(id_.value);
        const GuidByteArray sheet = GuidBytes(node);
        const Span<const uint8> parts[] = {
            owner.View(), sheet.View(),
            Span<const uint8>(reinterpret_cast<const uint8*>(key.Data()), key.ByteCount())};
        return Result<AssetId>::Success(AssetId{DeriveGuid(SheetMaterialIdDomain, parts)});
    }

    // 줄기가 이 머티리얼을 쓰게 문서를 고친다.
    Result<void> UseMaterial(PlantBarkSheetNode& sheet, const PlantSheetMaterial& made) noexcept {
        auto step = sheet.settings.material.TryAssign(made.id, StringView());
        if (!step || (isCheck_ && !made.isThere)) {
            return step;
        }

        for (const FieldSchema& field : GeneratedType<PlantBarkSheetSettings>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == "material") {
                return out_.resolved.SetMaterial(nodes_, packages_.Registry(), packages_.Access(),
                                                 sheet.node, field.id, made.id);
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    AssetService& service_;
    EditorPackageSet& packages_;
    const PlantGraphNodeRegistry& nodes_;
    AssetId id_;
    bool isCheck_;
    PlantExportSource& out_;
    Allocator& allocator_;
    Array<PlantParameterOverride> overrides_;
    SoftObjectRef<PlantGraph> graph_;
    String outputFolder_;
    String outputSuffix_;
    String ownerPath_;
    String graphPath_;
    GraphSheets shared_;
};

} // namespace

Result<void> NamePlantAsset(AssetService& service, AssetId asset, String& out) noexcept {
    if (auto entry = service.Index().FindById(asset); entry) {
        return out.TryAssign(entry.Value()->path.View());
    }

    const EditorPackageInfo* const info = service.Packages().Find(asset);
    if (info != nullptr) {
        return out.TryAssign(info->logicalPath.View());
    }

    out.Clear();
    return Result<void>::Success();
}

Result<void> ReadPlantExportSource(AssetService& service, const PlantGraphNodeRegistry& nodes,
                                   AssetId id, bool isCheck, PlantExportSource& out) noexcept {
    return SourceReader(service, nodes, id, isCheck, out).Run();
}

} // namespace rocks::plant
