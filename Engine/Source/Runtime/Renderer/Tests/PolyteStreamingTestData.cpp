#include "PolyteStreamingTestData.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteData/PolytePageView.h>

#include "../../../../Shaders/Shared/PolyteLayout.h"

namespace rocks::polyte_streaming_test {

namespace layout = polyte_layout;

void StreamedMesh::Build(const polyte_test::TestMesh& mesh, uint32 sectionCount,
                         uint32 rootPageCount, const polyte_test::TestSkin* skin) {
    Allocator& allocator = tables.GetAllocator();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(skin != nullptr ? skin->InputOf(mesh) : mesh.Input(), dag));
    Build(dag, sectionCount, rootPageCount);
}

void StreamedMesh::Build(const polyte_test::TestTree& tree, uint32 sectionCount,
                         uint32 rootPageCount) {
    PolyteDag dag(tables.GetAllocator());
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    Build(dag, sectionCount, rootPageCount);
}

void StreamedMesh::Build(const PolyteDag& dag, uint32 sectionCount, uint32 rootPageCount) {
    PolyteEncodeSettings settings;
    settings.minimumResidencyKb = rootPageCount * 32;
    REQUIRE(EncodePolyteDag(dag, settings, encoded));
    REQUIRE(AppendPolyteTables(encoded, tables));
    for (uint32 page = 0; page < PageCount(); ++page) {
        const Span<const uint8> bytes = PageBytes(page);
        REQUIRE(pageBytes.TryPushBack(static_cast<uint32>(bytes.Size())));
        if (page < encoded.rootPageCount) {
            REQUIRE(rootPages.TryAppend(bytes));
        }
    }

    sections = sectionCount;
    for (uint32 page = 0; page < PageCount(); ++page) {
        auto opened = PolytePageView::Open(encoded.PageWords(encoded.pages[page]), sectionCount,
                                           encoded.boneCount, !encoded.attachments.IsEmpty());
        REQUIRE(opened);
        for (uint32 index = 0; index < opened.Value().ClusterCount(); ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            finestTriangles += cluster.finest ? cluster.triangleCount : 0;
        }
    }
}

render::RenderMeshPolyteDesc StreamedMesh::Desc(render::RenderStreamSource* source) const noexcept {
    render::RenderMeshPolyteDesc desc;
    desc.counts = PolyteTableCountsOf(encoded);
    desc.sectionCount = sections;
    desc.positionPrecision = encoded.positionPrecision;
    desc.normalBits = encoded.normalBits;
    desc.tangentBits = encoded.tangentBits;
    desc.texCoordChannels = encoded.format.texCoordChannels;
    desc.colors = encoded.format.colors;
    desc.voxels = encoded.voxelClusterCount != 0;
    desc.fallbackError = fallbackError;
    desc.tables = Span<const uint8>(reinterpret_cast<const uint8*>(tables.Data()),
                                    tables.Size() * sizeof(uint32));
    desc.pageBytes = pageBytes.View();
    desc.rootPages = rootPages.View();
    desc.source = source;
    return desc;
}

Result<void> PageSource::Read(render::RenderStreamRead& read,
                              render::RenderStreamPriority) noexcept {
    ++reads;
    if (failStart != ErrorCode::None) {
        return Result<void>::Failure(failStart);
    }

    return pending.TryPushBack(&read);
}

void PageSource::Complete(usize index, ErrorCode error, bool corrupt) noexcept {
    render::RenderStreamRead& read = *pending[index];
    (void)pending.TryRemoveAt(index);
    if (error == ErrorCode::None) {
        const Span<const uint8> bytes = mesh_->PageBytes(read.part);
        platform::MemoryCopy(read.destination.Data(), bytes.Data() + read.offset,
                             read.destination.Size());
        if (corrupt) {
            read.destination.Data()[0] ^= 1;
        }
    }

    read.complete(read, error);
}

