#include <PolyteBuild/PolyteEncode.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Shared/PolyteLayout.h>
#include <Task/ParallelFor.h>

#include "PolyteAttachmentCode.h"
#include "PolyteClusterCode.h"
#include "PolyteHierarchy.h"
#include "PolytePagePlan.h"
#include "PolytePositionGrid.h"
#include "PolyteWindowOrder.h"
#include "PolyteWorkMesh.h"

static_assert(rocks::PolytePageLayoutVersion == rocks::polyte_layout::PolyteLayoutVersion,
              "The page layout version of the cook key follows the shared layout");
static_assert(rocks::PolyteMaxInfluences == rocks::polyte_layout::PolyteLayoutMaxInfluences);
static_assert(rocks::polyte_build::PolyteBoneSetSize == rocks::polyte_layout::PolyteLayoutMaxBones);

namespace rocks {

namespace {

namespace polyte_encode {

using namespace polyte_build;
using namespace polyte_layout;

// 자동일 때의 정밀도다(UE).
constexpr uint32 AutoNormalBits = 8;
constexpr uint32 AutoTangentBits = 7;
constexpr uint32 AutoBoneWeightBits = 8;

uint32 ChooseBits(int32 requested, uint32 automatic, uint32 least, uint32 most) noexcept {
    if (requested < 0) {
        return automatic;
    }

    return math::Min(math::Max(static_cast<uint32>(requested), least), most);
}

class Encoder {
public:
    Encoder(const PolyteDag& dag, const PolyteEncodeSettings& settings, Allocator& scratch,
            PolyteEncodedMesh& out, PolyteEncodeIssue& issue) noexcept
        : dag_(dag), settings_(settings), out_(out), issue_(issue), pieces_(scratch),
          codes_(scratch), plan_(scratch), partGrids_(scratch), scratch_(scratch) {
    }

    Result<void> Run() noexcept {
        out_.format = dag_.set.format;
        out_.boneCount = dag_.boneCount;
        out_.normalBits = ChooseBits(settings_.normalPrecision, AutoNormalBits, PolyteMinNormalBits,
                                     PolyteMaxNormalBits);
        out_.tangentBits = out_.format.tangents
                               ? ChooseBits(settings_.tangentPrecision, AutoTangentBits,
                                            PolyteMinTangentBits, PolyteMaxTangentBits)
                               : 0;
        out_.boneWeightBits =
            out_.format.influences != 0
                ? ChooseBits(settings_.boneWeightPrecision, AutoBoneWeightBits,
                             PolyteLayoutMinBoneWeightBits, PolyteLayoutMaxBoneWeightBits)
                : 0;
        format_.normalBits = out_.normalBits;
        format_.tangentBits = out_.tangentBits;
        format_.boneWeightBits = out_.boneWeightBits;

        if (auto ordered = OrderPieces(); !ordered) {
            return ordered;
        }

        if (auto chosen = ChooseGrids(); !chosen) {
            return chosen;
        }

        if (auto measured = Measure(); !measured) {
            return measured;
        }

        if (auto planned = PlanPages(dag_, pieces_.View(), codes_.View(),
                                     settings_.minimumResidencyKb, plan_, out_);
            !planned) {
            return NoteSize(planned);
        }

        if (auto built = BuildHierarchy(dag_, codes_.View(), plan_, out_); !built) {
            return NoteSize(built);
        }

        if (auto written = WriteAttachments(dag_, format_.boneWeightBits, out_); !written) {
            return written;
        }

        return WritePages();
    }

private:
    // 부품은 자기 공간에서 자기 격자에 놓는다. 이웃 부품과 함께 쓰는 정점이 없으므로 격자가 달라도
    // 틈이 생기지 않는다.
    Result<void> ChooseGrids() noexcept {
        const auto choose = [this](Span<const PolyteCluster> clusters, int32 finer,
                                   PositionGrid& out) noexcept {
            auto grid = ChoosePositionGrid(clusters, settings_.positionPrecision, finer);
            if (!grid) {
                issue_ = PolyteEncodeIssue::PositionRange;
                return Result<void>::Failure(grid.Error());
            }

            out = grid.Value();
            return Result<void>::Success();
        };
        const Span<const PolyteCluster> clusters = dag_.set.clusters.View();
        const usize parts = dag_.parts.Size();
        Array<float> stretches(scratch_);
        if (!partGrids_.TryResize(parts) || !stretches.TryResize(parts)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PolyteAttachment& attachment : dag_.attachments) {
            float& stretch = stretches[attachment.part];
            stretch = math::Max(stretch, attachment.stretch);
        }

        usize firstMeshCluster = 0;
        for (usize index = 0; index < parts; ++index) {
            const PolyteAssemblyPart& part = dag_.parts[index];
            if (auto chosen = choose(clusters.Slice(part.firstCluster, part.clusterCount),
                                     stretches[index] > 0.0f ? FinerPrecision(stretches[index]) : 0,
                                     partGrids_[index]);
                !chosen) {
                return chosen;
            }

            firstMeshCluster = usize{part.firstCluster} + part.clusterCount;
        }

        if (auto chosen =
                choose(clusters.Slice(firstMeshCluster, clusters.Size() - firstMeshCluster), 0,
                       format_.grid);
            !chosen) {
            return chosen;
        }

        out_.positionPrecision = format_.grid.Precision();
        return Result<void>::Success();
    }

