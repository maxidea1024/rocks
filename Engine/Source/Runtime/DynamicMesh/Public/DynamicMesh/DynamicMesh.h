#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SparseArray.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <DynamicMesh/IsolatedVertices.h>
#include <DynamicMesh/MeshAppendOffsets.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshCollapseOptions.h>
#include <DynamicMesh/MeshCompactMap.h>
#include <DynamicMesh/MeshEdgeCollapse.h>
#include <DynamicMesh/MeshEdgeFlip.h>
#include <DynamicMesh/MeshEdgeMerge.h>
#include <DynamicMesh/MeshEdgeMergeOptions.h>
#include <DynamicMesh/MeshEdgeSplit.h>
#include <DynamicMesh/MeshEditStatus.h>
#include <DynamicMesh/MeshFan.h>
#include <DynamicMesh/MeshIdRange.h>
#include <DynamicMesh/MeshIndexPair.h>
#include <DynamicMesh/MeshIndexTriple.h>
#include <DynamicMesh/MeshTrianglePoke.h>
#include <DynamicMesh/MeshVertexMerge.h>
#include <DynamicMesh/MeshVertexMergeOptions.h>
#include <DynamicMesh/MeshVertexSplit.h>

namespace rocks {

namespace detail {
struct DynamicMeshAccess;
}

// 정점·모서리·삼각형의 이웃 관계를 늘 맞게 유지하는 삼각형 메시다(UE FDynamicMesh3 —
// Docs/Design/DynamicMesh 5장). 한 자리를 고칠 때 메시 전체를 다시 만들지 않는다.
//
// 번호는 그 요소를 지울 때까지 바뀌지 않고, 지운 번호는 다시 쓴다. 번호가 이어져 있지 않을 수
// 있으므로 반복은 Vertices()·Edges()·Triangles()로 한다. 모서리에는 삼각형이 하나나 둘 붙는다.
// 삼각형 (a, b, c)의 앞면 법선은 Cross(c - a, b - a) 방향이다(정적 메시와 같다).
//
// 사용 예(사각형 하나를 만들고 정점 둘레를 본다):
//   DynamicMesh mesh(allocator);
//   uint32 corners[4];
//   for (uint32 i = 0; i < 4; ++i) {
//       auto added = mesh.AddVertex(points[i]);
//       if (!added) { return Result<void>::Failure(added.Error()); }
//       corners[i] = added.Value();
//   }
//   uint32 first = InvalidMeshId;
//   uint32 second = InvalidMeshId;
//   MeshEditStatus status = mesh.AddTriangle({corners[0], corners[1], corners[2]}, first);
//   if (status == MeshEditStatus::Ok) {
//       status = mesh.AddTriangle({corners[0], corners[2], corners[3]}, second);
//   }
//   if (status != MeshEditStatus::Ok) { return Result<void>::Failure(ToErrorCode(status)); }
//   for (uint32 edge : mesh.VertexEdges(corners[0])) { Use(mesh.EdgeVertices(edge)); }
//
// 오류: 편집이 실패하면 메시는 부르기 전과 같다(메모리가 모자란 경우도 같다. 잡아 둔 용량만 늘 수
// 있다). 없는 번호로 조회하면 프로세스를 끝낸다. 확실하지 않으면 IsVertex 등으로 먼저 본다.
// 수명: allocator는 메시보다 오래 산다. 반복 중에는 메시를 고치지 않는다.
// 스레드: 동기화하지 않는다. 고치는 스레드가 없으면 여러 스레드가 함께 읽어도 된다.
class ROCKS_DYNAMICMESH_API DynamicMesh {
    struct Vertex {
        Vec3d position;
        // 모서리 고리의 시작이다. 고리가 비면 InvalidMeshId다.
        uint32 firstEdge = InvalidMeshId;
        uint32 edgeCount = 0;
        uint32 triangleCount = 0;
    };