void GpuMirror::Upload(render::PolytePageStreaming& streaming, bool all) {
    REQUIRE(pages.TryResize(usize{streaming.SlotCount()} * layout::PolyteStreamingPageWords));
    for (const render::PolytePageUpload& upload : streaming.Uploads()) {
        uint32* target = pages.Data() + usize{upload.unit} * layout::PolyteRootPageWords;
        platform::MemoryCopy(target, streaming.UploadData().Data() + upload.firstByte,
                             upload.byteCount);
    }

    const auto follow = [all](auto& target, const auto& source,
                              Span<const render::ElementRange> dirty, usize stride) {
        const usize before = all ? 0 : math::Min(target.Size(), source.Size());
        REQUIRE(target.TryResize(source.Size()));
        for (const render::ElementRange& range : dirty) {
            const usize end = math::Min((usize{range.first} + range.count) * stride, before);
            for (usize index = usize{range.first} * stride; index < end; ++index) {
                target[index] = source[index];
            }
        }

        for (usize index = before; index < source.Size(); ++index) {
            target[index] = source[index];
        }
    };
    follow(hierarchy, streaming.Hierarchy(), streaming.DirtyHierarchy(), layout::PolyteNodeWords);
    follow(leaves, streaming.Leaves(), streaming.DirtyLeaves(), 1);
    follow(rows, streaming.MeshRows(), streaming.DirtyMeshRows(), 1);
    follow(attachments, streaming.Attachments(), streaming.DirtyAttachments(), 1);
    streaming.MarkUploaded();
}

namespace {

Result<PolytePageView> OpenMirrorPage(const GpuMirror& gpu, uint32 unit, uint32 sectionCount) {
    // page의 진짜 길이는 표에 없으므로 자리 하나를 모두 준다.
    const usize start = usize{unit} * layout::PolyteRootPageWords;
    const usize length =
        math::Min(gpu.pages.Size() - start, usize{layout::PolyteStreamingPageWords});
    return PolytePageView::Open(Span<const uint32>(gpu.pages.Data() + start, length), sectionCount);
}

void AppendCorners(const PolytePageView& page, const PolytePageCluster& cluster,
                   Array<Vec3>& corners) {
    for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
        uint32 vertices[3] = {};
        page.Triangle(cluster, triangle, vertices);
        for (const uint32 vertex : vertices) {
            REQUIRE(corners.TryPushBack(page.Position(cluster, vertex)));
        }
    }
}

} // namespace

void AppendClusterCorners(const GpuMirror& gpu, uint32 place, uint32 sectionCount,
                          Array<Vec3>& corners) {
    const auto opened = OpenMirrorPage(gpu, place >> layout::PolytePlaceUnitShift, sectionCount);
    REQUIRE(opened);
    const PolytePageView& page = opened.Value();
    const uint32 cluster = place & layout::PolytePlaceClusterBits;
    REQUIRE(cluster < page.ClusterCount());
    AppendCorners(page, page.Cluster(cluster), corners);
}

