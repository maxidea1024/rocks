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
// 싣고, 삼각형은 (점의 uv, 모든 점을 감싼 상자의 픽셀 크기)이며 선은 0이다. 다른 pass는 0–2번
// attribute만 읽는다.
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
    // scissor 사각형이다. clipZoneCount가 0이 아니면 zone 목록의 경계 상자다(렌더러가 바깥쪽으로
    // 반올림해 scissor로 쓴다).
    Box2<float> clip;
    // stencil clip zone 목록이다(Docs/Design/UiToolkit 45.7절 SH-F4 2항 — DrawBatch::ClipZones()의
    // [clipZoneFirst, clipZoneFirst + clipZoneCount)). 0개면 scissor만 쓴다. zone 목록 내용이 같은
    // 명령끼리만 묶는다.
    uint32 clipZoneFirst = 0;
    uint32 clipZoneCount = 0;
    SlotHandle resource{};
    // 머티리얼 명령이다(41.4절 b2 — 같은 머티리얼끼리만 묶는다. 파라미터는 머티리얼 id의 갱신이라
    // 키에 없다).
    SlotHandle material{};
    // 머티리얼 결과를 부호화하지 않는다(PaintBox::noEncode — 값이 같은 명령끼리만 묶는다).
    bool noEncode = false;
    // 섞는 방법이다(PaintBox::blend — 값이 같은 명령끼리만 묶는다).
    PaintBlend blend = PaintBlend::Translucent;
    PaintOperation operation = PaintOperation::Draw;
    Vec4 cornerRadius{};
    // 둥근 상자 명령이다(UW3a — 크기·반경·두께·외곽선 색이 같은 상자만 한 명령에 묶는다).
    bool roundedBox = false;
    Vec2 roundedSize{};
    float outlineWidth = 0.0f;
    LinearColor outlineColor{0, 0, 0, 0};
    // 상자 그림자 명령이다(Docs/Design/UiToolkit 45.3절 4항 — shadowSigma > 0, PaintBox와 같은
    // 뜻). 값이 같은 그림자만 묶는다.
    float shadowSigma = 0.0f;
    Vec2 shadowOffset{};
    float shadowSpread = 0.0f;
    Vec4 shadowSourceRadius{};
    // 안티에일리어싱 선 명령이다(30.2절 — 선 픽셀 셰이더, 안쪽 필터 경계가 같은 선만 묶는다).
    bool line = false;
    float insideFilterU = 0.0f;
    // 배경 흐림 명령(BlurBackdrop·BlurToBuffer)의 세기와 커널(없으면 -1)이다(Docs/Design/UiToolkit
    // 18.9절 3). 흐림 명령은 묶이지 않아 명령당 사각형 하나다.
    float blurStrength = 0.0f;
    int32 blurKernel = -1;
    // 유리 명령(operation Glass)이 가리키는 DrawBatch::Glass() 칸이다(Docs/Design/UiToolkit 43.5절
    // 2·43.7절 3). 유리 명령은 그리기 명령과 묶이지 않고, 같은 그룹 유리만 첫 멤버 명령으로 합친다.
    uint32 glassIndex = 0;
    // 거리장 글자 명령이다(Docs/Design/UiToolkit 49.2절 UO1a — UE ElementBatcher 3504행처럼 셰이더
    // 값이 같은 명령끼리만 묶고 emSize는 첫 상자 값이다). mode가 None이 아니면 렌더러가 거리장
    // 픽셀 셰이더와 상수를 쓴다.
    PaintDistanceField distanceField{};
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
    // 유리 명령의 값이다(그린 순서 — DrawCommand::glassIndex). 혼자인 유리는 모양 하나이고, 같은
    // 그룹 키·clip·스타일·공간의 기록은 첫 멤버 자리의 명령 하나로 합친다(43.7절 3).
    Span<const GlassDraw> Glass() const noexcept;
    // 명령의 stencil clip zone 값이다(DrawCommand::clipZoneFirst·clipZoneCount — 같은 목록이
    // 이어지는 명령은 한 범위를 함께 가리킨다).
    Span<const ClipZone> ClipZones() const noexcept;
    // 한 명령에 MaxGlassGroupShapes를 넘어 그룹을 나눈 횟수 누계다(처음 한 번 Warning을 남긴다).
    uint64 GlassGroupOverflows() const noexcept;
    // 같은 그룹 멤버의 거리장 페이지가 달라 명령을 나눈 횟수 누계다(43.8절 5 — 처음 한 번
    // Warning을 남긴다).
    uint64 GlassFieldPageSplits() const noexcept;
    uint64 Revision() const noexcept;
    uint64 TopologyRevision() const noexcept;
    Span<const DrawVertexRange> ChangedVertices() const noexcept;

private:
    struct PaintOrder {
        usize index;
        int32 layer;
    };

    // 유리 명령 하나로 합칠 기록들이다(43.7절 3). leader는 첫 멤버의 그리기 순서 위치다.
    struct GlassChunk {
        usize leader = 0;
        const GlassPaint* first = nullptr;
        bool hasClip = false;
        Box2<float> clip{};
        // 첫 멤버 기록의 zone 범위(목록 zone 풀)다.
        uint32 clipZoneFirst = 0;
        uint32 clipZoneCount = 0;
        GlassDraw draw{};
        Box2<float> bounds{};
    };

    // 정렬한 순서에서 유리 기록을 명령 단위로 모은다(scratchGlassChunks_·scratchGlassChunkOf_).
    Result<void> GroupGlass(const PaintList& list) noexcept;
    // 목록 zone 풀의 [sourceFirst, sourceFirst + count)를 scratchClipZones_에 옮긴 범위의 시작을
    // first에 준다. 마지막으로 옮긴 목록과 내용이 같으면 그 범위를 다시 쓴다.
    Result<void> PlaceClipZones(const PaintList& list, uint32 sourceFirst, uint32 count,
                                uint32& first) noexcept;

    Array<DrawVertex> vertices_;
    Array<uint32> indices_;
    Array<DrawCommand> commands_;
    Array<DrawVertex> scratchVertices_;
    Array<uint32> scratchIndices_;
    Array<DrawCommand> scratchCommands_;
    Array<GlassDraw> glass_, scratchGlass_;
    Array<ClipZone> clipZones_, scratchClipZones_;
    // scratchClipZones_에 마지막으로 옮긴 목록의 범위다(PlaceClipZones).
    uint32 lastZoneFirst_ = 0;
    uint32 lastZoneCount_ = 0;
    Array<GlassChunk> scratchGlassChunks_;
    Array<uint32> scratchGlassChunkOf_;
    uint64 glassGroupOverflows_ = 0;
    bool glassOverflowWarned_ = false;
    uint64 glassFieldPageSplits_ = 0;
    bool glassFieldPageWarned_ = false;
    Array<PaintOrder> scratchOrder_;
    Array<uint32> firstVertex_, scratchFirstVertex_;
    const CacheRoot* cache_ = nullptr;
    uint64 revision_ = 0;
    uint64 batchRevision_ = 0, topologyRevision_ = 0;
    Array<DrawVertexRange> changedVertices_, scratchRanges_;
};

} // namespace rocks::ui