    // 정점마다 붙은 모서리는 원형 고리를 이룬다. next[side]·previous[side]는 정점 vertices[side]의
    // 고리에서 앞뒤 모서리다.
    struct Edge {
        // 작은 번호가 먼저다.
        MeshIndexPair vertices;
        // 하나뿐이면 둘째가 InvalidMeshId다.
        MeshIndexPair triangles;
        uint32 next[2] = {InvalidMeshId, InvalidMeshId};
        uint32 previous[2] = {InvalidMeshId, InvalidMeshId};
    };

    struct Triangle {
        MeshIndexTriple vertices;
        // i번 모서리는 정점 i와 i + 1을 잇는다.
        MeshIndexTriple edges;
    };

public:
    // 정점 하나의 모서리를 도는 범위다. 차례는 붙은 차례이고 둘레 차례가 아니다.
    class EdgeRing {
    public:
        class Iterator {
        public:
            Iterator() noexcept = default;
            Iterator(const DynamicMesh& mesh, uint32 vertex) noexcept
                : mesh_(&mesh), vertex_(vertex), first_(mesh.vertices_[vertex].firstEdge),
                  edge_(first_) {
            }

            uint32 operator*() const noexcept {
                return edge_;
            }

            Iterator& operator++() noexcept {
                const uint32 next = mesh_->NextEdge(edge_, vertex_);
                edge_ = next == first_ ? InvalidMeshId : next;
                return *this;
            }

            friend bool operator==(const Iterator& left, const Iterator& right) noexcept {
                return left.edge_ == right.edge_;
            }

        private:
            const DynamicMesh* mesh_ = nullptr;
            uint32 vertex_ = InvalidMeshId;
            uint32 first_ = InvalidMeshId;
            uint32 edge_ = InvalidMeshId;
        };

        EdgeRing(const DynamicMesh& mesh, uint32 vertex) noexcept : mesh_(&mesh), vertex_(vertex) {
        }

        Iterator begin() const noexcept {
            return Iterator(*mesh_, vertex_);
        }

        Iterator end() const noexcept {
            return Iterator();
        }

    private:
        const DynamicMesh* mesh_;
        uint32 vertex_;
    };

    // 정점 하나와 모서리로 이어진 정점을 도는 범위다. 정점마다 한 번씩 나온다.
    class NeighborRing {
    public:
        class Iterator {
        public:
            Iterator() noexcept = default;
            Iterator(const DynamicMesh& mesh, uint32 vertex) noexcept
                : mesh_(&mesh), vertex_(vertex), edge_(mesh, vertex) {
            }

            uint32 operator*() const noexcept {
                return mesh_->OtherVertex(*edge_, vertex_);
            }

            Iterator& operator++() noexcept {
                ++edge_;
                return *this;
            }

            friend bool operator==(const Iterator& left, const Iterator& right) noexcept {
                return left.edge_ == right.edge_;
            }

        private:
            const DynamicMesh* mesh_ = nullptr;
            uint32 vertex_ = InvalidMeshId;
            EdgeRing::Iterator edge_;
        };

        NeighborRing(const DynamicMesh& mesh, uint32 vertex) noexcept
            : mesh_(&mesh), vertex_(vertex) {
        }

        Iterator begin() const noexcept {
            return Iterator(*mesh_, vertex_);
        }

        Iterator end() const noexcept {
            return Iterator();
        }

    private:
        const DynamicMesh* mesh_;
        uint32 vertex_;
    };

    // 정점 하나에 붙은 삼각형을 도는 범위다. 삼각형마다 한 번씩 나온다.
    class TriangleRing {
    public:
        class Iterator {
        public:
            Iterator() noexcept = default;
            Iterator(const DynamicMesh& mesh, uint32 vertex) noexcept
                : mesh_(&mesh), vertex_(vertex), edge_(mesh, vertex) {
                Settle();
            }

            uint32 operator*() const noexcept {
                return mesh_->EdgeTriangles(*edge_)[side_];
            }

            Iterator& operator++() noexcept {
                Advance();
                Settle();
                return *this;
            }

            friend bool operator==(const Iterator& left, const Iterator& right) noexcept {
                return left.edge_ == right.edge_ && left.side_ == right.side_;
            }