namespace {

// attachments는 붙임 표다. 조립 메시가 아니면 비어 있다.
void SelectCut(const GpuMirror& gpu, uint32 row, float allowedError, uint32 sectionCount,
               Span<const uint32> attachments, MirrorCut& out) {
    Allocator& allocator = out.corners.GetAllocator();
    const shader::ShaderUint4 mesh = gpu.rows[row];
    struct Visit {
        uint32 node = 0;
        uint32 depth = 0;
        uint32 attachment = PolyteNoAttachment;
        // 붙임이 길이를 늘리는 배수다.
        float stretch = 1.0f;
    };

    Array<Visit> stack(allocator);
    if (mesh.y != 0) {
        REQUIRE(stack.TryPushBack(Visit{mesh.x, 1, PolyteNoAttachment, 1.0f}));
    }

    while (!stack.IsEmpty()) {
        const Visit visit = stack.Last();
        REQUIRE(stack.TryPopBack());
        CHECK(visit.depth <= mesh.y);
        const uint32* words = gpu.hierarchy.Data() + usize{visit.node} * layout::PolyteNodeWords;
        for (uint32 slot = 0; slot < layout::PolyteNodeChildren; ++slot) {
            const uint32* const childInfo =
                words + layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords;
            const uint32 info = childInfo[1];
            const uint32 reference = words[layout::PolyteNodeBoxExtent + slot * 4 + 3];
            const float parentError = platform::PlatformMath::HalfToFloat(
                static_cast<uint16>(words[layout::PolyteNodeBoxCenter + slot * 4 + 3] >> 16));
            if (info == 0 || !(parentError * visit.stretch > allowedError) ||
                reference == layout::PolyteNodeNotLoaded) {
                continue;
            }

            if ((info & layout::PolyteNodeInterior) != 0) {
                Visit next{reference, visit.depth + 1, visit.attachment, visit.stretch};
                if (childInfo[3] != 0) {
                    CHECK(visit.attachment == PolyteNoAttachment);
                    next.attachment = childInfo[3] - 1;
                    next.stretch = ReadPolyteAttachment(attachments.Slice(usize{next.attachment} *
                                                                              PolyteAttachmentWords,
                                                                          PolyteAttachmentWords))
                                       .stretch;
                }

                REQUIRE(stack.TryPushBack(next));
                continue;
            }

            const uint32 unit = reference >> layout::PolytePlaceUnitShift;
            const uint32 first = reference & layout::PolytePlaceClusterBits;
            const auto opened = OpenMirrorPage(gpu, unit, sectionCount);
            REQUIRE(opened);
            const PolytePageView& page = opened.Value();
            for (uint32 step = 0; step < (info & layout::PolyteNodeClusterCountMask); ++step) {
                const uint32 number = first + step;
                REQUIRE(number < page.ClusterCount());
                const PolytePageCluster cluster = page.Cluster(number);
                const uint32 word = unit * layout::PolyteLeafUnitWords + number / 32;
                const bool leaf = (gpu.leaves[word] >> (number % 32) & 1u) != 0;
                const bool abandoned =
                    (gpu.leaves[word + layout::PolyteLeafWordsPerUnit] >> (number % 32) & 1u) != 0;
                CHECK(leaf || !cluster.finest);
                if (!leaf && cluster.lodError * visit.stretch > allowedError) {
                    continue;
                }

                REQUIRE(out.drawn.TryPushBack(MirrorCut::Drawn{unit, number, visit.attachment,
                                                               cluster.finest, leaf, abandoned}));
                ++out.clusters;
                out.worstError = math::Max(out.worstError, cluster.lodError);
                AppendCorners(page, cluster, out.corners);
            }
        }
    }
}

} // namespace

void SelectMirrorCut(const GpuMirror& gpu, uint32 row, float allowedError, uint32 sectionCount,
                     MirrorCut& out) {
    SelectCut(gpu, row, allowedError, sectionCount, {}, out);
}

void SelectMirrorCut(const GpuMirror& gpu, uint32 row, float allowedError, const StreamedMesh& mesh,
                     MirrorCut& out) {
    SelectCut(gpu, row, allowedError, mesh.sections, mesh.encoded.attachmentWords.View(), out);
}

