#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteEncode.h>
#include <RenderData/RenderMeshPolyte.h>
#include <Renderer/PolytePageStreaming.h>
#include <TestSupport/Test.h>

#include "../../../Developer/PolyteBuild/Tests/PolyteAssemblyTestData.h"
#include "../../../Developer/PolyteBuild/Tests/PolyteTestMeshes.h"

// Polyte 스트리밍 시험이 쓰는 메시, 소스, GPU 표의 사본이다(Docs/Design/Polyte 7.2절).
namespace rocks::polyte_streaming_test {

// 시험 메시의 page가 모두 들어가는 자리 수다.
inline constexpr uint32 PlentyOfSlots = 4096;

// 인코딩한 메시 하나와 그 렌더 기술이다.
struct StreamedMesh {
    explicit StreamedMesh(Allocator& allocator) noexcept
        : encoded(allocator), tables(allocator), pageBytes(allocator), rootPages(allocator) {
    }

    // sectionCount는 만든 메시의 섹션 수다. skin이 있으면 본이 움직이는 메시다.
    void Build(const polyte_test::TestMesh& mesh, uint32 sectionCount, uint32 rootPageCount = 1,
               const polyte_test::TestSkin* skin = nullptr);

    // 부품을 여러 번 놓은 조립 메시다.
    void Build(const polyte_test::TestTree& tree, uint32 sectionCount, uint32 rootPageCount = 1);

    void Build(const PolyteDag& dag, uint32 sectionCount, uint32 rootPageCount);

    render::RenderMeshPolyteDesc Desc(render::RenderStreamSource* source) const noexcept;

    Span<const uint8> PageBytes(uint32 page) const noexcept {
        const Span<const uint32> words = encoded.PageWords(encoded.pages[page]);
        return Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()),
                                 words.Size() * sizeof(uint32));
    }

    uint32 PageCount() const noexcept {
        return static_cast<uint32>(encoded.pages.Size());
    }

    PolyteEncodedMesh encoded;
    Array<uint32> tables;
    Array<uint32> pageBytes;
    Array<uint8> rootPages;
    uint32 sections = 1;
    // 대체 메시의 오차(cm)다.
    float fallbackError = 0.0f;
    // 가장 자세한 cluster의 삼각형 수다(원본에서 퇴화한 삼각형을 뺀 수). 부품은 한 번만 센다.
    uint32 finestTriangles = 0;
};

// 읽기를 쌓아 두고 시험이 complete를 내는 소스다(part = page 번호).
class PageSource final : public render::RenderStreamSource {
public:
    PageSource(Allocator& allocator, const StreamedMesh& mesh) noexcept
        : pending(allocator), mesh_(&mesh) {
    }

    Result<void> Read(render::RenderStreamRead& read,
                      render::RenderStreamPriority priority) noexcept override;

    void Cancel(render::RenderStreamRead&) noexcept override {
        ++cancels;
    }

    void OnRendererReleased() noexcept override {
        ++releases;
    }

    // 쌓인 읽기 하나를 끝낸다. corrupt면 page의 머리를 망가뜨린다.
    void Complete(usize index, ErrorCode error = ErrorCode::None, bool corrupt = false) noexcept;

    void CompleteAll() noexcept {
        while (!pending.IsEmpty()) {
            Complete(0);
        }
    }

    Array<render::RenderStreamRead*> pending;
    ErrorCode failStart = ErrorCode::None;
    uint32 reads = 0;
    uint32 cancels = 0;
    uint32 releases = 0;

private:
    const StreamedMesh* mesh_;
};

// 렌더러가 올리는 대로 따라가는 GPU 자원의 사본이다. 바뀐 구간만 옮기므로 구간이 빠지면 틀린다.
struct GpuMirror {
    explicit GpuMirror(Allocator& allocator) noexcept
        : pages(allocator), hierarchy(allocator), leaves(allocator), rows(allocator),
          attachments(allocator) {
    }

    // 갱신 결과를 옮기고 MarkUploaded를 부른다. all이면 표를 통째로 옮긴다(새 버퍼).
    void Upload(render::PolytePageStreaming& streaming, bool all = false);

    Array<uint32> pages;
    Array<uint32> hierarchy;
    Array<uint32> leaves;
    Array<shader::ShaderUint4> rows;
    Array<shader::ShaderFloat4> attachments;
};

// 자리마다 mesh의 어느 page가 올라와 있는지 내용으로 찾는다.
class MirrorPages {
public:
    MirrorPages(const GpuMirror& gpu, const StreamedMesh& mesh);

    // unit에서 시작하는 page의 번호다. mesh의 것이 아니면 시험이 실패한다.
    uint32 PageOf(uint32 unit);

private:
    const GpuMirror& gpu_;
    const StreamedMesh& mesh_;
    // 자리마다 page 번호 + 1이다. 아직 찾지 않았으면 0이다.
    Array<uint32> known_;
};

// 자리 place에 있는 cluster의 삼각형을 corners에 더한다(삼각형마다 셋).
void AppendClusterCorners(const GpuMirror& gpu, uint32 place, uint32 sectionCount,
                          Array<Vec3>& corners);

// GPU 표만 보고 고른 절단면이다.
struct MirrorCut {
    explicit MirrorCut(Allocator& allocator) noexcept : corners(allocator), drawn(allocator) {
    }

    // 고른 cluster 하나다. attachment는 표의 번호이고, 붙임에 속하지 않으면 PolyteNoAttachment다.
    struct Drawn {
        uint32 unit = 0;
        uint32 cluster = 0;
        uint32 attachment = PolyteNoAttachment;
        // 메시에 더 자세한 것이 없거나, 지금은 없거나, 포기한 page에 있어 앞으로도 없다.
        bool finest = false;
        bool leaf = false;
        bool abandoned = false;
    };

    // 삼각형마다 셋이다. 붙임의 것은 부품 공간 그대로다.
    Array<Vec3> corners;
    Array<Drawn> drawn;
    uint32 clusters = 0;
    float worstError = 0.0f;
};

// 오차가 allowedError cm 이하인 가장 거친 cluster들을 고른다. 셰이더의 culling(5.2절)과 같은
// 규칙이다.
void SelectMirrorCut(const GpuMirror& gpu, uint32 row, float allowedError, uint32 sectionCount,
                     MirrorCut& out);

// 조립 메시의 것이다. 붙임 표는 mesh의 것을 읽는다.
void SelectMirrorCut(const GpuMirror& gpu, uint32 row, float allowedError, const StreamedMesh& mesh,
                     MirrorCut& out);

// 이음매 없이 닫힌 구를 만든다.
void BuildSphere(StreamedMesh& out, uint32 rings, uint32 rootPageCount = 1);

// 어떤 오차로 골라도 닫혀 있는지 보고, 가장 고운 절단면의 삼각형 수를 준다.
uint32 CheckClosed(const GpuMirror& gpu, uint32 row, const StreamedMesh& mesh);

// 어떤 오차로 골라도 조립 메시를 빈틈없이 한 번씩 덮는지 보고, 가장 고운 절단면의 삼각형 수를 준다.
uint32 CheckCovered(const GpuMirror& gpu, uint32 row, const StreamedMesh& mesh);

// 이웃이 없는 모서리 수다. 위치가 bit까지 같아야 같은 점이다.
uint32 CountOpenEdges(const Array<Vec3>& corners);

} // namespace rocks::polyte_streaming_test
