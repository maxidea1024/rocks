#include "PlantExportSource.h"

#include "PlantAssetAccess.h"
#include "PlantRecordKeeping.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialInstance.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraphExport/PlantPackageGraphs.h>

namespace rocks::plant {

namespace {

constexpr StringView SheetMaterialIdDomain = "Rocks.PlantGraph.InstanceMaterial.v1";

// 그래프의 시트다. 인스턴스의 것과 견준다.
struct GraphSheets {
    explicit GraphSheets(Allocator& allocator) noexcept : resolved(allocator), baked(allocator) {
    }

    PlantResolvedDocument resolved;
    bool isResolved = false;
    // 그래프가 끝까지 구운 시트의 기록이다.
    Array<PlantBarkRecord> baked;
};

// Subgraph로 넣은 그래프의 시트다. 넣은 쪽의 것과 견준다.
struct InsideSheets {
    explicit InsideSheets(Allocator& allocator) noexcept : sheets(allocator) {
    }

    AssetId asset{};
    GraphSheets sheets;
};

bool AreSameBytes(const nodegraph::GraphNode* left, const nodegraph::GraphNode* right) noexcept {
    if (left == nullptr || right == nullptr) {
        return false;
    }

    const Span<const uint8> ours = left->properties.bytes.View();
    const Span<const uint8> theirs = right->properties.bytes.View();
    bool isSame = ours.Size() == theirs.Size();
    for (usize at = 0; isSame && at < ours.Size(); ++at) {
        isSame = ours[at] == theirs[at];
    }

    return isSame;
}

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
          shared_(allocator_), inside_(allocator_), copies_(allocator_) {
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

        return step ? PlaceOutputs() : Move(step);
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
                    if (step) {
                        step = copy.TryCopyFrom(value);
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
        auto read = ReadPlantAsset<PlantGraph>(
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
                return built && out_.isInstance ? ReadShared(graph_.asset, value, shared_)
                                                : Move(built);
            });
        if (!read) {
            return read;
        }

        const AssetId self = out_.isInstance ? graph_.asset : id_;
        PlantPackageGraphs graphs(allocator_, packages_);
        read = out_.resolved.OpenSubgraphs(nodes_, registry, packages_.Access(), self, graphs,
                                           out_.problems);
        if (!read || !shared_.isResolved) {
            return read;
        }

        Array<PlantGraphProblem> problems(allocator_);
        return shared_.resolved.OpenSubgraphs(nodes_, registry, packages_.Access(), self, graphs,
                                              problems);
    }

    // 그래프가 제 값으로 굽는 시트다.
    Result<void> ReadShared(AssetId asset, const PlantGraph& graph, GraphSheets& out) noexcept {
        if (auto copied = CopyPlantRecords(graph.barkSheets, out.baked); !copied) {
            return copied;
        }

        for (usize at = out.baked.Size(); at > 0; --at) {
            const PlantBarkRecord& record = out.baked[at - 1];
            if (record.graph != asset.value || record.fingerprint == ContentHash{}) {
                (void)out.baked.TryRemoveAt(at - 1);
            }
        }

        Array<PlantGraphProblem> problems(allocator_);
        auto built = out.resolved.Build(nodes_, packages_.Registry(), packages_.Access(),
                                        graph.document, graph.parameters.View(), {}, problems);
        out.isResolved = built.IsOk();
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

        return AreSameBytes(FindSourceNode(out_.resolved.Document(), sheet),
                            FindSourceNode(shared_.resolved.Document(), sheet));
    }

    // asset이 제 값으로 굽는 시트다. 그래프를 읽을 수 없으면 빈 것이다.
    Result<const GraphSheets*> SheetsOf(AssetId asset) noexcept {
        using Out = Result<const GraphSheets*>;
        for (const UniquePtr<InsideSheets>& known : inside_) {
            if (known->asset == asset) {
                return Out::Success(&known->sheets);
            }
        }

        auto made = UniquePtr<InsideSheets>::TryMake(allocator_, allocator_);
        if (!made) {
            return Out::Failure(made.Error());
        }

        InsideSheets& added = *made.Value();
        added.asset = asset;
        SoftObjectRef<PlantGraph> reference(allocator_);
        auto step = reference.TryAssign(asset, StringView());
        if (step) {
            auto object = OpenPlantAsset(packages_, reference);
            step = object ? ReadPlantAsset<PlantGraph>(
                                packages_.Registry(), packages_.Access(), object.Value(),
                                [&](const PlantGraph& graph) noexcept {
                                    return ReadShared(asset, graph, added.sheets);
                                })
                          : Result<void>::Failure(object.Error());
        }

        if (!step && step.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(step.Error());
        }

        if (auto kept = inside_.TryPushBack(Move(made.Value())); !kept) {
            return Out::Failure(kept.Error());
        }

        return Out::Success(&added.sheets);
    }