        private:
            void Advance() noexcept {
                if (side_ == 0) {
                    side_ = 1;
                } else {
                    side_ = 0;
                    ++edge_;
                }
            }

            // 삼각형은 정점에 닿는 두 모서리에서 만난다. 정점에서 시작하는 모서리 쪽에서만 센다.
            void Settle() noexcept {
                while (edge_ != EdgeRing::Iterator()) {
                    const uint32 triangle = mesh_->EdgeTriangles(*edge_)[side_];
                    if (triangle != InvalidMeshId) {
                        const uint32 corner = mesh_->TriangleVertices(triangle).IndexOf(vertex_);
                        if (mesh_->TriangleEdges(triangle)[corner] == *edge_) {
                            return;
                        }
                    }

                    Advance();
                }
            }

            const DynamicMesh* mesh_ = nullptr;
            uint32 vertex_ = InvalidMeshId;
            EdgeRing::Iterator edge_;
            uint32 side_ = 0;
        };

        TriangleRing(const DynamicMesh& mesh, uint32 vertex) noexcept
            : mesh_(&mesh), vertex_(vertex) {
        }

        Iterator begin() const noexcept {
            return Iterator(*mesh_, vertex_);
        }

        Iterator end() const noexcept {
            return Iterator();
        }

    private:
        const DynamicMesh* mesh_;
        uint32 vertex_;
    };

    using VertexIdRange = MeshIdRange<Vertex>;
    using EdgeIdRange = MeshIdRange<Edge>;
    using TriangleIdRange = MeshIdRange<Triangle>;

    explicit DynamicMesh(Allocator& allocator) noexcept;

    // 내용과 속성 층을 넘긴다. other는 층도 없는 빈 메시로 남는다. 받는 쪽과 other의 버전은 저마다
    // 늘기만 한다. 대입하면 allocator도 other의 것이 된다.
    DynamicMesh(DynamicMesh&& other) noexcept;
    DynamicMesh& operator=(DynamicMesh&& other) noexcept;
    DynamicMesh(const DynamicMesh&) = delete;
    DynamicMesh& operator=(const DynamicMesh&) = delete;

    Allocator& GetAllocator() const noexcept {
        return vertices_.GetAllocator();
    }

    // ---- 요소와 번호 ----

    uint32 VertexCount() const noexcept {
        return static_cast<uint32>(vertices_.Size());
    }

    uint32 EdgeCount() const noexcept {
        return static_cast<uint32>(edges_.Size());
    }

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(triangles_.Size());
    }

    // 쓰고 있는 번호는 모두 이 값보다 작다. 번호로 찾는 배열을 만들 때 쓴다.
    uint32 VertexIdLimit() const noexcept {
        return static_cast<uint32>(vertices_.MaxIndex());
    }

    uint32 EdgeIdLimit() const noexcept {
        return static_cast<uint32>(edges_.MaxIndex());
    }

    uint32 TriangleIdLimit() const noexcept {
        return static_cast<uint32>(triangles_.MaxIndex());
    }

    bool IsVertex(uint32 vertex) const noexcept {
        return vertices_.IsValidIndex(vertex);
    }

    bool IsEdge(uint32 edge) const noexcept {
        return edges_.IsValidIndex(edge);
    }

    bool IsTriangle(uint32 triangle) const noexcept {
        return triangles_.IsValidIndex(triangle);
    }

    // 빈 번호가 하나도 없는지다(Compact를 할 일이 없다).
    bool IsCompact() const noexcept;

    VertexIdRange Vertices() const noexcept {
        return VertexIdRange(vertices_);
    }

    EdgeIdRange Edges() const noexcept {
        return EdgeIdRange(edges_);
    }

    TriangleIdRange Triangles() const noexcept {
        return TriangleIdRange(triangles_);
    }

    // 위치나 이웃이 바뀔 때마다 는다. 거부된 편집은 바꾸지 않는다.
    uint64 ShapeVersion() const noexcept {
        return shapeVersion_;
    }

