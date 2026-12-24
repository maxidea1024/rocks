#include <Renderer/PolytePageStreaming.h>

#include "StreamReadSignal.h"

#include <Base/Endian.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PolyteData/PolyteTables.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteLayout.h>

// Polyte page 스트리밍이다(Docs/Design/Polyte 4.1절과 4.4절).
namespace rocks::render {

namespace {

constexpr uint32 PolyteNoUnit = NumericLimits<uint32>::Max();
constexpr uint32 PolyteLeafWordBits = 32;
// 노드 번호를 uint4 원소 번호로 셀 수 있는 상한이다.
constexpr uint32 PolyteMaxSceneNodes =
    NumericLimits<uint32>::Max() / polyte_layout::PolyteNodeUint4Count;

static_assert(polyte_layout::PolyteNodeWords == PolyteHierarchyNodeWords);
static_assert(polyte_layout::PolytePlaceUnitShift == PolytePlacePageShift &&
              polyte_layout::PolytePlaceClusterBits == PolytePlaceClusterMask);
static_assert(polyte_layout::PolyteRootPageWords / polyte_layout::PolyteClusterWords <=
              polyte_layout::PolyteLeafWordsPerUnit * PolyteLeafWordBits);

uint32 PolytePlace(uint32 unit, uint32 cluster) noexcept {
    return (unit << polyte_layout::PolytePlaceUnitShift) | cluster;
}

} // namespace

enum class PolytePageStreaming::PageState : uint8 {
    Absent,
    Reading,
    Resident,
    Failed
};

struct PolytePageStreaming::Mesh {
    Mesh(Allocator& allocator, Array<uint32>&& words, const PolyteTablesView& view) noexcept
        : tableWords(Move(words)), tables(view), rootPages(allocator), pageBytes(allocator),
          pageUnits(allocator), pageStates(allocator), missingParts(allocator) {
    }

    bool IsRoot(uint32 page) const noexcept {
        return page < tables.Counts().rootPages;
    }

    // 표의 word다. tables가 빌린다(배열을 옮겨도 자료의 주소는 그대로다).
    Array<uint32> tableWords;
    PolyteTablesView tables;
    // GPU 자원을 잃었을 때 다시 올린다.
    Array<uint8> rootPages;
    Array<uint32> pageBytes;
    // page마다의 자리와 상태, 묶음마다의 아직 없는 조각 수다.
    Array<uint32> pageUnits;
    Array<PageState> pageStates;
    Array<uint32> missingParts;
    uint32 sectionCount = 0;
    uint32 format = 0;
    uint32 firstNode = 0;
    uint32 meshIndex = 0;
    // 다음에 읽을 page와, 진행 중인 읽기 수다.
    uint32 nextPage = 0;
    uint32 reads = 0;
    uint64 revision = 0;
    RenderStreamSource* source = nullptr;
    bool tracked = true;
    bool ready = false;
    bool failureReported = false;
};

// complete가 올 때까지 옮기지 않는다.
struct PolytePageStreaming::Read {
    explicit Read(Allocator& allocator) noexcept : buffer(allocator) {
    }

