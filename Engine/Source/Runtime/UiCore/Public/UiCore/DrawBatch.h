#pragma once

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

class CacheRoot;

// UI 사각형의 GPU 입력이다. 색상은 선형이며 alpha를 미리 곱하지 않는다. 안티에일리어싱 선
// 정점의 uv는 (u — 가로 −1..1, v — 캡 방향 −1..1)이다(Docs/Design/UiToolkit 30.2절).
// UI 정점이다. material은 머티리얼 pass가 읽는 (로컬 uv xy, 요소 픽셀 크기 zw)다(UE
// FSlateVertex MaterialTexCoords·PixelSize — Docs/Design/UiToolkit 41.4절 b2). 사각형은 모두
// 싣고, 선·삼각형 기록은 0이다(머티리얼 brush가 아니다). 다른 pass는 0–2번 attribute만 읽는다.
struct DrawVertex {
    Vec2 position;
    Vec2 uv;
    LinearColor color;
    Vec4 material{};
};

struct DrawVertexRange {
    uint32 first;
    uint32 count;
};

// 같은 clip 상태로 연속 기록된 인덱스 범위다.
struct DrawCommand {
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
    bool hasClip = false;
    Box2<float> clip;
    SlotHandle resource{};
    // 머티리얼 명령이다(41.4절 b2 — 같은 머티리얼끼리만 묶는다. 파라미터는 머티리얼 id의 갱신이라
    // 키에 없다).
    SlotHandle material{};
    PaintOperation operation = PaintOperation::Draw;
    Vec4 cornerRadius{};
    // 둥근 상자 명령이다(UW3a — 크기·반경·두께·외곽선 색이 같은 상자만 한 명령에 묶는다).
    bool roundedBox = false;
    Vec2 roundedSize{};
    float outlineWidth = 0.0f;
    LinearColor outlineColor{0, 0, 0, 0};
    // 안티에일리어싱 선 명령이다(30.2절 — 선 픽셀 셰이더, 안쪽 필터 경계가 같은 선만 묶는다).
    bool line = false;
    float insideFilterU = 0.0f;
    // 배경 흐림 명령(BlurBackdrop·BlurToBuffer)의 세기와 커널(없으면 -1)이다(Docs/Design/UiToolkit
    // 18.9절 3). 흐림 명령은 묶이지 않아 명령당 사각형 하나다.
    float blurStrength = 0.0f;
    int32 blurKernel = -1;
    // 유리 명령(operation Glass)이 가리키는 DrawBatch::Glass() 칸이다(Docs/Design/UiToolkit 43.5절
    // 2). 유리 명령도 묶이지 않는다.
    uint32 glassIndex = 0;
};

// CPU 그리기 목록을 정점과 인덱스로 변환한다. Graphics 자원이나 GPU 수명은 소유하지 않는다.
class ROCKS_UICORE_API DrawBatch {
public:
    explicit DrawBatch(Allocator& allocator) noexcept;

    // layer 오름차순으로 기록하고 같은 layer는 원래 순서를 유지한다. 실패하면 이전 결과를 보존한다.
    Result<void> Build(const PaintList& list) noexcept;
    // 같은 캐시의 바로 다음 판이면 변경 범위에 대응하는 정점만 교체한다.
    Result<void> Update(const CacheRoot& cache) noexcept;

    Span<const DrawVertex> Vertices() const noexcept;

    Span<const uint32> Indices() const noexcept;

    Span<const DrawCommand> Commands() const noexcept;
    // 유리 명령의 값이다(기록 목록 유리 풀에서 그린 순서로 복사 — DrawCommand::glassIndex).
    Span<const GlassPaint> Glass() const noexcept;
    uint64 Revision() const noexcept;
    uint64 TopologyRevision() const noexcept;
    Span<const DrawVertexRange> ChangedVertices() const noexcept;

private:
    struct PaintOrder {
        usize index;
        int32 layer;
    };

    Array<DrawVertex> vertices_;
    Array<uint32> indices_;
    Array<DrawCommand> commands_;
    Array<DrawVertex> scratchVertices_;
    Array<uint32> scratchIndices_;
    Array<DrawCommand> scratchCommands_;
    Array<GlassPaint> glass_, scratchGlass_;
    Array<PaintOrder> scratchOrder_;
    Array<uint32> firstVertex_, scratchFirstVertex_;
    const CacheRoot* cache_ = nullptr;
    uint64 revision_ = 0;
    uint64 batchRevision_ = 0, topologyRevision_ = 0;
    Array<DrawVertexRange> changedVertices_, scratchRanges_;
};

} // namespace rocks::ui