    // 이웃이나 번호가 바뀔 때마다 는다.
    uint64 TopologyVersion() const noexcept {
        return topologyVersion_;
    }

    // 속성 층을 켜고 끄거나 층의 값을 바꿀 때마다 는다. 메시를 고치면서 함께 바뀐 값은 세지 않는다
    // (그때는 TopologyVersion이 는다).
    uint64 AttributeVersion() const noexcept {
        return attributeVersionBase_ + attributes_.Version();
    }

    // ---- 속성 ----

    // UV·법선·접선·색·머티리얼 번호 같은 층이다(UE FDynamicMeshAttributeSet). 처음에는 비어 있다.
    // 모든 편집이 켜 둔 층을 함께 고친다(Docs/Design/DynamicMesh 5.5절).
    MeshAttributes& Attributes() noexcept {
        return attributes_;
    }

    const MeshAttributes& Attributes() const noexcept {
        return attributes_;
    }

    // ---- 편집(DynamicMeshEdit.cpp) ----

    // 정점을 더하고 번호를 돌려준다. 오류: 유한하지 않은 위치는 InvalidArgument, 그 밖은
    // OutOfMemory·CapacityExceeded다.
    Result<uint32> AddVertex(const Vec3d& position) noexcept;

    // 번호를 정해 정점을 더한다. vertex가 VertexIdLimit()보다 크면 사이의 번호는 빈 번호가 된다.
    // 거부: InvalidValue, AlreadyExists.
    MeshEditStatus InsertVertex(uint32 vertex, const Vec3d& position) noexcept;

    // 삼각형을 더하고 없는 모서리를 만든다. 이웃과 도는 방향이 달라도 막지 않는다. 성공할 때만
    // triangle을 채운다. 거부: NotAVertex, RepeatedVertex, NonmanifoldEdge.
    MeshEditStatus AddTriangle(const MeshIndexTriple& vertices, uint32& triangle) noexcept;

    // 번호를 정해 삼각형을 더한다. 거부: InvalidValue, AlreadyExists와 AddTriangle의 것.
    MeshEditStatus InsertTriangle(uint32 triangle, const MeshIndexTriple& vertices) noexcept;

    // 삼각형을 지운다. 삼각형이 남지 않은 모서리는 함께 없어진다. 거부: NotATriangle.
    MeshEditStatus RemoveTriangle(uint32 triangle,
                                  IsolatedVertices isolated = IsolatedVertices::Remove) noexcept;

    // 정점과 거기 붙은 삼각형을 모두 지운다. 그래서 홀로 남은 이웃 정점은 남긴다. 거부: NotAVertex.
    MeshEditStatus RemoveVertex(uint32 vertex) noexcept;

    // 삼각형이 없는 정점을 지우고 그 수를 준다.
    uint32 RemoveIsolatedVertices() noexcept;

    // 삼각형의 번호를 두고 정점을 바꾼다. 두 정점이 그대로인 모서리는 번호도 그대로다.
    // 코너 값은 없어지고 삼각형 층의 값은 남는다. 거부:
    // NotATriangle과 AddTriangle의 것(이 삼각형이 지금 차지한 모서리 자리는 비어 있는 것으로 본다).
    MeshEditStatus SetTriangle(uint32 triangle, const MeshIndexTriple& vertices,
                               IsolatedVertices isolated = IsolatedVertices::Remove) noexcept;

    // 도는 방향을 뒤집는다. 정점 0과 1을 바꾼다. 법선 층의 값은 뒤집지 않는다. 거부: NotATriangle.
    MeshEditStatus ReverseTriangle(uint32 triangle) noexcept;
    void ReverseOrientation() noexcept;

    // 거부: NotAVertex, InvalidValue(유한하지 않은 위치).
    MeshEditStatus SetPosition(uint32 vertex, const Vec3d& position) noexcept;

    // 정점과 삼각형이 이 수가 될 때까지의 자리를 미리 잡는다. 모서리는 닫힌 메시의
    // 수(삼각형의 1.5배) 만큼 잡는다. 오류: 번호가 넘치면 CapacityExceeded, 그 밖은 allocator
    // 오류다.
    Result<void> Reserve(uint32 vertexCount, uint32 triangleCount) noexcept;