    CodeFormat FormatOf(const ClusterPiece& piece) const noexcept {
        CodeFormat format = format_;
        const uint32 part = dag_.PartOfCluster(piece.source);
        if (part < partGrids_.Size()) {
            format.grid = partGrids_[part];
            format.boneWeightBits = 0;
        }

        return format;
    }

    template <class Body>
    Result<void> ForEach(usize count, const Body& body) noexcept {
        struct Job {
            const Body* body = nullptr;
            usize begin = 0;
            usize end = 0;
        };

        const auto run = [&](usize begin, usize end) noexcept -> ErrorCode {
            Job job{&body, begin, end};
            platform::RunWithDeterministicFloatingPoint(
                [](void* context) noexcept {
                    const Job& part = *static_cast<const Job*>(context);
                    for (usize index = part.begin; index < part.end; ++index) {
                        (*part.body)(index);
                    }
                },
                &job);
            return ErrorCode::None;
        };
        if (settings_.scheduler != nullptr) {
            return ParallelFor(*settings_.scheduler, scratch_, count, run);
        }

        (void)run(0, count);
        return Result<void>::Success();
    }

    Result<void> NoteSize(const Result<void>& failed) noexcept {
        if (failed.Error() == ErrorCode::CapacityExceeded) {
            issue_ = PolyteEncodeIssue::TooLarge;
        } else if (failed.Error() == ErrorCode::Unsupported) {
            issue_ = PolyteEncodeIssue::TooDeep;
        }

        return Result<void>::Failure(failed.Error());
    }

    // cluster마다 조각을 만든다. 정점이 256개를 넘은 것은 따로 나눈다.
    Result<void> OrderPieces() noexcept {
        const usize count = dag_.set.clusters.Size();
        if (auto sized = pieces_.TryResize(count); !sized) {
            return sized;
        }

        if (auto ordered = ForEach(
                count,
                [this](usize index) noexcept {
                    const PolyteCluster& cluster = dag_.set.clusters[index];
                    ClusterPiece& piece = pieces_[index];
                    piece.source = static_cast<uint32>(index);
                    if (cluster.IsVoxels()) {
                        piece.voxels = true;
                        piece.vertexCount = cluster.vertexCount;
                        return;
                    }

                    uint8 chosen[PolyteClusterMaxTriangles];
                    for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
                        chosen[triangle] = static_cast<uint8>(triangle);
                    }

                    WindowOrder order;
                    OrderForWindow(dag_.set.Triangles(cluster), dag_.set.TriangleSections(cluster),
                                   Span<const uint8>(chosen, cluster.triangleCount), order);
                    Store(order, piece);
                });
            !ordered) {
            return ordered;
        }