    RenderStreamRead read;
    StreamReadSignal signal;
    Array<uint8> buffer;
    uint32 row = 0;
    uint32 page = 0;
    uint32 attempts = 0;
    bool inFlight = false;
    // Cancel했다(끝나면 버린다).
    bool cancelled = false;
};

PolytePageStreaming::PolytePageStreaming(Allocator& allocator) noexcept
    : allocator_(&allocator), pages_(allocator), meshes_(allocator), freeRows_(allocator),
      rowOfMesh_(allocator), reads_(allocator), nodeRanges_(allocator, PolyteMaxSceneNodes),
      hierarchy_(allocator), leaves_(allocator), meshRows_(allocator), dirtyNodes_(allocator),
      dirtyLeaves_(allocator), dirtyMeshes_(allocator), uploads_(allocator),
      uploadData_(allocator) {
}

PolytePageStreaming::~PolytePageStreaming() noexcept {
    for (UniquePtr<Read>& read : reads_) {
        if (read->inFlight) {
            meshes_[read->row]->source->Cancel(read->read);
        }
    }

    // complete를 기다린다(완료 event — 소스가 반드시 한 번 부른다).
    for (UniquePtr<Read>& read : reads_) {
        if (read->inFlight) {
            WaitStreamRead(read->signal);
        }
    }

    for (UniquePtr<Mesh>& mesh : meshes_) {
        if (mesh != nullptr && mesh->source != nullptr) {
            mesh->source->OnRendererReleased();
        }
    }
}

Result<void> PolytePageStreaming::Track(uint32 meshIndex,
                                        const RenderMeshPolyteDesc& desc) noexcept {
    if (RowOf(meshIndex) != NoPolyteMesh) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Array<uint32> words(*allocator_);
    if (auto sized = words.TryResize(desc.tables.Size() / sizeof(uint32)); !sized) {
        return sized;
    }

    for (usize index = 0; index < words.Size(); ++index) {
        words[index] = LoadLittleEndian<uint32>(desc.tables.Data() + index * sizeof(uint32));
    }

    auto opened = PolyteTablesView::Open(words.View(), desc.counts);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const PolyteTablesView tables = opened.Value();
    for (uint32 page = 0; page < desc.counts.pages; ++page) {
        // 머리가 page 안에 들어야 한다. 잎 bit 자리의 상한도 이것이 지킨다.
        const uint64 used =
            polyte_layout::PolytePageHeaderWords +
            uint64{tables.Page(page).clusterCount} * polyte_layout::PolyteClusterWords;
        if (used * sizeof(uint32) > desc.pageBytes[page]) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    auto made = UniquePtr<Mesh>::TryMake(*allocator_, *allocator_, Move(words), tables);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Mesh& mesh = *made.Value();
    const PolyteTableCounts& counts = mesh.tables.Counts();
    if (auto copied = mesh.rootPages.TryAppend(desc.rootPages); !copied) {
        return copied;
    }

    if (auto copied = mesh.pageBytes.TryAppend(desc.pageBytes); !copied) {
        return copied;
    }

    if (auto sized = mesh.pageUnits.TryResize(counts.pages); !sized) {
        return sized;
    }

    if (auto sized = mesh.pageStates.TryResize(counts.pages); !sized) {
        return sized;
    }

    if (auto sized = mesh.missingParts.TryResize(counts.groups); !sized) {
        return sized;
    }

    if (auto reserved = rowOfMesh_.TryEnsureCapacity(usize{meshIndex} + 1); !reserved) {
        return reserved;
    }

    // 새 행이면 표와 빈 행 목록의 자리를 함께 잡는다(지울 때 할당하지 않는다).
    if (freeRows_.IsEmpty()) {
        const usize rows = meshes_.Size() + 1;
        if (auto grown = meshes_.TryEnsureCapacity(rows); !grown) {
            return grown;
        }

        if (auto grown = freeRows_.TryEnsureCapacity(rows); !grown) {
            return grown;
        }

        if (auto grown = meshRows_.TryResize(rows); !grown) {
            return grown;
        }

        (void)freeRows_.TryPushBack(static_cast<uint32>(meshes_.Size()));
        (void)meshes_.TryPushBack(UniquePtr<Mesh>());
    }

    if (auto reserved = dirtyMeshes_.Reserve(1); !reserved) {
        return reserved;
    }

    if (auto reserved = dirtyNodes_.Reserve(counts.nodes); !reserved) {
        return reserved;
    }

    auto nodes = nodeRanges_.Allocate(counts.nodes);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    const usize hierarchyWords = usize{nodeRanges_.Size()} * PolyteHierarchyNodeWords;
    if (hierarchy_.Size() < hierarchyWords) {
        if (auto grown = hierarchy_.TryResize(hierarchyWords); !grown) {
            nodeRanges_.Free(nodes.Value(), counts.nodes);
            return grown;
        }
    }

    using namespace polyte_layout;
    mesh.sectionCount = desc.sectionCount;
    mesh.format = (static_cast<uint32>(desc.positionPrecision) + PolytePrecisionBias) |
                  (desc.normalBits << PolyteMeshNormalBitsShift) |
                  (desc.tangentBits << PolyteMeshTangentBitsShift) |
                  (desc.texCoordChannels << PolyteMeshUvChannelsShift) |
                  ((desc.colors ? 1u : 0u) << PolyteMeshColorsShift);
    mesh.firstNode = nodes.Value();
    mesh.meshIndex = meshIndex;
    mesh.source = desc.source;
    const Span<const uint32> source = mesh.tables.HierarchyWords();
    uint32* target = hierarchy_.Data() + usize{mesh.firstNode} * PolyteHierarchyNodeWords;
    for (usize index = 0; index < source.Size(); ++index) {
        target[index] = source[index];
    }

    for (uint32 node = 0; node < counts.nodes; ++node) {
        uint32* words = target + usize{node} * PolyteHierarchyNodeWords;
        for (uint32 child = 0; child < PolyteNodeChildren; ++child) {
            // 안쪽 칸이 가리키는 번호를 메시 안 번호에서 표 전체의 번호로 바꾼다.
            if ((words[PolyteNodeChildInfo + child * 2 + 1] & PolyteNodeInterior) != 0) {
                words[PolyteNodeBoxExtent + child * 4 + 3] += mesh.firstNode;
            }
        }

        (void)dirtyNodes_.Mark(mesh.firstNode + node);
    }

    ReleasePages(mesh);
    const uint32 row = freeRows_.Last();
    (void)freeRows_.TryPopBack();
    EncodeRow(row, mesh);
    while (rowOfMesh_.Size() <= meshIndex) {
        (void)rowOfMesh_.TryPushBack(NoPolyteMesh);
    }

    rowOfMesh_[meshIndex] = row;
    meshes_[row] = Move(made.Value());
    ++liveMeshes_;
    return Result<void>::Success();
}

void PolytePageStreaming::Untrack(uint32 meshIndex) noexcept {
    const uint32 row = RowOf(meshIndex);
    if (row == NoPolyteMesh) {
        return;
    }

    Mesh& mesh = *meshes_[row];
    rowOfMesh_[meshIndex] = NoPolyteMesh;
    --liveMeshes_;
    for (UniquePtr<Read>& read : reads_) {
        if (read->row == row && read->inFlight && !read->cancelled) {
            read->cancelled = true;
            mesh.source->Cancel(read->read);
        }
    }

    // 이 행과 계층을 읽는 인스턴스는 남지 않았으므로 GPU의 옛 값은 그대로 둔다.
    ReleasePages(mesh);
    nodeRanges_.Free(mesh.firstNode, mesh.tables.Counts().nodes);
    mesh.tracked = false;
    ++releasing_;
    if (mesh.reads == 0) {
        RemoveRow(row);
    }
}

uint32 PolytePageStreaming::RowOf(uint32 meshIndex) const noexcept {
    return meshIndex < rowOfMesh_.Size() ? rowOfMesh_[meshIndex] : NoPolyteMesh;
}

bool PolytePageStreaming::IsReady(uint32 row) const noexcept {
    return row < meshes_.Size() && meshes_[row] != nullptr && meshes_[row]->ready;
}

uint64 PolytePageStreaming::RevisionOf(uint32 row) const noexcept {
    return IsReady(row) ? meshes_[row]->revision : 0;
}

uint32 PolytePageStreaming::MaxHierarchyDepth() const noexcept {
    uint32 depth = 0;
    for (const UniquePtr<Mesh>& mesh : meshes_) {
        if (mesh != nullptr && mesh->ready) {
            depth = math::Max(depth, mesh->tables.HierarchyDepth());
        }
    }

    return depth;
}

// 자리를 모두 놓고 아무것도 올라오지 않은 상태로 되돌린다.
void PolytePageStreaming::ReleasePages(Mesh& mesh) noexcept {
    const PolyteTableCounts& counts = mesh.tables.Counts();
    for (uint32 page = 0; page < counts.pages; ++page) {
        if (mesh.pageStates[page] == PageState::Resident) {
            pages_.Free(mesh.pageUnits[page]);
        }

        mesh.pageUnits[page] = PolyteNoUnit;
        mesh.pageStates[page] = PageState::Absent;
    }

    for (uint32 group = 0; group < counts.groups; ++group) {
        mesh.missingParts[group] = mesh.tables.Group(group).partCount;
    }

    mesh.nextPage = counts.rootPages;
    mesh.ready = false;
}

void PolytePageStreaming::EncodeRow(uint32 row, const Mesh& mesh) noexcept {
    meshRows_[row] =
        shader::ShaderUint4{mesh.firstNode, mesh.ready ? mesh.tables.HierarchyDepth() : 0,
                            mesh.sectionCount, mesh.format};
    (void)dirtyMeshes_.Mark(row);
}

Result<void> PolytePageStreaming::Update() noexcept {
    CollectReleased();
    Result<void> updated = Result<void>::Success();
    // 직전 page가 아직 올라가지 않았으면 그 자리를 다시 주지 않도록 아무것도 바꾸지 않는다.
    if (uploads_.IsEmpty()) {
        for (uint32 row = 0; updated && row < meshes_.Size(); ++row) {
            Mesh* mesh = meshes_[row].Get();
            if (mesh != nullptr && mesh->tracked && !mesh->ready &&
                uploadData_.Size() < PolyteMaxUploadBytes) {
                updated = InstallRoots(row, *mesh);
            }
        }

        if (updated) {
            updated = FinishReads();
        }

        if (updated) {
            updated = IssueReads();
        }
    }

    // 도중에 실패해도 이미 바꾼 것은 올릴 수 있게 구간을 만든다.
    DirtyElementList* lists[] = {&dirtyNodes_, &dirtyLeaves_, &dirtyMeshes_};
    const usize sizes[] = {nodeRanges_.Size(), leaves_.Size(), meshRows_.Size()};
    for (uint32 index = 0; index < 3; ++index) {
        auto built = lists[index]->BuildRanges(static_cast<uint32>(sizes[index]));
        if (updated && !built) {
            updated = Result<void>::Failure(built.Error());
        }
    }

    return updated;
}

Result<void> PolytePageStreaming::GrowLeaves() noexcept {
    const usize words = usize{pages_.SlotCount()} * polyte_layout::PolyteStreamingPageUnits *
                        polyte_layout::PolyteLeafWordsPerUnit;
    return leaves_.Size() < words ? leaves_.TryResize(words) : Result<void>::Success();
}

Result<void> PolytePageStreaming::ReserveInstall(const Mesh& mesh, uint32 page) noexcept {
    const PolytePageRecord record = mesh.tables.Page(page);
    usize leafMarks = record.clusterCount / PolyteLeafWordBits + 1;
    usize nodeMarks = 0;
    for (uint32 index = 0; index < record.partCount; ++index) {
        const PolytePartRecord part = mesh.tables.Part(record.firstPart + index);
        const PolyteGroupRecord group = mesh.tables.Group(part.group);
        leafMarks += group.parentCount;
        nodeMarks += group.partCount;
    }

    if (auto reserved = dirtyLeaves_.Reserve(leafMarks); !reserved) {
        return reserved;
    }

    return dirtyNodes_.Reserve(nodeMarks);
}

void PolytePageStreaming::PlacePage(Mesh& mesh, uint32 page, uint32 unit,
                                    Span<const uint8> bytes) noexcept {
    PolytePageUpload upload;
    upload.unit = unit;
    upload.byteCount = static_cast<uint32>(bytes.Size());
    upload.firstByte = uploadData_.Size();
    (void)uploads_.TryPushBack(upload);
    (void)uploadData_.TryAppend(bytes);
    mesh.pageUnits[page] = unit;
    mesh.pageStates[page] = PageState::Resident;

    // 새 cluster는 모두 "지금은 잎"이다. 자식 묶음을 이을 때 지운다.
    const uint32 firstWord = unit * polyte_layout::PolyteLeafWordsPerUnit;
    const uint32 clusters = mesh.tables.Page(page).clusterCount;
    for (uint32 first = 0; first < clusters; first += PolyteLeafWordBits) {
        const uint32 count = math::Min(clusters - first, PolyteLeafWordBits);
        const uint32 word = firstWord + first / PolyteLeafWordBits;
        leaves_[word] = count == PolyteLeafWordBits ? ~0u : (1u << count) - 1u;
        (void)dirtyLeaves_.Mark(word);
    }
}

void PolytePageStreaming::WriteLeafSlot(const Mesh& mesh, uint32 slot, uint32 place) noexcept {
    const uint32 node = mesh.firstNode + slot / polyte_layout::PolyteNodeChildren;
    const uint32 child = slot % polyte_layout::PolyteNodeChildren;
    hierarchy_[usize{node} * PolyteHierarchyNodeWords + polyte_layout::PolyteNodeBoxExtent +
               child * 4 + 3] = place;
    (void)dirtyNodes_.Mark(node);
}

void PolytePageStreaming::LinkGroups(Mesh& mesh, uint32 page) noexcept {
    mesh.revision = ++revision_;
    const PolytePageRecord record = mesh.tables.Page(page);
    for (uint32 index = 0; index < record.partCount; ++index) {
        const uint32 number = mesh.tables.Part(record.firstPart + index).group;
        if (mesh.missingParts[number] != 0) {
            continue;
        }

        // 조각이 한 page에 둘 이상 들면 두 번 올 수 있지만 같은 값을 다시 적을 뿐이다.
        const PolyteGroupRecord group = mesh.tables.Group(number);
        for (uint32 step = 0; step < group.partCount; ++step) {
            const PolytePartRecord part = mesh.tables.Part(group.firstPart + step);
            WriteLeafSlot(mesh, part.hierarchySlot,
                          PolytePlace(mesh.pageUnits[part.page], part.firstCluster));
        }

        for (const uint32 parent : mesh.tables.Parents(group)) {
            const uint32 unit = mesh.pageUnits[parent >> PolytePlacePageShift];
            const uint32 cluster = parent & PolytePlaceClusterMask;
            const uint32 word =
                unit * polyte_layout::PolyteLeafWordsPerUnit + cluster / PolyteLeafWordBits;
            leaves_[word] &= ~(1u << (cluster % PolyteLeafWordBits));
            (void)dirtyLeaves_.Mark(word);
        }
    }
}

Result<void> PolytePageStreaming::InstallRoots(uint32 row, Mesh& mesh) noexcept {
    const uint32 count = mesh.tables.Counts().rootPages;
    if (auto reserved = uploads_.TryEnsureCapacity(uploads_.Size() + count); !reserved) {
        return reserved;
    }

    if (auto reserved = uploadData_.TryEnsureCapacity(uploadData_.Size() + mesh.rootPages.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved = dirtyMeshes_.Reserve(1); !reserved) {
        return reserved;
    }

    uint32 allocated = 0;
    Result<void> placed = Result<void>::Success();
    for (; placed && allocated < count; ++allocated) {
        // 자리를 준 page만 센다.
        if (auto reserved = ReserveInstall(mesh, allocated); !reserved) {
            placed = Move(reserved);
            break;
        }

        auto unit = pages_.AllocateRoot();
        if (!unit) {
            placed = Result<void>::Failure(unit.Error());
            break;
        }

        mesh.pageUnits[allocated] = unit.Value();
    }

    if (placed) {
        placed = GrowLeaves();
    }

    if (!placed) {
        for (uint32 page = 0; page < allocated; ++page) {
            pages_.Free(mesh.pageUnits[page]);
            mesh.pageUnits[page] = PolyteNoUnit;
        }

        if (placed.Error() != ErrorCode::CapacityExceeded) {
            return placed;
        }

        if (!noRootSpaceReported_) {
            noRootSpaceReported_ = true;
            Log::Warning(LogRenderer,
                         "There is no space for the Polyte root pages of render mesh {Mesh}; "
                         "meshes without space are drawn with their fallback mesh (reported once)",
                         mesh.meshIndex);
        }

        return Result<void>::Success();
    }

    // 부모와 자식이 서로 다른 루트 page에 있을 수 있으므로 모두 놓은 뒤에 잇는다.
    usize first = 0;
    for (uint32 page = 0; page < count; ++page) {
        const uint32 bytes = mesh.pageBytes[page];
        PlacePage(mesh, page, mesh.pageUnits[page], mesh.rootPages.View().Slice(first, bytes));
        first += bytes;
        const PolytePageRecord record = mesh.tables.Page(page);
        for (uint32 index = 0; index < record.partCount; ++index) {
            --mesh.missingParts[mesh.tables.Part(record.firstPart + index).group];
        }
    }

    for (uint32 page = 0; page < count; ++page) {
        LinkGroups(mesh, page);
    }

    mesh.ready = true;
    EncodeRow(row, mesh);
    return Result<void>::Success();
}

void PolytePageStreaming::FailPage(Mesh& mesh, uint32 page, ErrorCode error) noexcept {
    // 이 page와 그것에 기대는 page는 다시 읽지 않는다. 그 자리는 거친 단계로 그린다.
    mesh.pageStates[page] = PageState::Failed;
    // 메시가 곧 없어진다(다리 층이 소스를 먼저 닫았다). 알릴 것이 없다.
    if (mesh.failureReported || error == ErrorCode::None || error == ErrorCode::ShuttingDown ||
        error == ErrorCode::Cancelled) {
        return;
    }

    mesh.failureReported = true;
    Log::Warning(LogRenderer,
                 "Polyte page {Page} of render mesh {Mesh} could not be read ({Error}); the mesh "
                 "keeps the coarser detail there (reported once per mesh)",
                 page, mesh.meshIndex, ErrorCodeName(error));
}

Result<bool> PolytePageStreaming::FinishRead(Read& read, uint32& installed) noexcept {
    using Out = Result<bool>;
    if (read.inFlight) {
        if (!IsStreamReadComplete(read.signal)) {
            return Out::Success(false);
        }

        read.inFlight = false;
    }

    Mesh& mesh = *meshes_[read.row];
    if (read.cancelled) {
        return Out::Success(true);
    }

    const PolytePageRecord record = mesh.tables.Page(read.page);
    ErrorCode error = read.signal.error;
    if (error == ErrorCode::None &&
        !IsPolytePageHeaderValid(read.buffer.View(), record.clusterCount)) {
        error = ErrorCode::CorruptData;
    }

    if (error != ErrorCode::None) {
        const bool closing = error == ErrorCode::ShuttingDown || error == ErrorCode::Cancelled;
        if (!closing && read.attempts < PolyteReadAttempts) {
            ++read.attempts;
            auto started =
                StartStreamRead(*mesh.source, read.read, read.signal, false, read.inFlight);
            if (started) {
                return Out::Success(false);
            }

            error = started.Error();
        }

        FailPage(mesh, read.page, error);
        return Out::Success(true);
    }

    for (const uint32 other : mesh.tables.Dependencies(record)) {
        if (mesh.pageStates[other] == PageState::Failed) {
            FailPage(mesh, read.page, ErrorCode::None);
            return Out::Success(true);
        }

        if (mesh.pageStates[other] != PageState::Resident) {
            return Out::Success(false);
        }
    }

    if (installed >= PolyteMaxPagesPerUpdate || uploadData_.Size() >= PolyteMaxUploadBytes) {
        return Out::Success(false);
    }

    if (auto reserved = uploads_.TryEnsureCapacity(uploads_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto reserved = uploadData_.TryEnsureCapacity(uploadData_.Size() + read.buffer.Size());
        !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto reserved = ReserveInstall(mesh, read.page); !reserved) {
        return Out::Failure(reserved.Error());
    }

    auto unit = pages_.AllocateStreaming();
    if (!unit) {
        // 읽는 사이 루트 page가 마지막 칸을 썼다. 자리가 나면 넣는다.
        return unit.Error() == ErrorCode::CapacityExceeded ? Out::Success(false)
                                                           : Out::Failure(unit.Error());
    }

    if (auto grown = GrowLeaves(); !grown) {
        pages_.Free(unit.Value());
        return Out::Failure(grown.Error());
    }

    PlacePage(mesh, read.page, unit.Value(), read.buffer.View());
    for (uint32 index = 0; index < record.partCount; ++index) {
        --mesh.missingParts[mesh.tables.Part(record.firstPart + index).group];
    }

    LinkGroups(mesh, read.page);
    ++installed;
    return Out::Success(true);
}

Result<void> PolytePageStreaming::FinishReads() noexcept {
    uint32 installed = 0;
    usize kept = 0;
    Result<void> result = Result<void>::Success();
    for (usize index = 0; index < reads_.Size(); ++index) {
        bool done = false;
        if (result) {
            auto finished = FinishRead(*reads_[index], installed);
            if (finished) {
                done = finished.Value();
            } else {
                result = Result<void>::Failure(finished.Error());
            }
        }

        if (done) {
            --meshes_[reads_[index]->row]->reads;
            reads_[index].Reset();
        } else {
            if (kept != index) {
                reads_[kept] = Move(reads_[index]);
            }

            ++kept;
        }
    }

    // 줄이기만 하므로 실패하지 않는다.
    (void)reads_.TryResize(kept);
    return result;
}

Result<void> PolytePageStreaming::IssueReads() noexcept {
    for (uint32 row = 0; row < meshes_.Size(); ++row) {
        Mesh* mesh = meshes_[row].Get();
        if (mesh == nullptr || !mesh->tracked || !mesh->ready) {
            continue;
        }

        for (; mesh->nextPage < mesh->tables.Counts().pages; ++mesh->nextPage) {
            const uint32 page = mesh->nextPage;
            bool reachable = true;
            for (const uint32 other : mesh->tables.Dependencies(mesh->tables.Page(page))) {
                reachable = reachable && mesh->pageStates[other] != PageState::Failed;
            }

            if (!reachable) {
                FailPage(*mesh, page, ErrorCode::None);
                continue;
            }

            if (reads_.Size() >= PolyteMaxPendingReads) {
                return Result<void>::Success();
            }

            if (reads_.Size() >= pages_.FreeStreamingPages()) {
                if (!poolFullReported_ && reads_.IsEmpty()) {
                    poolFullReported_ = true;
                    Log::Info(LogRenderer,
                              "The Polyte streaming pool is full ({Pages} pages); the remaining "
                              "pages are not loaded and the meshes keep the coarser detail "
                              "(render.polyte.streaming.pool_mb, reported once)",
                              pages_.StreamingPages());
                }

                return Result<void>::Success();
            }

            auto made = UniquePtr<Read>::TryMake(*allocator_, *allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            Read& read = *made.Value();
            if (auto sized = read.buffer.TryResize(mesh->pageBytes[page]); !sized) {
                return sized;
            }

            if (auto reserved = reads_.TryEnsureCapacity(reads_.Size() + 1); !reserved) {
                return reserved;
            }

            read.row = row;
            read.page = page;
            read.attempts = 1;
            read.read.part = page;
            read.read.destination = Span<uint8>(read.buffer.Data(), read.buffer.Size());
            if (auto started =
                    StartStreamRead(*mesh->source, read.read, read.signal, false, read.inFlight);
                !started) {
                if (started.Error() == ErrorCode::OutOfMemory) {
                    return started;
                }

                FailPage(*mesh, page, started.Error());
                continue;
            }

            mesh->pageStates[page] = PageState::Reading;
            ++mesh->reads;
            (void)reads_.TryPushBack(Move(made.Value()));
        }
    }

    return Result<void>::Success();
}

void PolytePageStreaming::RemoveRow(uint32 row) noexcept {
    if (meshes_[row]->source != nullptr) {
        meshes_[row]->source->OnRendererReleased();
    }

    meshes_[row].Reset();
    (void)freeRows_.TryPushBack(row);
    --releasing_;
}

void PolytePageStreaming::CollectReleased() noexcept {
    if (releasing_ == 0) {
        return;
    }

    usize kept = 0;
    for (usize index = 0; index < reads_.Size(); ++index) {
        Read& read = *reads_[index];
        const bool finished = read.cancelled && read.inFlight && IsStreamReadComplete(read.signal);
        if (!meshes_[read.row]->tracked && (!read.inFlight || finished)) {
            --meshes_[read.row]->reads;
            reads_[index].Reset();
            continue;
        }

        if (kept != index) {
            reads_[kept] = Move(reads_[index]);
        }

        ++kept;
    }

    (void)reads_.TryResize(kept);
    for (uint32 row = 0; row < meshes_.Size(); ++row) {
        if (meshes_[row] != nullptr && !meshes_[row]->tracked && meshes_[row]->reads == 0) {
            RemoveRow(row);
        }
    }
}

void PolytePageStreaming::Reset() noexcept {
    for (UniquePtr<Read>& read : reads_) {
        if (!read->cancelled) {
            read->cancelled = true;
            if (read->inFlight) {
                meshes_[read->row]->source->Cancel(read->read);
            }
        }
    }

    for (uint32 row = 0; row < meshes_.Size(); ++row) {
        Mesh* mesh = meshes_[row].Get();
        if (mesh == nullptr || !mesh->tracked) {
            continue;
        }

        ReleasePages(*mesh);
        const PolyteTableCounts& counts = mesh->tables.Counts();
        for (uint32 part = 0; part < counts.parts; ++part) {
            const uint32 slot = mesh->tables.Part(part).hierarchySlot;
            const uint32 node = mesh->firstNode + slot / polyte_layout::PolyteNodeChildren;
            const uint32 child = slot % polyte_layout::PolyteNodeChildren;
            hierarchy_[usize{node} * PolyteHierarchyNodeWords + polyte_layout::PolyteNodeBoxExtent +
                       child * 4 + 3] = polyte_layout::PolyteNodeNotLoaded;
        }

        meshRows_[row].y = 0;
    }

    // GPU 표가 없으므로 바뀐 구간도 없다(새 버퍼는 전체를 올린다).
    uploads_.Clear();
    MarkUploaded();
    uploaded_ = false;
}

void PolytePageStreaming::MarkUploaded() noexcept {
    uploaded_ = uploaded_ || !uploads_.IsEmpty();
    uploads_.Clear();
    uploadData_.Clear();
    dirtyNodes_.Clear();
    dirtyLeaves_.Clear();
    dirtyMeshes_.Clear();
}

PolyteStreamingStats PolytePageStreaming::Stats() const noexcept {
    PolyteStreamingStats stats;
    stats.meshes = liveMeshes_;
    stats.rootPages = pages_.RootPages();
    stats.streamingPages = pages_.StreamingPages();
    for (const UniquePtr<Read>& read : reads_) {
        stats.pendingReads += read->inFlight ? 1u : 0u;
    }

    for (const UniquePtr<Mesh>& mesh : meshes_) {
        if (mesh == nullptr || !mesh->tracked) {
            continue;
        }

        stats.readyMeshes += mesh->ready ? 1u : 0u;
        for (const PageState state : mesh->pageStates) {
            stats.failedPages += state == PageState::Failed ? 1u : 0u;
        }
    }

    return stats;
}

} // namespace rocks::render