    // 요소를 모두 지운다. 잡아 둔 자리와 켜 둔 속성 층은 남긴다.
    void Clear() noexcept;

    // ---- 모서리 연산(DynamicMeshEdgeEdit.cpp, DynamicMeshCollapse.cpp, DynamicMeshMerge.cpp) ----
    //
    // 결과 구조체는 성공할 때만 채운다. t는 0–1이다. 벗어나거나 유한하지 않으면 InvalidValue다.
    //
    // 사용 예(긴 모서리를 한 번씩 나눈다. 새 모서리가 지운 번호를 다시 쓰면 그것도 볼 수 있다):
    //   const uint32 limit = mesh.EdgeIdLimit();
    //   for (uint32 edge = 0; edge < limit; ++edge) {
    //       if (!mesh.IsEdge(edge) || LengthOf(mesh, edge) <= longest) {
    //           continue;
    //       }
    //
    //       MeshEdgeSplit split;
    //       const MeshEditStatus status = mesh.SplitEdge(edge, 0.5, split);
    //       if (status == MeshEditStatus::OutOfMemory ||
    //           status == MeshEditStatus::TooManyElements) {
    //           return Result<void>::Failure(ToErrorCode(status));
    //       }
    //   }

    // 모서리 위에 정점을 하나 넣고 양쪽 삼각형을 둘로 나눈다. t는 EdgeVertices의 첫 정점에서 잰다.
    // 각 삼각형은 원래 돌던 방향을 지킨다. 거부: NotAnEdge, InvalidValue,
    // InvalidNeighborhood(앞뒤로 포갠 두 삼각형의 모서리다. 나누면 새 모서리에 삼각형이 넷 붙는다).
    MeshEditStatus SplitEdge(uint32 edge, double t, MeshEdgeSplit& split) noexcept;

    // 안쪽 모서리를 두 건너편 정점을 잇는 모서리로 바꾼다. 거부: NotAnEdge, IsBoundaryEdge,
    // OrientationMismatch, EdgeExists, InvalidNeighborhood(앞뒤로 포갠 두 삼각형),
    // AttributeSeam(코너 값의 이음매다).
    MeshEditStatus FlipEdge(uint32 edge, MeshEdgeFlip& flip) noexcept;

    // 삼각형 안에 정점을 넣어 셋으로 나눈다. weights는 세 정점의 무게다. 성분마다 0–1이고 합이
    // 1이어야 한다(오차 1e-6). 결과에는 합을 1로 맞춘 값을 담는다. 거부: NotATriangle,
    // InvalidValue.
    MeshEditStatus PokeTriangle(uint32 triangle, const Vec3d& weights,
                                MeshTrianglePoke& poke) noexcept;

    // remove를 keep으로 옮기고 그 사이의 모서리와 양쪽 삼각형을 없앤다. 거부: NotAVertex, NotAnEdge
    // (두 정점이 이어져 있지 않다), InvalidValue, InvalidNeighborhood, OrientationMismatch(메울
    // 구멍의 두 모서리가 같은 방향으로 돈다), CollapsesComponent, AttributeSeam(이음매가 끝나는
    // 모서리다. MeshOverlayBase::IsSeamEndEdge).
    MeshEditStatus CollapseEdge(uint32 keep, uint32 remove, double t,
                                const MeshCollapseOptions& options,
                                MeshEdgeCollapse& collapse) noexcept;

    // CollapseEdge가 받아들일지만 본다.
    MeshEditStatus CanCollapseEdge(uint32 keep, uint32 remove,
                                   const MeshCollapseOptions& options) const noexcept;

