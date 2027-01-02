#include <Renderer/PolytePageStreaming.h>

#include "StreamReadSignal.h"

#include <Base/Endian.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <PolyteData/PolyteTables.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteLayout.h>

// Polyte page 스트리밍이다(Docs/Design/Polyte 4장).
namespace rocks::render {

namespace {

constexpr uint32 PolyteNoUnit = NumericLimits<uint32>::Max();
constexpr uint32 PolyteLeafWordBits = 32;
// 노드 칸이 본 목록의 word를 가리킬 수 있는 상한이다.
constexpr uint32 PolyteMaxSceneNodes =
    (polyte_layout::PolyteNodeBonePlaceMask + 1u) / polyte_layout::PolyteNodeWords;

// 요청 번호를 노드에 적을 수 있는 상한이다.
constexpr uint32 PolyteMaxRequests = polyte_layout::PolyteNodeRequestMask + 1u;
constexpr uint32 PolyteMaxGroupPages =
    NumericLimits<uint32>::Max() >> polyte_layout::PolyteNodeRequestCountShift;
// GPU Scene 항목이 표의 자리를 float로 갖는다. 이보다 큰 정수는 그대로 적히지 않는다.
constexpr uint32 PolyteMaxAttachmentElements = 1u << 24u;
// 화질을 낮춘 채로 이만큼의 요청이 이어지면 한 번 알린다(60 Hz에서 10초).
constexpr uint32 PolyteReducedReportUpdates = 600;

static_assert(polyte_layout::PolyteNodeWords == PolyteHierarchyNodeWords);
static_assert(polyte_layout::PolytePlaceUnitShift == PolytePlacePageShift &&
              polyte_layout::PolytePlaceClusterBits == PolytePlaceClusterMask);
static_assert(polyte_layout::PolyteRootPageWords / polyte_layout::PolyteClusterWords <=
              polyte_layout::PolyteLeafWordsPerUnit * PolyteLeafWordBits);

// 메시의 노드와 그 뒤의 본 목록이 차지하는 노드 자리의 수다.
uint32 NodePlacesOf(const PolyteTableCounts& counts) noexcept {
    return counts.nodes +
           (counts.nodeBoneWords + PolyteHierarchyNodeWords - 1) / PolyteHierarchyNodeWords;
}

uint32 AttachmentElementsOf(Span<const uint32> words) noexcept {
    return static_cast<uint32>(words.Size() / PolyteAttachmentRowWords);
}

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

struct PolytePageStreaming::Page {
    uint32 unit = PolyteNoUnit;
    // 마지막 요청의 급한 정도(0이면 요청이 없었다)와, 이 page를 요청한 마지막 판의 번호다.
    uint32 priority = 0;
    uint32 lastRequest = 0;
    // 이 page에 기대는, 읽고 있거나 올라온 page 수다. 0이어야 내릴 수 있다.
    uint32 dependents = 0;
    PageState state = PageState::Absent;
};

struct PolytePageStreaming::Mesh {
    Mesh(Allocator& allocator, Array<uint32>&& words, const PolyteTablesView& view) noexcept
        : tableWords(Move(words)), tables(view), rootPages(allocator), pageBytes(allocator),
          pages(allocator), missingParts(allocator) {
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
    Array<Page> pages;
    // 묶음마다의 아직 없는 조각 수다.
    Array<uint32> missingParts;
    float fallbackError = 0.0f;
    uint32 format = 0;
    bool voxels = false;
    uint32 firstNode = 0;
    // 붙임 표의 첫 원소다. 표가 비었으면 뜻이 없다.
    uint32 firstAttachmentElement = 0;
    // 0번 page의 요청 번호다.
    uint32 firstRequest = 0;
    uint32 meshIndex = 0;
    // 진행 중인 읽기 수다.
    uint32 reads = 0;
    uint64 revision = 0;
    RenderStreamSource* source = nullptr;
    bool tracked = true;
    bool ready = false;
    // 마지막으로 루트 page를 올리려 했을 때 자리가 없었다.
    bool noRootSpace = false;
    // 포기한 page가 있다.
    bool hasFailedPages = false;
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
      requestRanges_(allocator, PolyteMaxRequests),
      attachmentRanges_(allocator, PolyteMaxAttachmentElements), hierarchy_(allocator),
      leaves_(allocator), meshRows_(allocator), attachments_(allocator), dirtyNodes_(allocator),
      dirtyLeaves_(allocator), dirtyMeshes_(allocator), dirtyAttachments_(allocator),
      uploads_(allocator), uploadData_(allocator), wanted_(allocator), victims_(allocator) {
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

    // 묶음의 page 수가 요청 번호의 범위에 들어야 한다.
    for (uint32 part = 0; part < desc.counts.parts; ++part) {
        const uint32 slot = tables.Part(part).hierarchySlot;
        const usize info =
            usize{slot / polyte_layout::PolyteNodeChildren} * PolyteHierarchyNodeWords +
            polyte_layout::PolyteNodeChildInfo +
            usize{slot % polyte_layout::PolyteNodeChildren} *
                polyte_layout::PolyteNodeChildInfoWords;
        if (tables.HierarchyWords()[info] >> polyte_layout::PolyteNodePageCountShift >
            PolyteMaxGroupPages) {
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

    if (auto sized = mesh.pages.TryResize(counts.pages); !sized) {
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

    const uint32 nodePlaces = NodePlacesOf(counts);
    if (auto reserved = dirtyNodes_.Reserve(nodePlaces); !reserved) {
        return reserved;
    }

    auto nodes = nodeRanges_.Allocate(nodePlaces);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    const usize hierarchyWords = usize{nodeRanges_.Size()} * PolyteHierarchyNodeWords;
    if (hierarchy_.Size() < hierarchyWords) {
        if (auto grown = hierarchy_.TryResize(hierarchyWords); !grown) {
            nodeRanges_.Free(nodes.Value(), nodePlaces);
            return grown;
        }
    }

    auto requests = requestRanges_.Allocate(counts.pages);
    if (!requests) {
        nodeRanges_.Free(nodes.Value(), nodePlaces);
        return Result<void>::Failure(requests.Error());
    }

    if (auto placed = PlaceAttachments(mesh); !placed) {
        nodeRanges_.Free(nodes.Value(), nodePlaces);
        requestRanges_.Free(requests.Value(), counts.pages);
        return placed;
    }

    using namespace polyte_layout;
    mesh.fallbackError = desc.fallbackError;
    mesh.format = (static_cast<uint32>(desc.positionPrecision) + PolytePrecisionBias) |
                  (desc.normalBits << PolyteMeshNormalBitsShift) |
                  (desc.tangentBits << PolyteMeshTangentBitsShift) |
                  (desc.texCoordChannels << PolyteMeshUvChannelsShift) |
                  ((desc.colors ? 1u : 0u) << PolyteMeshColorsShift);
    mesh.voxels = desc.voxels;
    mesh.firstNode = nodes.Value();
    mesh.firstRequest = requests.Value();
    mesh.meshIndex = meshIndex;
    mesh.source = desc.source;
    const Span<const uint32> source = mesh.tables.HierarchyWords();
    uint32* target = hierarchy_.Data() + usize{mesh.firstNode} * PolyteHierarchyNodeWords;
    for (usize index = 0; index < source.Size(); ++index) {
        target[index] = source[index];
    }

    // 본 목록은 노드 바로 뒤에 온다.
    const Span<const uint32> bones = mesh.tables.NodeBoneWords();
    for (usize index = 0; index < bones.Size(); ++index) {
        target[source.Size() + index] = bones[index];
    }

    const uint32 firstBoneWord = (mesh.firstNode + counts.nodes) * PolyteHierarchyNodeWords;

    for (uint32 node = 0; node < counts.nodes; ++node) {
        uint32* words = target + usize{node} * PolyteHierarchyNodeWords;
        for (uint32 child = 0; child < PolyteNodeChildren; ++child) {
            // 안쪽 칸이 가리키는 번호를 메시 안 번호에서 표 전체의 번호로 바꾼다.
            uint32* info = words + PolyteNodeChildInfo + usize{child} * PolyteNodeChildInfoWords;
            info[2] += info[2] != 0 ? firstBoneWord : 0u;
            const bool gate = (info[1] & PolyteNodeGate) != 0;
            if ((info[1] & PolyteNodeInterior) != 0 && !gate) {
                words[PolyteNodeBoxExtent + child * 4 + 3] += mesh.firstNode;
                continue;
            }

            // 잎과 문의 page 범위는 요청 번호의 범위로 바꾼다.
            const uint32 first = info[0] & PolyteNodePageMask;
            const uint32 count = info[0] >> PolyteNodePageCountShift;
            const bool streamed = first + count > counts.rootPages;
            info[0] = streamed
                          ? (mesh.firstRequest + first) | (count << PolyteNodeRequestCountShift)
                          : 0u;
        }

        (void)dirtyNodes_.Mark(mesh.firstNode + node);
    }

    for (uint32 place = counts.nodes; place < nodePlaces; ++place) {
        (void)dirtyNodes_.Mark(mesh.firstNode + place);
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

Result<void> PolytePageStreaming::PlaceAttachments(Mesh& mesh) noexcept {
    const Span<const uint32> words = mesh.tables.AttachmentWords();
    const uint32 elements = AttachmentElementsOf(words);
    if (elements == 0) {
        return Result<void>::Success();
    }

    if (auto reserved = dirtyAttachments_.Reserve(elements); !reserved) {
        return reserved;
    }

    auto first = attachmentRanges_.Allocate(elements);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (attachments_.Size() < attachmentRanges_.Size()) {
        if (auto grown = attachments_.TryResize(attachmentRanges_.Size()); !grown) {
            attachmentRanges_.Free(first.Value(), elements);
            return grown;
        }
    }

    mesh.firstAttachmentElement = first.Value();
    platform::MemoryCopy(attachments_.Data() + mesh.firstAttachmentElement, words.Data(),
                         words.Size() * sizeof(uint32));
    for (uint32 element = 0; element < elements; ++element) {
        (void)dirtyAttachments_.Mark(mesh.firstAttachmentElement + element);
    }

    return Result<void>::Success();
}

void PolytePageStreaming::FreeAttachments(const Mesh& mesh) noexcept {
    const uint32 elements = AttachmentElementsOf(mesh.tables.AttachmentWords());
    if (elements != 0) {
        attachmentRanges_.Free(mesh.firstAttachmentElement, elements);
    }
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
    nodeRanges_.Free(mesh.firstNode, NodePlacesOf(mesh.tables.Counts()));
    requestRanges_.Free(mesh.firstRequest, mesh.tables.Counts().pages);
    FreeAttachments(mesh);
    mesh.tracked = false;
    ++releasing_;
    if (mesh.reads == 0) {
        RemoveRow(row);
    }
}

uint32 PolytePageStreaming::RowOf(uint32 meshIndex) const noexcept {
    return meshIndex < rowOfMesh_.Size() ? rowOfMesh_[meshIndex] : NoPolyteMesh;
}

uint32 PolytePageStreaming::AttachmentsOf(uint32 row) const noexcept {
    if (row >= meshes_.Size() || meshes_[row] == nullptr || !meshes_[row]->tracked ||
        meshes_[row]->tables.AttachmentWords().IsEmpty()) {
        return 0;
    }

    return meshes_[row]->firstAttachmentElement + 1;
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

bool PolytePageStreaming::HasVoxels() const noexcept {
    for (const UniquePtr<Mesh>& mesh : meshes_) {
        if (mesh != nullptr && mesh->ready && mesh->voxels) {
            return true;
        }
    }

    return false;
}

// 자리를 모두 놓고 아무것도 올라오지 않은 상태로 되돌린다.
void PolytePageStreaming::ReleasePages(Mesh& mesh) noexcept {
    const PolyteTableCounts& counts = mesh.tables.Counts();
    for (Page& page : mesh.pages) {
        // 읽고 있는 page도 자리를 갖는다.
        if (page.unit != PolyteNoUnit) {
            pages_.Free(page.unit);
        }

        page = Page{};
    }

    for (uint32 group = 0; group < counts.groups; ++group) {
        mesh.missingParts[group] = mesh.tables.Group(group).partCount;
    }

    mesh.ready = false;
    mesh.noRootSpace = false;
    mesh.hasFailedPages = false;
}

void PolytePageStreaming::EncodeRow(uint32 row, const Mesh& mesh) noexcept {
    meshRows_[row] =
        shader::ShaderUint4{mesh.firstNode, mesh.ready ? mesh.tables.HierarchyDepth() : 0,
                            platform::BitCast<uint32>(mesh.fallbackError), mesh.format};
    (void)dirtyMeshes_.Mark(row);
}

Result<void> PolytePageStreaming::Update() noexcept {
    CollectReleased();
    Result<void> updated = Result<void>::Success();
    victimsReady_ = false;
    // 직전 page가 아직 올라가지 않았으면 그 자리를 다시 주지 않도록 아무것도 바꾸지 않는다.
    if (uploads_.IsEmpty()) {
        for (uint32 row = 0; updated && row < meshes_.Size(); ++row) {
            Mesh* mesh = meshes_[row].Get();
            if (mesh != nullptr && mesh->tracked && !mesh->ready &&
                (uploadData_.IsEmpty() || uploadData_.Size() < uploadLimit_)) {
                updated = InstallRoots(row, *mesh);
            }
        }

        if (updated) {
            updated = FinishReads();
        }

        if (updated) {
            updated = TrimPool();
        }

        if (updated && loadAll_) {
            updated = ApplyRequests(Span<const uint32>(), true);
        }

        if (updated) {
            updated = IssueReads();
        }
    }

    // 도중에 실패해도 이미 바꾼 것은 올릴 수 있게 구간을 만든다.
    DirtyElementList* lists[] = {&dirtyNodes_, &dirtyLeaves_, &dirtyMeshes_, &dirtyAttachments_};
    const usize sizes[] = {nodeRanges_.Size(), leaves_.Size(), meshRows_.Size(),
                           attachmentRanges_.Size()};
    for (uint32 index = 0; index < 4; ++index) {
        auto built = lists[index]->BuildRanges(static_cast<uint32>(sizes[index]));
        if (updated && !built) {
            updated = Result<void>::Failure(built.Error());
        }
    }

    return updated;
}

Result<void> PolytePageStreaming::GrowLeaves() noexcept {
    const usize words = usize{pages_.SlotCount()} * polyte_layout::PolyteStreamingPageUnits *
                        polyte_layout::PolyteLeafUnitWords;
    return leaves_.Size() < words ? leaves_.TryResize(words) : Result<void>::Success();
}

Result<void> PolytePageStreaming::ReserveInstall(const Mesh& mesh, uint32 page) noexcept {
    const PolytePageRecord record = mesh.tables.Page(page);
    // 잎 bit와 포기한 page를 기다리는 bit다.
    usize leafMarks = (usize{record.clusterCount} / PolyteLeafWordBits + 1) * 2;
    usize nodeMarks = 0;
    for (uint32 index = 0; index < record.partCount; ++index) {
        const PolytePartRecord part = mesh.tables.Part(record.firstPart + index);
        const PolyteGroupRecord group = mesh.tables.Group(part.group);
        leafMarks += group.parentCount;
        nodeMarks += group.partCount + 1;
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
    mesh.pages[page].unit = unit;
    mesh.pages[page].state = PageState::Resident;

    // 새 cluster는 모두 "지금은 잎"이다. 자식 묶음을 이을 때 지운다.
    const uint32 firstWord = unit * polyte_layout::PolyteLeafUnitWords;
    const uint32 clusters = mesh.tables.Page(page).clusterCount;
    for (uint32 first = 0; first < clusters; first += PolyteLeafWordBits) {
        const uint32 count = math::Min(clusters - first, PolyteLeafWordBits);
        const uint32 word = firstWord + first / PolyteLeafWordBits;
        leaves_[word] =
            count == PolyteLeafWordBits ? NumericLimits<uint32>::Max() : (1u << count) - 1u;
        leaves_[word + polyte_layout::PolyteLeafWordsPerUnit] = 0;
        (void)dirtyLeaves_.Mark(word);
        (void)dirtyLeaves_.Mark(word + polyte_layout::PolyteLeafWordsPerUnit);
    }

    // 이 page가 없는 동안 포기한 page를 기다리는 cluster다. 그 word는 위에서 모두 표시했다.
    for (uint32 other = 0; mesh.hasFailedPages && other < mesh.pages.Size(); ++other) {
        if (mesh.pages[other].state == PageState::Failed) {
            ForEachParent(mesh, other, [&](uint32 parent) noexcept {
                if (parent >> PolytePlacePageShift == page) {
                    (void)SetAbandoned(mesh, parent);
                }
            });
        }
    }
}

template <typename Function>
void PolytePageStreaming::ForEachParent(const Mesh& mesh, uint32 page,
                                        const Function& function) noexcept {
    const PolytePageRecord record = mesh.tables.Page(page);
    for (uint32 index = 0; index < record.partCount; ++index) {
        const uint32 number = mesh.tables.Part(record.firstPart + index).group;
        for (const uint32 parent : mesh.tables.Parents(mesh.tables.Group(number))) {
            function(parent);
        }
    }
}

uint32 PolytePageStreaming::SetAbandoned(const Mesh& mesh, uint32 parent) noexcept {
    const uint32 cluster = parent & PolytePlaceClusterMask;
    const uint32 word =
        mesh.pages[parent >> PolytePlacePageShift].unit * polyte_layout::PolyteLeafUnitWords +
        polyte_layout::PolyteLeafWordsPerUnit + cluster / PolyteLeafWordBits;
    leaves_[word] |= 1u << (cluster % PolyteLeafWordBits);
    return word;
}

void PolytePageStreaming::WriteSlot(const Mesh& mesh, uint32 slot, uint32 place) noexcept {
    const uint32 node = mesh.firstNode + slot / polyte_layout::PolyteNodeChildren;
    const uint32 child = slot % polyte_layout::PolyteNodeChildren;
    hierarchy_[usize{node} * PolyteHierarchyNodeWords + polyte_layout::PolyteNodeBoxExtent +
               child * 4 + 3] = place;
    (void)dirtyNodes_.Mark(node);
}

void PolytePageStreaming::CloseGroup(const Mesh& mesh, const PolyteGroupRecord& group) noexcept {
    for (uint32 step = 0; step < group.partCount; ++step) {
        // 붙임만 가진 묶음의 조각은 문 칸을 가리킨다.
        WriteSlot(mesh, mesh.tables.Part(group.firstPart + step).hierarchySlot,
                  polyte_layout::PolyteNodeNotLoaded);
    }

    if (group.gateSlot != PolyteNoGate) {
        WriteSlot(mesh, group.gateSlot, polyte_layout::PolyteNodeNotLoaded);
    }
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
            if (part.clusterCount != 0) {
                WriteSlot(mesh, part.hierarchySlot,
                          PolytePlace(mesh.pages[part.page].unit, part.firstCluster));
            }
        }

        // 부모의 "지금은 잎" bit를 지우는 갱신에서 문도 연다. 따로 열면 부모와 붙임이 함께
        // 그려지거나 둘 다 빠진다.
        if (group.gateSlot != PolyteNoGate) {
            WriteSlot(mesh, group.gateSlot, mesh.firstNode + group.gateChild);
        }

        for (const uint32 parent : mesh.tables.Parents(group)) {
            const uint32 unit = mesh.pages[parent >> PolytePlacePageShift].unit;
            const uint32 cluster = parent & PolytePlaceClusterMask;
            const uint32 word =
                unit * polyte_layout::PolyteLeafUnitWords + cluster / PolyteLeafWordBits;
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

        // 장치의 상한까지 찼으면 스트리밍 page를 내려서 만든다.
        auto unit = pages_.AllocateRoot();
        while (!unit && unit.Error() == ErrorCode::CapacityExceeded) {
            auto evicted = EvictOne();
            if (!evicted || !evicted.Value()) {
                unit = Result<uint32>::Failure(evicted ? ErrorCode::CapacityExceeded
                                                       : evicted.Error());
                break;
            }

            unit = pages_.AllocateRoot();
        }

        if (!unit) {
            placed = Result<void>::Failure(unit.Error());
            break;
        }

        mesh.pages[allocated].unit = unit.Value();
    }

    if (placed) {
        placed = GrowLeaves();
    }

    if (!placed) {
        for (uint32 page = 0; page < allocated; ++page) {
            pages_.Free(mesh.pages[page].unit);
            mesh.pages[page].unit = PolyteNoUnit;
        }

        if (placed.Error() != ErrorCode::CapacityExceeded) {
            return placed;
        }

        mesh.noRootSpace = true;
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
        PlacePage(mesh, page, mesh.pages[page].unit, mesh.rootPages.View().Slice(first, bytes));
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
    mesh.noRootSpace = false;
    EncodeRow(row, mesh);
    return Result<void>::Success();
}

Result<void> PolytePageStreaming::FailPage(Mesh& mesh, uint32 page, ErrorCode error) noexcept {
    usize parents = 0;
    ForEachParent(mesh, page, [&](uint32) noexcept { ++parents; });
    if (auto reserved = dirtyLeaves_.Reserve(parents); !reserved) {
        return reserved;
    }

    // 이 page와 그것에 기대는 page는 다시 읽지 않는다. 그 자리는 거친 단계로 그린다.
    AbandonPage(mesh, page, PageState::Failed);
    mesh.hasFailedPages = true;
    // 그 거친 cluster는 기다려도 더 자세해지지 않는다.
    ForEachParent(mesh, page, [&](uint32 parent) noexcept {
        if (mesh.pages[parent >> PolytePlacePageShift].state == PageState::Resident) {
            (void)dirtyLeaves_.Mark(SetAbandoned(mesh, parent));
        }
    });
    // 메시가 곧 없어진다(다리 층이 소스를 먼저 닫았다). 알릴 것이 없다.
    if (mesh.failureReported || error == ErrorCode::None || error == ErrorCode::ShuttingDown ||
        error == ErrorCode::Cancelled) {
        return Result<void>::Success();
    }

    mesh.failureReported = true;
    Log::Warning(LogRenderer,
                 "Polyte page {Page} of render mesh {Mesh} could not be read ({Error}); the mesh "
                 "keeps the coarser detail there (reported once per mesh)",
                 page, mesh.meshIndex, ErrorCodeName(error));
    return Result<void>::Success();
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

        auto given = FailPage(mesh, read.page, error);
        return given ? Out::Success(true) : Out::Failure(given.Error());
    }

    for (const uint32 other : mesh.tables.Dependencies(record)) {
        if (mesh.pages[other].state == PageState::Failed) {
            auto given = FailPage(mesh, read.page, ErrorCode::None);
            return given ? Out::Success(true) : Out::Failure(given.Error());
        }

        if (mesh.pages[other].state != PageState::Resident) {
            return Out::Success(false);
        }
    }

    if (installed >= PolyteMaxPagesPerUpdate ||
        (!uploadData_.IsEmpty() && uploadData_.Size() >= uploadLimit_)) {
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

    if (auto grown = GrowLeaves(); !grown) {
        return Out::Failure(grown.Error());
    }

    PlacePage(mesh, read.page, mesh.pages[read.page].unit, read.buffer.View());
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

Result<void> PolytePageStreaming::SetRequests(Span<const uint32> words) noexcept {
    auto applied = ApplyRequests(words, false);
    if (!loadAll_) {
        (void)quality_.Update(usedPages_, pages_.StreamingRoom());
        if (quality_.ReducedUpdates() == PolyteReducedReportUpdates) {
            Log::Info(LogRenderer,
                      "The Polyte streaming pool ({Pages} pages) is too small for the views, so "
                      "Polyte meshes are drawn with less detail; raise "
                      "render.polyte.streaming.pool_mb",
                      pages_.StreamingRoom());
        }
    }

    return applied;
}

bool PolytePageStreaming::IsInUse(const Page& page) const noexcept {
    return page.lastRequest != 0 && requestNumber_ - page.lastRequest < PolyteKeepRequests;
}

bool PolytePageStreaming::IsRequestResident(uint32 request) const noexcept {
    for (const UniquePtr<Mesh>& mesh : meshes_) {
        if (mesh != nullptr && mesh->tracked && request >= mesh->firstRequest &&
            request - mesh->firstRequest < mesh->pages.Size()) {
            return mesh->pages[request - mesh->firstRequest].state == PageState::Resident;
        }
    }

    return false;
}

Result<void> PolytePageStreaming::ApplyRequests(Span<const uint32> words, bool all) noexcept {
    // 0은 요청한 적이 없다는 뜻이다.
    requestNumber_ = math::Max(requestNumber_ + 1, 1u);
    requestedPages_ = 0;
    usedPages_ = 0;
    wanted_.Clear();
    nextWanted_ = 0;
    for (uint32 row = 0; row < meshes_.Size(); ++row) {
        Mesh* mesh = meshes_[row].Get();
        if (mesh == nullptr || !mesh->tracked) {
            continue;
        }

        const uint32 rootPages = mesh->tables.Counts().rootPages;
        for (uint32 page = rootPages; page < mesh->pages.Size(); ++page) {
            const usize word = usize{mesh->firstRequest} + page;
            mesh->pages[page].priority = all ? 1u : word < words.Size() ? words[word] : 0u;
        }

        // 종속 page는 늘 앞 번호다. 뒤에서부터 넘기면 거기에 기대는 page보다 늦지 않게 된다.
        for (uint32 page = static_cast<uint32>(mesh->pages.Size()); page > rootPages; --page) {
            Page& state = mesh->pages[page - 1];
            // 포기한 page는 올라오지 않으므로 자리를 바라는 것으로 세지 않는다.
            const uint32 demand = state.state == PageState::Failed ? 0 : 1;
            if (state.priority == 0) {
                usedPages_ += IsInUse(state) ? demand : 0;
                continue;
            }

            state.lastRequest = requestNumber_;
            requestedPages_ += demand;
            usedPages_ += demand;
            for (const uint32 other : mesh->tables.Dependencies(mesh->tables.Page(page - 1))) {
                mesh->pages[other].priority =
                    math::Max(mesh->pages[other].priority, state.priority);
            }

            if (state.state == PageState::Absent) {
                if (auto pushed = wanted_.TryPushBack(Wanted{state.priority, row, page - 1});
                    !pushed) {
                    wanted_.Clear();
                    return pushed;
                }
            }
        }
    }

    // 급한 정도가 같으면 앞 번호가 먼저다. 그래서 종속 page의 읽기를 늘 먼저 낸다.
    algo::Sort(wanted_.View(), [](const Wanted& a, const Wanted& b) noexcept {
        return a.priority != b.priority ? a.priority > b.priority
               : a.row != b.row         ? a.row < b.row
                                        : a.page < b.page;
    });
    return Result<void>::Success();
}

void PolytePageStreaming::HoldDependencies(Mesh& mesh, uint32 page, bool hold) noexcept {
    for (const uint32 other : mesh.tables.Dependencies(mesh.tables.Page(page))) {
        uint32& dependents = mesh.pages[other].dependents;
        dependents = hold ? dependents + 1 : dependents - 1;
    }
}

void PolytePageStreaming::AbandonPage(Mesh& mesh, uint32 page, PageState state) noexcept {
    if (mesh.pages[page].state == PageState::Reading) {
        pages_.Free(mesh.pages[page].unit);
        mesh.pages[page].unit = PolyteNoUnit;
        HoldDependencies(mesh, page, false);
    }

    mesh.pages[page].state = state;
}

Result<void> PolytePageStreaming::CollectVictims(bool all) noexcept {
    victims_.Clear();
    nextVictim_ = 0;
    for (uint32 row = 0; row < meshes_.Size(); ++row) {
        const Mesh* mesh = meshes_[row].Get();
        if (mesh == nullptr || !mesh->tracked) {
            continue;
        }

        for (uint32 page = mesh->tables.Counts().rootPages; page < mesh->pages.Size(); ++page) {
            const Page& state = mesh->pages[page];
            if (state.state == PageState::Resident && (all || !IsInUse(state))) {
                if (auto pushed = victims_.TryPushBack(Victim{state.lastRequest, row, page});
                    !pushed) {
                    victims_.Clear();
                    return pushed;
                }
            }
        }
    }

    // 종속 page의 요청은 거기에 기대는 page보다 오래되지 않는다. 같으면 뒤 번호부터라, 기대는
    // page가 늘 먼저 내려간다.
    algo::Sort(victims_.View(), [](const Victim& a, const Victim& b) noexcept {
        return a.lastRequest != b.lastRequest ? a.lastRequest < b.lastRequest
               : a.row != b.row               ? a.row < b.row
                                              : a.page > b.page;
    });
    victimsReady_ = true;
    return Result<void>::Success();
}

Result<bool> PolytePageStreaming::EvictOne() noexcept {
    using Out = Result<bool>;
    if (!victimsReady_) {
        if (auto collected = CollectVictims(false); !collected) {
            return Out::Failure(collected.Error());
        }
    }

    while (nextVictim_ < victims_.Size()) {
        const Victim& victim = victims_[nextVictim_];
        Mesh& mesh = *meshes_[victim.row];
        // 읽고 있는 page가 기대면 둔다.
        if (mesh.pages[victim.page].dependents == 0) {
            if (auto evicted = EvictPage(mesh, victim.page); !evicted) {
                return Out::Failure(evicted.Error());
            }

            ++nextVictim_;
            return Out::Success(true);
        }

        ++nextVictim_;
    }

    return Out::Success(false);
}

Result<void> PolytePageStreaming::EvictPage(Mesh& mesh, uint32 page) noexcept {
    if (auto reserved = ReserveInstall(mesh, page); !reserved) {
        return reserved;
    }

    // 잇기(LinkGroups)의 반대다. 부모 cluster가 든 page는 이 page가 붙들고 있으므로 올라와 있다.
    const PolytePageRecord record = mesh.tables.Page(page);
    for (uint32 index = 0; index < record.partCount; ++index) {
        const uint32 number = mesh.tables.Part(record.firstPart + index).group;
        ++mesh.missingParts[number];
        if (mesh.missingParts[number] != 1) {
            continue;
        }

        const PolyteGroupRecord group = mesh.tables.Group(number);
        CloseGroup(mesh, group);

        for (const uint32 parent : mesh.tables.Parents(group)) {
            const uint32 unit = mesh.pages[parent >> PolytePlacePageShift].unit;
            const uint32 cluster = parent & PolytePlaceClusterMask;
            const uint32 word =
                unit * polyte_layout::PolyteLeafUnitWords + cluster / PolyteLeafWordBits;
            leaves_[word] |= 1u << (cluster % PolyteLeafWordBits);
            (void)dirtyLeaves_.Mark(word);
        }
    }

    pages_.Free(mesh.pages[page].unit);
    mesh.pages[page].unit = PolyteNoUnit;
    mesh.pages[page].state = PageState::Absent;
    HoldDependencies(mesh, page, false);
    // 번호(RevisionOf)는 올리지 않는다.
    ++evictedPages_;
    return Result<void>::Success();
}

// 설정이 자리를 줄였으면 화면이 쓰는 page까지 오래된 차례로 내린다.
Result<void> PolytePageStreaming::TrimPool() noexcept {
    if (pages_.StreamingPages() <= pages_.StreamingCapacity()) {
        return Result<void>::Success();
    }

    if (auto collected = CollectVictims(true); !collected) {
        return collected;
    }

    while (pages_.StreamingPages() > pages_.StreamingCapacity()) {
        auto evicted = EvictOne();
        if (!evicted) {
            return Result<void>::Failure(evicted.Error());
        }

        if (!evicted.Value()) {
            break;
        }
    }

    // 이 뒤의 읽기가 화면이 쓰는 page를 내리지 않게 후보를 다시 모은다.
    victimsReady_ = false;
    return Result<void>::Success();
}

Result<uint32> PolytePageStreaming::TakeStreamingUnit() noexcept {
    auto unit = pages_.AllocateStreaming();
    // 하나를 내리면 반드시 자리가 난다. 줄인 자리보다 많이 쓰고 있을 때만 다시 온다.
    while (!unit && unit.Error() == ErrorCode::CapacityExceeded) {
        auto evicted = EvictOne();
        if (!evicted || !evicted.Value()) {
            return Result<uint32>::Failure(evicted ? ErrorCode::CapacityExceeded : evicted.Error());
        }

        unit = pages_.AllocateStreaming();
    }

    return unit;
}

Result<void> PolytePageStreaming::IssueReads() noexcept {
    for (; nextWanted_ < wanted_.Size(); ++nextWanted_) {
        const Wanted& wanted = wanted_[nextWanted_];
        // 요청을 받은 뒤 메시가 바뀌었을 수 있다.
        Mesh* mesh = meshes_[wanted.row].Get();
        if (mesh == nullptr || !mesh->tracked || !mesh->ready ||
            wanted.page >= mesh->pages.Size() || wanted.page < mesh->tables.Counts().rootPages ||
            mesh->pages[wanted.page].state != PageState::Absent) {
            continue;
        }

        bool reachable = true;
        bool failed = false;
        for (const uint32 other : mesh->tables.Dependencies(mesh->tables.Page(wanted.page))) {
            failed = failed || mesh->pages[other].state == PageState::Failed;
            reachable = reachable && mesh->pages[other].state != PageState::Absent;
        }

        if (failed) {
            if (auto given = FailPage(*mesh, wanted.page, ErrorCode::None); !given) {
                return given;
            }

            continue;
        }

        if (!reachable) {
            continue;
        }

        if (reads_.Size() >= PolyteMaxPendingReads) {
            break;
        }

        auto started = StartRead(wanted.row, *mesh, wanted.page);
        if (!started) {
            return started.Error() == ErrorCode::CapacityExceeded ? Result<void>::Success()
                                                                  : Move(started);
        }
    }

    return Result<void>::Success();
}

Result<void> PolytePageStreaming::StartRead(uint32 row, Mesh& mesh, uint32 page) noexcept {
    // 다 읽은 뒤에 자리가 없는 일이 없게 먼저 잡는다. 이 page가 기대는 page는 그 전에 붙든다.
    HoldDependencies(mesh, page, true);
    auto unit = TakeStreamingUnit();
    if (!unit) {
        HoldDependencies(mesh, page, false);
        if (unit.Error() == ErrorCode::CapacityExceeded && !poolFullReported_) {
            poolFullReported_ = true;
            Log::Info(LogRenderer,
                      "The Polyte streaming pool is full ({Pages} pages, all in use); the "
                      "remaining pages are not loaded and the meshes keep the coarser detail "
                      "(render.polyte.streaming.pool_mb, reported once)",
                      pages_.StreamingPages());
        }

        return Result<void>::Failure(unit.Error());
    }

    mesh.pages[page].unit = unit.Value();
    mesh.pages[page].state = PageState::Reading;
    const auto abandon = [&](ErrorCode error) noexcept {
        AbandonPage(mesh, page, PageState::Absent);
        return Result<void>::Failure(error);
    };
    auto made = UniquePtr<Read>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return abandon(made.Error());
    }

    Read& read = *made.Value();
    if (auto sized = read.buffer.TryResize(mesh.pageBytes[page]); !sized) {
        return abandon(sized.Error());
    }

    if (auto reserved = reads_.TryEnsureCapacity(reads_.Size() + 1); !reserved) {
        return abandon(reserved.Error());
    }

    read.row = row;
    read.page = page;
    read.attempts = 1;
    read.read.part = page;
    read.read.destination = Span<uint8>(read.buffer.Data(), read.buffer.Size());
    if (auto started = StartStreamRead(*mesh.source, read.read, read.signal, false, read.inFlight);
        !started) {
        if (started.Error() == ErrorCode::OutOfMemory) {
            return abandon(started.Error());
        }

        auto given = FailPage(mesh, page, started.Error());
        return given ? Move(given) : abandon(given.Error());
    }

    ++mesh.reads;
    (void)reads_.TryPushBack(Move(made.Value()));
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
        for (uint32 group = 0; group < counts.groups; ++group) {
            CloseGroup(*mesh, mesh->tables.Group(group));
        }

        meshRows_[row].y = 0;
    }

    wanted_.Clear();
    nextWanted_ = 0;
    requestedPages_ = 0;
    usedPages_ = 0;
    quality_.Reset();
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
    dirtyAttachments_.Clear();
}

uint32 PolytePageStreaming::WaitingRootMeshes() const noexcept {
    uint32 waiting = 0;
    for (const UniquePtr<Mesh>& mesh : meshes_) {
        waiting += mesh != nullptr && mesh->tracked && !mesh->ready && !mesh->noRootSpace ? 1u : 0u;
    }

    return waiting;
}

PolyteStreamingStats PolytePageStreaming::Stats() const noexcept {
    PolyteStreamingStats stats;
    stats.meshes = liveMeshes_;
    stats.rootPages = pages_.RootPages();
    stats.streamingPages = pages_.StreamingPages();
    stats.requestedPages = requestedPages_;
    stats.usedPages = usedPages_;
    stats.evictedPages = evictedPages_;
    for (const UniquePtr<Read>& read : reads_) {
        stats.pendingReads += read->inFlight ? 1u : 0u;
    }

    for (const UniquePtr<Mesh>& mesh : meshes_) {
        if (mesh == nullptr || !mesh->tracked) {
            continue;
        }

        stats.readyMeshes += mesh->ready ? 1u : 0u;
        for (const Page& page : mesh->pages) {
            stats.failedPages += page.state == PageState::Failed ? 1u : 0u;
            // 읽고 있는 page도 자리를 갖는다.
            stats.streamingPages -= page.state == PageState::Reading ? 1u : 0u;
        }
    }

    return stats;
}

} // namespace rocks::render