    // Subgraph 안의 시트를 그 그래프가 이미 똑같이 구웠는지다. 그러면 그 머티리얼을 함께 쓴다.
    Result<bool> IsBakedInside(const PlantBarkSheetNode& sheet,
                               const PlantNodeOrigins::Entry& origin) noexcept {
        auto inside = SheetsOf(origin.asset);
        if (!inside) {
            return Result<bool>::Failure(inside.Error());
        }

        const GraphSheets& theirs = *inside.Value();
        return Result<bool>::Success(
            theirs.isResolved &&
            FindPlantRecord(theirs.baked, origin.asset.value, origin.insideNode) != nullptr &&
            AreSameBytes(FindSourceNode(out_.resolved.Document(), sheet.node),
                         FindSourceNode(theirs.resolved.Document(), origin.insideNode)));
    }

    // 이미 든 시트 가운데 sheet와 같은 것의 번호다. 없으면 sheets의 수다.
    usize FindListed(const PlantBarkSheetNode& sheet,
                     const PlantNodeOrigins::Entry* origin) const noexcept {
        const nodegraph::GraphDocument& document = out_.resolved.Document();
        for (usize at = 0; at < out_.sheets.Size(); ++at) {
            const Guid& listed = out_.sheets[at].node;
            if (listed == sheet.node) {
                return at;
            }

            // 한 그래프를 같은 값으로 여러 번 넣었으면 한 번만 굽는다.
            const PlantNodeOrigins::Entry* const other =
                origin != nullptr ? out_.resolved.Origins().Find(listed) : nullptr;
            if (other != nullptr && other->asset == origin->asset &&
                other->insideNode == origin->insideNode &&
                AreSameBytes(FindSourceNode(document, listed),
                             FindSourceNode(document, sheet.node))) {
                return at;
            }
        }

        return out_.sheets.Size();
    }