    // 경계 모서리 discard를 keep에 붙인다. 두 모서리가 정점 하나를 나눠 써도 된다. 합친 정점의 다른
    // 경계 모서리도 같은 두 정점을 잇게 되면 함께 붙는다. 하나라도 붙일 수 없으면(두 삼각형이
    // 포개지거나 도는 방향이 어긋난다) 전체를 거부한다. 거부: NotAnEdge,
    // NotABoundaryEdge, InvalidValue, OrientationMismatch, InvalidNeighborhood.
    MeshEditStatus MergeEdges(uint32 keep, uint32 discard, double t,
                              const MeshEdgeMergeOptions& options, MeshEdgeMerge& merge) noexcept;

    // remove를 keep에 합친다. 모서리로 이어졌으면 접고(접기 옵션을 모두 켠다), 함께 아는 정점이
    // 있으면 그리로 가는 경계 모서리를 모두 붙이고, 없으면 한 정점에서만 만나게 한다. 거부:
    // NotAVertex, InvalidValue(두 정점이 같다), CreatesBowtie와 CollapseEdge·MergeEdges의 것.
    MeshEditStatus MergeVertices(uint32 keep, uint32 remove, double t,
                                 const MeshVertexMergeOptions& options,
                                 MeshVertexMerge& merge) noexcept;

    // vertex를 쓰는 삼각형 가운데 준 것만 새 정점으로 옮긴다. 옮긴 쪽과 남은 쪽 사이의 모서리는
    // 둘로 갈라진다. 모두 옮기면 vertex는 삼각형 없이 남는다. 같은 삼각형을 두 번 주어도 된다.
    // triangles가 이 메시의 저장소를 가리킬 일은 없다. 거부: NotAVertex, NotATriangle,
    // InvalidValue(비어 있거나 vertex를 쓰지 않는 삼각형이 있다).
    MeshEditStatus SplitVertex(uint32 vertex, Span<const uint32> triangles,
                               MeshVertexSplit& split) noexcept;

    // ---- 통째로 옮기기(DynamicMeshCopy.cpp) ----

    // other를 번호까지 그대로 베낀다. 빈 번호를 다시 쓰는 차례는 원본과 다를 수 있다.
    // 저장소와 속성 층을 새로 만들므로 앞서 Reserve로 잡은 자리와 층의 포인터는 남지 않는다. 오류:
    // allocator 오류(메시는 그대로다).
    Result<void> CopyFrom(const DynamicMesh& other) noexcept;

    // other를 뒤에 붙인다. 정점을 합치지 않는다. 한쪽에만 있는 속성 층은 켜고, 없던 쪽의 요소는
    // 값이 없거나 0이다. other가 이 메시여도 된다. 성공할 때만 offsets를 채운다. 오류: 번호가
    // 넘치면 CapacityExceeded, 그 밖은 allocator 오류다.
    Result<void> Append(const DynamicMesh& other, MeshAppendOffsets& offsets) noexcept;

    // 빈 번호를 없앤다. 요소의 차례는 그대로다. 코너 값 층의 원소 번호는 바뀌지 않는다. map을 주면
    // 옛 번호에서 새 번호로 가는 표를 채운다 (빈 번호가 없었으면 같은 번호로 가는 표다). 오류: 표를
    // 만들 메모리가 모자라면 allocator 오류다(메시는 그대로이고 map의 내용은 정해지지 않는다).
    Result<void> Compact(MeshCompactMap* map = nullptr) noexcept;

    // ---- 조회(DynamicMeshQueries.cpp) ----

    const Vec3d& Position(uint32 vertex) const noexcept {
        return vertices_[vertex].position;
    }

    MeshIndexTriple TriangleVertices(uint32 triangle) const noexcept {
        return triangles_[triangle].vertices;
    }

    // i번 모서리는 정점 i와 i + 1을 잇는다.
    MeshIndexTriple TriangleEdges(uint32 triangle) const noexcept {
        return triangles_[triangle].edges;
    }

    // 작은 번호가 먼저다.
    MeshIndexPair EdgeVertices(uint32 edge) const noexcept {
        return edges_[edge].vertices;
    }

    // 경계 모서리면 둘째가 InvalidMeshId다.
    MeshIndexPair EdgeTriangles(uint32 edge) const noexcept {
        return edges_[edge].triangles;
    }