        uint64 vertices = 0;
        for (usize index = 0; index < count; ++index) {
            if (!pieces_[index].voxels && pieces_[index].vertexCount > PolyteClusterMaxVertices) {
                if (auto split = Split(static_cast<uint32>(index)); !split) {
                    return split;
                }
            }

            vertices += dag_.set.clusters[index].vertexCount;
        }

        uint64 stored = 0;
        for (const ClusterPiece& piece : pieces_) {
            stored += piece.vertexCount;
        }

        out_.repeatedVertices = stored > vertices ? static_cast<uint32>(stored - vertices) : 0;
        out_.clusterCount = static_cast<uint32>(pieces_.Size());
        // voxel cluster는 나누지 않으므로 계층의 수가 곧 적는 수다.
        out_.voxelClusterCount = 0;
        out_.brickCount = 0;
        out_.voxelCount = 0;
        for (const PolyteCluster& cluster : dag_.set.clusters) {
            if (cluster.IsVoxels()) {
                ++out_.voxelClusterCount;
                out_.brickCount += cluster.brickCount;
                out_.voxelCount += cluster.vertexCount;
            }
        }

        return Result<void>::Success();
    }

    // 정점이 넘치면 정점은 옮기지 않고 삼각형 차례만 옮긴다.
    static void Store(const WindowOrder& order, ClusterPiece& piece) noexcept {
        piece.vertexCount = order.vertexCount;
        piece.triangleCount = order.triangleCount;
        for (uint32 triangle = 0; triangle < order.triangleCount; ++triangle) {
            piece.sources[triangle] = order.sources[triangle];
            for (uint32 corner = 0; corner < 3; ++corner) {
                piece.corners[triangle][corner] =
                    static_cast<uint8>(order.corners[triangle][corner]);
            }
        }

        for (uint32 vertex = 0;
             vertex < order.vertexCount && order.vertexCount <= PolyteClusterMaxVertices;
             ++vertex) {
            piece.vertices[vertex] = order.vertices[vertex];
        }
    }