    // 그래프와 함께 쓰는 시트다. Subgraph 안의 것이면 그래프가 따로 만든 머티리얼을 쓴다.
    Result<void> ShareSheet(const PlantBarkSheetNode& sheet, bool isInside) noexcept {
        if (sheet.settings.material.IsNull()) {
            return Result<void>::Success();
        }

        const PlantBarkRecord* const baked =
            FindPlantRecord(shared_.baked, graph_.asset.value, sheet.node);
        if (baked == nullptr) {
            return Warn("the bark sheet is the one of the plant graph, which has not baked it yet; "
                        "export the plant graph too");
        }

        return isInside && !baked->material.IsNull()
                   ? AddCopy({.node = sheet.node, .material = baked->material.asset})
                   : Result<void>::Success();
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
                const PlantNodeOrigins::Entry* const origin =
                    out_.resolved.Origins().Find(sheet.node);
                if (origin != nullptr) {
                    auto isBaked = IsBakedInside(sheet, *origin);
                    if (!isBaked) {
                        return Result<void>::Failure(isBaked.Error());
                    }

                    if (isBaked.Value()) {
                        continue;
                    }
                }

                if (IsShared(sheet.node)) {
                    if (auto shared = ShareSheet(sheet, origin != nullptr); !shared) {
                        return shared;
                    }

                    continue;
                }

                const usize at = FindListed(sheet, origin);
                if (at < out_.sheets.Size() && out_.sheets[at].node != sheet.node) {
                    if (auto copied = AddCopy({.node = sheet.node, .sheet = at}); !copied) {
                        return copied;
                    }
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

    // 시트를 굽지 않고 머티리얼만 바꿀 노드다.
    struct SheetCopy {
        Guid node{};
        // 이 머티리얼이다. null이면 sheet번째 시트의 것이다.
        AssetId material{};
        usize sheet = 0;
    };

    Result<void> AddCopy(const SheetCopy& copy) noexcept {
        for (const SheetCopy& known : copies_) {
            if (known.node == copy.node) {
                return Result<void>::Success();
            }
        }

        return copies_.TryPushBack(copy);
    }

    // 만들 것의 자리를 정한다. 인스턴스의 것과 Subgraph 안의 시트는 이름과 폴더를 바꾼다.
    Result<void> PlaceOutputs() noexcept {
        if (!out_.isInstance && out_.sheets.IsEmpty()) {
            return Result<void>::Success();
        }

        auto step = NamePlantAsset(service_, id_, ownerPath_);
        if (step && !out_.isInstance) {
            step = graphPath_.TryAssign(ownerPath_.View());
        } else if (step) {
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
            if (step && out_.isInstance) {
                step = Rename(node.settings.folder, node.settings.assetName, folder, suffix,
                              base.View(), "Mesh");
            }
        }

        for (PlantBarkSheetNode& sheet : out_.sheets) {
            const PlantNodeOrigins::Entry* const origin = out_.resolved.Origins().Find(sheet.node);
            PlantSheetMaterial material(allocator_);
            material.isSeparate = out_.isInstance || origin != nullptr;
            // 한 그래프를 여러 번 넣어도 이름이 겹치지 않는다. 노드의 것이라 늘 같다.
            StringBuilder ending(allocator_);
            if (step) {
                step = origin != nullptr
                           ? ending.TryAppendFormat("{}_{:06X}", suffix, sheet.node.low & 0xFFFFFF)
                           : ending.TryAppendFormat("{}", suffix);
            }

            if (step && origin != nullptr && sheet.settings.assetName.IsEmpty()) {
                step = NameInside(origin->asset, sheet.settings.assetName);
            }

            if (step && material.isSeparate) {
                step = Rename(sheet.settings.folder, sheet.settings.assetName, folder,
                              ending.View(), base.View(), "Bark");
            }

            if (step && material.isSeparate) {
                step = PlaceMaterial(sheet, folder, ending.View(), material);
            }

            if (step && !material.id.IsNull() && !material.isThere) {
                step = out_.missingMaterials.TryPushBack(material.id);
            }

            if (step) {
                step = out_.sheetMaterials.TryPushBack(Move(material));
            }
        }

        for (const SheetCopy& copy : copies_) {
            if (!step) {
                break;
            }

            if (!copy.material.IsNull()) {
                step = SetSheetMaterial(copy.node, copy.material, true);
            } else if (const PlantSheetMaterial& made = out_.sheetMaterials[copy.sheet];
                       !made.id.IsNull()) {
                step = SetSheetMaterial(copy.node, made.id, made.isThere);
            }
        }

        return step;
    }

    // Subgraph 안의 시트에 이름이 없으면 그 그래프의 이름에서 짓는다.
    Result<void> NameInside(AssetId graph, String& name) noexcept {
        String path(allocator_);
        if (auto named = NamePlantAsset(service_, graph, path); !named) {
            return named;
        }

        auto parsed = packages_.Layout().ParsePath(path.View());
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        StringBuilder text(allocator_);
        auto made = text.TryAppendFormat("{}_Bark", parsed.Value().Name());
        return made ? name.TryAssign(text.View()) : Move(made);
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
        return step ? SetSheetMaterial(sheet.node, made.id, made.isThere) : Move(step);
    }

    Result<void> SetSheetMaterial(const Guid& sheet, AssetId material, bool isThere) noexcept {
        if (isCheck_ && !isThere) {
            return Result<void>::Success();
        }

        for (const FieldSchema& field : GeneratedType<PlantBarkSheetSettings>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == "material") {
                return out_.resolved.SetMaterial(nodes_, packages_.Registry(), packages_.Access(),
                                                 sheet, field.id, material);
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
    Array<UniquePtr<InsideSheets>> inside_;
    Array<SheetCopy> copies_;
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

Result<void> DescribePlantProblem(AssetService& service, const PlantGraphProblem& problem,
                                  StringBuilder<>& out) noexcept {
    const StringView counted = PlantGraphProblemCounts(problem.kind);
    auto step =
        out.TryAppendFormat("node {}: {}", problem.node, PlantGraphProblemMessage(problem.kind));
    if (step && problem.IsWarning() && !counted.IsEmpty() && problem.count != 0) {
        step = out.TryAppendFormat(" ({} {})", counted, problem.count);
    }

    if (!step || problem.insideAsset.IsNull()) {
        return step;
    }

    String path(out.GetAllocator());
    step = NamePlantAsset(service, problem.insideAsset, path);
    if (step) {
        step = problem.insideNode == Guid{}
                   ? out.TryAppendFormat(" (in {})", path)
                   : out.TryAppendFormat(" (in {}, node {})", path, problem.insideNode);
    }

    return step;
}

Result<void> ReadPlantExportSource(AssetService& service, const PlantGraphNodeRegistry& nodes,
                                   AssetId id, bool isCheck, PlantExportSource& out) noexcept {
    return SourceReader(service, nodes, id, isCheck, out).Run();
}

} // namespace rocks::plant