    EdgeRing VertexEdges(uint32 vertex) const noexcept {
        return EdgeRing(*this, vertex);
    }

    TriangleRing VertexTriangles(uint32 vertex) const noexcept {
        return TriangleRing(*this, vertex);
    }

    NeighborRing VertexNeighbors(uint32 vertex) const noexcept {
        return NeighborRing(*this, vertex);
    }

    uint32 VertexEdgeCount(uint32 vertex) const noexcept {
        return vertices_[vertex].edgeCount;
    }

    uint32 VertexTriangleCount(uint32 vertex) const noexcept {
        return vertices_[vertex].triangleCount;
    }

    // 두 정점을 잇는 모서리다. 없거나 정점이 아니면 InvalidMeshId다.
    uint32 FindEdge(uint32 vertexA, uint32 vertexB) const noexcept;

    // 세 정점을 쓰는 삼각형이다. 차례는 보지 않는다. 없으면 InvalidMeshId다. 앞뒤 두 장이면 그
    // 가운데 하나다.
    uint32 FindTriangle(uint32 vertexA, uint32 vertexB, uint32 vertexC) const noexcept;

    // 모서리의 다른 쪽 정점이다. vertex가 이 모서리에 없으면 InvalidMeshId다.
    uint32 OtherVertex(uint32 edge, uint32 vertex) const noexcept {
        const MeshIndexPair& ends = edges_[edge].vertices;
        return ends[0] == vertex ? ends[1] : ends[1] == vertex ? ends[0] : InvalidMeshId;
    }

    // 모서리의 다른 쪽 삼각형이다. 경계이거나 triangle이 이 모서리에 없으면 InvalidMeshId다.
    uint32 OtherTriangle(uint32 edge, uint32 triangle) const noexcept {
        const MeshIndexPair& sides = edges_[edge].triangles;
        return sides[0] == triangle ? sides[1] : sides[1] == triangle ? sides[0] : InvalidMeshId;
    }

    // triangle의 side(0–2)번 모서리 너머 삼각형이다. 경계면 InvalidMeshId다.
    uint32 NeighborTriangle(uint32 triangle, uint32 side) const noexcept {
        return OtherTriangle(triangles_[triangle].edges[side], triangle);
    }

    // triangle에서 edge에 들지 않은 정점이다. edge가 triangle의 모서리가 아니면 InvalidMeshId다.
    uint32 OpposingVertex(uint32 edge, uint32 triangle) const noexcept;

    bool IsBoundaryEdge(uint32 edge) const noexcept {
        return edges_[edge].triangles[1] == InvalidMeshId;
    }

    // 경계 모서리에 닿는지다. 삼각형이 없는 정점은 아니다.
    bool IsBoundaryVertex(uint32 vertex) const noexcept;

    // 모서리 하나라도 경계인지다.
    bool IsBoundaryTriangle(uint32 triangle) const noexcept;

    // 이어지지 않은 부채꼴 둘 이상이 이 정점을 나눠 쓰는지다.
    bool IsBowtieVertex(uint32 vertex) const noexcept;

    // 삼각형이 있고 경계 모서리가 하나도 없는지다. 모든 모서리를 본다.
    bool IsClosed() const noexcept;

    // 정점 둘레의 삼각형을 이어진 묶음마다 둘레 차례로 준다. 두 배열을 비우고 채운다. 어느 쪽으로
    // 도는지는 정하지 않는다. 오류: allocator 오류(두 배열의 내용은 정해지지 않는다).
    Result<void> VertexFans(uint32 vertex, Array<uint32>& triangles,
                            Array<MeshFan>& fans) const noexcept;

    // 세 정점의 위치를 TriangleVertices의 차례로 준다.
    void TrianglePositions(uint32 triangle, Vec3d (&positions)[3]) const noexcept;

    // 앞면 단위 법선이다. 넓이가 없으면(높이가 가장 긴 변의 1e-6배보다 낮으면) 0 벡터다.
    Vec3d TriangleNormal(uint32 triangle) const noexcept;
    double TriangleArea(uint32 triangle) const noexcept;
    Vec3d TriangleCentroid(uint32 triangle) const noexcept;