uint32 CountOpenEdges(const Array<Vec3>& corners) {
    Allocator& allocator = corners.GetAllocator();
    Array<uint32> places(allocator);
    CHECK(places.TryResize(corners.Size()));
    CHECK(FindSharedPositions(corners.View(), places.View()));
    // 방향을 뺀 모서리마다 +1과 −1을 더해 0이면 짝이 맞는다. 격자에서 길이가 0이 된 모서리는 뺀다.
    struct Edge {
        uint64 key = 0;
        int32 direction = 0;
    };

    Array<Edge> edges(allocator);
    for (usize first = 0; first < places.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            const uint64 from = places[first + corner];
            const uint64 to = places[first + (corner + 1) % 3];
            if (from != to) {
                CHECK(edges.TryPushBack(from < to ? Edge{from << 32 | to, 1}
                                                  : Edge{to << 32 | from, -1}));
            }
        }
    }

    algo::Sort(edges.View(), [](const Edge& a, const Edge& b) noexcept { return a.key < b.key; });
    uint32 open = 0;
    for (usize begin = 0; begin < edges.Size();) {
        int32 total = 0;
        usize end = begin;
        for (; end < edges.Size() && edges[end].key == edges[begin].key; ++end) {
            total += edges[end].direction;
        }

        open += total != 0 ? 1 : 0;
        begin = end;
    }

    return open;
}

void BuildSphere(StreamedMesh& out, uint32 rings, uint32 rootPageCount) {
    polyte_test::TestMesh sphere(out.tables.GetAllocator());
    polyte_test::MakeSphere(sphere, rings, rings * 2, 2);
    out.Build(sphere, 2, rootPageCount);
}

uint32 CheckClosed(const GpuMirror& gpu, uint32 row, const StreamedMesh& mesh) {
    constexpr float Errors[] = {0.0f, 0.02f, 0.2f, 2.0f, 1000.0f};
    uint32 finest = 0;
    for (const float error : Errors) {
        MirrorCut cut(gpu.pages.GetAllocator());
        SelectMirrorCut(gpu, row, error, mesh.sections, cut);
        CHECK(!cut.corners.IsEmpty());
        CHECK(CountOpenEdges(cut.corners) == 0);
        finest = math::Max(finest, static_cast<uint32>(cut.corners.Size() / 3));
    }

    return finest;
}

MirrorPages::MirrorPages(const GpuMirror& gpu, const StreamedMesh& mesh)
    : gpu_(gpu), mesh_(mesh), known_(gpu.pages.GetAllocator()) {
    CHECK(known_.TryResize(gpu.pages.Size() / layout::PolyteRootPageWords));
}

uint32 MirrorPages::PageOf(uint32 unit) {
    uint32& known = known_[unit];
    const usize start = usize{unit} * layout::PolyteRootPageWords;
    for (uint32 page = 0; known == 0 && page < mesh_.PageCount(); ++page) {
        const Span<const uint8> bytes = mesh_.PageBytes(page);
        const bool fits =
            start * sizeof(uint32) + bytes.Size() <= gpu_.pages.Size() * sizeof(uint32);
        const bool same =
            fits && platform::MemoryEquals(gpu_.pages.Data() + start, bytes.Data(), bytes.Size());
        known = same ? page + 1 : 0;
    }

    CHECK(known != 0);
    return known - 1;
}

uint32 CheckCovered(const GpuMirror& gpu, uint32 row, const StreamedMesh& mesh) {
    Allocator& allocator = gpu.pages.GetAllocator();
    polyte_test::EncodedCover cover(allocator);
    cover.Build(mesh.encoded, mesh.sections);
    MirrorPages pages(gpu, mesh);
    constexpr float Errors[] = {0.0f, 0.05f, 0.5f, 5.0f, 50.0f, 1.0e6f};
    uint32 finest = 0;
    for (const float error : Errors) {
        MirrorCut cut(allocator);
        SelectMirrorCut(gpu, row, error, mesh, cut);
        CHECK(!cut.drawn.IsEmpty());
        for (const MirrorCut::Drawn& drawn : cut.drawn) {
            cover.Draw(pages.PageOf(drawn.unit), drawn.cluster, drawn.attachment);
        }

        (void)cover.CheckAndClear();
        finest = math::Max(finest, static_cast<uint32>(cut.corners.Size() / 3));
    }

    return finest;
}

} // namespace rocks::polyte_streaming_test