    // 삼각형을 반으로 나누어 다시 줄세운다. 삼각형이 85개 이하면 정점이 256개를 넘을 수 없으므로
    // 끝난다.
    Result<void> Split(uint32 number) noexcept {
        const PolyteCluster& cluster = dag_.set.clusters[pieces_[number].source];
        const ClusterPiece whole = pieces_[number];
        const uint32 half = whole.triangleCount / 2;
        const uint32 added = static_cast<uint32>(pieces_.Size());
        if (auto grown = pieces_.TryPushBack(ClusterPiece{}); !grown) {
            return grown;
        }

        pieces_[added].source = whole.source;
        pieces_[added].next = whole.next;
        pieces_[number].next = added;
        const Span<const uint8> chosen(whole.sources, whole.triangleCount);
        const uint32 numbers[] = {number, added};
        const Span<const uint8> halves[] = {chosen.Slice(0, half),
                                            chosen.Slice(half, whole.triangleCount - half)};
        for (uint32 index = 0; index < 2; ++index) {
            WindowOrder order;
            OrderForWindow(dag_.set.Triangles(cluster), dag_.set.TriangleSections(cluster),
                           halves[index], order);
            Store(order, pieces_[numbers[index]]);
            if (order.vertexCount > PolyteClusterMaxVertices) {
                if (auto again = Split(numbers[index]); !again) {
                    return again;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Measure() noexcept {
        if (auto sized = codes_.TryResize(pieces_.Size()); !sized) {
            return sized;
        }

        return ForEach(pieces_.Size(), [this](usize index) noexcept {
            MeasureCluster(dag_.set, pieces_[index], FormatOf(pieces_[index]), codes_[index]);
        });
    }

    Result<void> WritePages() noexcept {
        uint64 words = 0;
        for (PolyteEncodedPage& page : out_.pages) {
            page.firstWord = static_cast<uint32>(words);
            words += page.wordCount;
        }

        if (words > NumericLimits<uint32>::Max()) {
            issue_ = PolyteEncodeIssue::TooLarge;
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto filled = FillArray(out_.pageWords, static_cast<usize>(words), 0u); !filled) {
            return filled;
        }

        return ForEach(out_.pages.Size(),
                       [this](usize index) noexcept { WritePage(static_cast<uint32>(index)); });
    }

    void WritePage(uint32 number) noexcept {
        const PolyteEncodedPage& page = out_.pages[number];
        const Span<uint32> words = out_.pageWords.View().Slice(page.firstWord, page.wordCount);
        const Span<const uint32> pieces =
            plan_.pieces.View().Slice(plan_.pageStarts[number], page.clusterCount);
        words[PolytePageClusterCount] = page.clusterCount;
        words[PolytePageVersion] = PolyteLayoutVersion;

        // 같은 종류를 모아 둔다. 래스터는 삼각형과 위치만, 셰이딩은 속성을 주로 읽는다.
        ClusterPlaces places;
        places.info = PolytePageHeaderWords + page.clusterCount * PolyteClusterWords;
        places.triangles = places.info;
        for (const uint32 piece : pieces) {
            places.triangles += codes_[piece].infoWords;
        }

        places.positions = places.triangles;
        for (const uint32 piece : pieces) {
            places.positions += codes_[piece].triangleWords;
        }

        places.attributes = places.positions;
        for (const uint32 piece : pieces) {
            places.attributes += codes_[piece].positionWords;
        }

        places.skin = places.attributes;
        for (const uint32 piece : pieces) {
            places.skin += codes_[piece].attributeWords;
        }

        for (uint32 index = 0; index < page.clusterCount; ++index) {
            const ClusterCode& code = codes_[pieces[index]];
            const ClusterPiece& piece = pieces_[pieces[index]];
            WriteCluster(dag_.set, piece, FormatOf(piece), code, places, index, words);
            places.info += code.infoWords;
            places.triangles += code.triangleWords;
            places.positions += code.positionWords;
            places.attributes += code.attributeWords;
            places.skin += code.skinWords;
        }
    }

    const PolyteDag& dag_;
    const PolyteEncodeSettings& settings_;
    PolyteEncodedMesh& out_;
    PolyteEncodeIssue& issue_;
    CodeFormat format_;
    Array<ClusterPiece> pieces_;
    Array<ClusterCode> codes_;
    PagePlan plan_;
    // 부품마다의 위치 격자다. format_의 것은 바탕 메시와 거친 단계의 것이다.
    Array<PositionGrid> partGrids_;
    Allocator& scratch_;
};

struct EncodeJob {
    Encoder* encoder = nullptr;
    ErrorCode error = ErrorCode::None;
};

} // namespace polyte_encode

} // namespace

Result<void> EncodePolyteDag(const PolyteDag& dag, const PolyteEncodeSettings& settings,
                             PolyteEncodedMesh& out, PolyteEncodeIssue* issue) noexcept {
    PolyteEncodeIssue found = PolyteEncodeIssue::None;
    if (dag.set.clusters.IsEmpty() || dag.groups.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.pages.GetAllocator();
    PolyteEncodedMesh built(allocator);
    polyte_encode::Encoder encoder(
        dag, settings, settings.scratch != nullptr ? *settings.scratch : allocator, built, found);
    polyte_encode::EncodeJob job{&encoder};
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            auto& run = *static_cast<polyte_encode::EncodeJob*>(context);
            auto done = run.encoder->Run();
            run.error = done ? ErrorCode::None : done.Error();
        },
        &job);
    if (issue != nullptr) {
        *issue = found;
    }

    if (job.error != ErrorCode::None) {
        return Result<void>::Failure(job.error);
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