    // 모든 정점의 상자다(삼각형이 없는 정점도 넣는다). 정점이 없으면 Box::Empty()다. 부를 때마다
    // 센다.
    Box<double> Bounds() const noexcept;

private:
    friend class MeshChange;
    friend struct detail::DynamicMeshAccess;

    // vertex의 고리에서 edge 다음 모서리다.
    uint32 NextEdge(uint32 edge, uint32 vertex) const noexcept {
        const Edge& item = edges_[edge];
        return item.next[item.vertices[0] == vertex ? 0 : 1];
    }

    // 정점·모서리·삼각형을 이만큼 더할 자리를 속성 층까지 잡는다. 성공하면 그만큼 더하는 동안
    // 할당이 없다. 코너 값의 원소는 attributes_.ReserveElements로 따로 잡는다.
    MeshEditStatus ReserveMore(uint32 vertexCount, uint32 edgeCount, uint32 triangleCount) noexcept;
    // 속성 층이 정점과 삼각형의 용량을 따라가게 한다.
    MeshEditStatus ReserveAttributes() noexcept;

    // 번호가 이 값 미만인 자리를 모두 잡는다.
    MeshEditStatus ReserveLimits(usize vertexLimit, usize edgeLimit, usize triangleLimit) noexcept;

    // 삼각형을 붙일 수 있는지 본다. replaced는 곧 떼어 낼 삼각형이다(없으면 InvalidMeshId).
    // newEdges는 새로 만들 모서리의 수다.
    MeshEditStatus CheckTriangle(const MeshIndexTriple& vertices, uint32 replaced,
                                 uint32& newEdges) const noexcept;

    // 아래는 실패하지 않는다. 자리와 조건은 부르는 쪽이 이미 보았다.
    uint32 CreateEdge(uint32 vertexA, uint32 vertexB) noexcept;
    void DestroyEdge(uint32 edge) noexcept;
    void LinkEdge(uint32 edge, uint32 side) noexcept;
    void UnlinkEdge(uint32 edge, uint32 side) noexcept;
    void AttachTriangle(uint32 triangle, const MeshIndexTriple& vertices) noexcept;
    // 두 정점이 모두 kept에 든 모서리는 떼지 않는다. 곧 AttachTriangle이 같은 모서리를 다시 쓴다.
    void DetachTriangle(uint32 triangle, const MeshIndexTriple& kept = {}) noexcept;
    void RemoveIfIsolated(uint32 vertex) noexcept;
    // 모서리의 한 끝을 옮긴다. 두 정점의 고리를 고친다.
    void ReplaceEdgeVertex(uint32 edge, uint32 from, uint32 to) noexcept;
    void ReplaceEdgeTriangle(uint32 edge, uint32 from, uint32 to) noexcept;
    void AddEdgeTriangle(uint32 edge, uint32 triangle) noexcept;
    // 같은 두 정점을 잇는 두 경계 모서리를 하나로 만든다.
    void WeldEdges(uint32 keep, uint32 remove) noexcept;
    // from의 모서리와 삼각형을 모두 to로 옮기고 from을 지운다. to에 이미 같은 이웃이 있으면 두
    // 모서리를 붙인다(둘 다 경계인지는 부르는 쪽이 보았다).
    void MoveVertexInto(uint32 from, uint32 to) noexcept;

    void MarkShapeChanged() noexcept {
        ++shapeVersion_;
    }

    void MarkTopologyChanged() noexcept {
        ++shapeVersion_;
        ++topologyVersion_;
    }

    SparseArray<Vertex> vertices_;
    SparseArray<Edge> edges_;
    SparseArray<Triangle> triangles_;
    uint64 shapeVersion_ = 0;
    uint64 topologyVersion_ = 0;
    MeshAttributes attributes_;
    // 메시를 대입해도 AttributeVersion이 되돌아가지 않게 더하는 값이다. 넘칠 때는 한 바퀴 돈다.
    uint64 attributeVersionBase_ = 0;
};

} // namespace rocks
