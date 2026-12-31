#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <RenderData/EditorPickInstanceSlot.h>
#include <RenderData/RenderIds.h>

// 편집 picking 요청과 결과다(Docs/Design/Renderer 49.4절 SP-RN2a — UE hit proxy). 호스트(에디터
// viewport)가 프레임 packet에 요청을 싣고, 렌더러가 hit proxy pass와 모음 CS로 결과 텍스처를 만들어
// readback한다(RenderLane::RequestReadback tag EditorPickReadbackTag). 게임 lane은 ReadbackReady
// 통지(value == EditorPickReadbackTag)의 blob을 DecodeEditorPickResult로 푼다.
//
// 사용 예(게임 lane — 클릭):
//   EditorPickRequest pick;
//   pick.view = viewId;
//   pick.request = ++nextPick;
//   pick.point = IntVec2(mouseX, mouseY);           // view 출력 사각형 기준
//   packet.editorPicks = Span<const EditorPickRequest>(&pick, 1);
//   ...
//   for (const RenderNotice& notice : notices) {
//       if (notice.kind == RenderNoticeKind::ReadbackReady &&
//           notice.value == EditorPickReadbackTag) {
//           auto blob = lane.TakeReadback(notice.frame);
//           EditorPickResult result(allocator);
//           if (blob && DecodeEditorPickResult(blob.Value().View(), result)) { ... }
//       }
//   }
namespace rocks::render {

enum class EditorPickKind : uint8 {
    // 점 하나 — 결과는 점 ± EditorPickRadius 영역의 지도(행 순서)와 그 점의 장면 깊이다.
    Point = 0,
    // 픽셀 사각형 — 결과는 사각형 안에 그려진 인스턴스의 집합(순서 없음)이다. 인스턴스 묶음은
    // 보인 자리마다 하나다.
    Rect = 1
};

enum class EditorPickStatus : uint8 {
    Ok = 0,
    // 렌더러가 판정하지 못했다(view가 packet에 없음·에디터 view 아님·그 view를 그리지 않음·점이
    // 출력 사각형 밖·자른 사각형이 빔). 결과는 그래도 온다(호스트가 영영 기다리지 않는다).
    Rejected = 1
};

// 클릭 영역 반지름(픽셀 — UE HitProxySize 기본 5, 11×11)이다.
inline constexpr int32 EditorPickRadius = 5;
// picking 결과 readback의 tag("PICK")다.
inline constexpr uint64 EditorPickReadbackTag = 0x4B434950u;
// 편집 요소 hit proxy id(RenderSimpleElements의 hitProxy — 49.8절 SP-RN2c)의 상한이다. 0은 없음이고
// 1부터 이 값까지가 packet 안에서 호스트가 정한 id다.
inline constexpr uint32 EditorPickMaxElementProxies = 1u << 20;
// EditorPickResult::sections에서 섹션이 없는 칸(빈 칸·편집 요소)의 값이다.
inline constexpr uint32 EditorPickNoSection = 0xFFFF'FFFFu;
// EditorPickResult::lods에서 LOD가 없는 칸의 값이다.
inline constexpr uint8 EditorPickNoLod = 0xFF;

struct EditorPickRequest {
    // 같은 packet의 에디터 view(ViewDesc::editorView)다.
    ViewId view;
    // 호스트 번호다(결과에 그대로 돌아온다 — 짝짓기).
    uint64 request = 0;
    EditorPickKind kind = EditorPickKind::Point;
    // Point: view 출력 사각형 기준 픽셀(왼쪽 위 0, outputSize가 0이면 render 사각형)이다.
    IntVec2 point;
    // Rect: 출력 사각형 기준, 끝 픽셀 포함이다(min > max인 축은 렌더러가 바꿔 쓴다). 렌더러가 출력
    // 사각형 안으로 자른다(크기 제한 없음).
    IntVec2 rectMin;
    IntVec2 rectMax;
};

// 자른 판정 영역이다(출력 사각형 기준 — 렌더러와 시험이 쓴다).
struct EditorPickRegion {
    IntVec2 origin;
    IntVec2 size;
};

// 요청을 출력 크기 안으로 자른다(Point: 점 ± EditorPickRadius, Rect: 뒤집힌 축을 바꾼 사각형).
// 점이 출력 사각형 밖이거나 자른 사각형이 비면 거짓이다(거부). outputSize가 0 이하 축이면 거짓이다.
ROCKS_RENDERDATA_API bool ClipEditorPickRequest(const EditorPickRequest& request,
                                                IntVec2 outputSize, EditorPickRegion& out) noexcept;

// 결과 텍스처 높이(texel 행)다 — 용량(항목 수 상한)을 담는 최소 행 수, 최소 1이다.
ROCKS_RENDERDATA_API uint32 EditorPickResultHeight(uint32 capacity) noexcept;

struct EditorPickResult {
    explicit EditorPickResult(Allocator& allocator) noexcept
        : instances(allocator), instanceSlots(allocator), elements(allocator), terrains(allocator),
          sections(allocator), lods(allocator) {
    }

    uint64 request = 0;
    ViewId view;
    EditorPickKind kind = EditorPickKind::Point;
    EditorPickStatus status = EditorPickStatus::Ok;
    // 판정한 packet의 lane 프레임 번호다(FrameTicket::FrameNumber — 렌더러 ApplyFrame의
    // frameNumber, 거부 결과도 같다). 요소 id는 그 packet 기준이다.
    uint64 frame = 0;
    // 자른 영역의 왼쪽 위와 크기다(출력 사각형 기준).
    IntVec2 origin;
    IntVec2 size;
    // Point: 폭 × 높이 지도(행 순서, 빈 칸은 null id), Rect: (인스턴스, 자리)의 중복 없는 집합이다.
    // 인스턴스 묶음은 보인 자리마다 같은 id가 이어서 온다. 판정 프레임의 인스턴스라 그 뒤
    // 지워졌으면 호스트의 id 테이블과 generation이 맞지 않는다(호스트가 버린다). 점의 요소 칸은
    // null id다.
    Array<RenderInstanceId> instances;
    // instances와 칸이 같고 맞은 묶음의 자리를 담는다(55.5절 RSI3a). 묶음이 아닌 인스턴스와 빈 칸은
    // null이다. 쓸 때 비어 있으면 모두 null이다.
    Array<EditorPickInstanceSlot> instanceSlots;
    // 편집 요소 hit proxy id(1–EditorPickMaxElementProxies — 49.8절)다. Point: instances와 같은 칸
    // 수의 지도(0 = 다른 종류이거나 빈 칸, 비면 요소 없음), Rect: 중복 없는 집합이다.
    Array<uint32> elements;
    // 지형 component id다(45.2.13절 TNR1e). Point: instances와 같은 칸 수의 지도(null = 다른
    // 종류이거나 빈 칸, 비면 지형 없음), Rect: 중복 없는 집합이다. 지워진 component를 버리는 규칙은
    // instances와 같다.
    Array<RenderTerrainId> terrains;
    // 그 칸 인스턴스의 렌더 메시 섹션 번호다(49.10절 SP-RN2d — UE HActor::SectionIndex). Point:
    // instances와 같은 칸 수의 지도(섹션이 없으면 EditorPickNoSection, 비면 섹션 자료 없음), Rect:
    // 늘 비었다. 어느 LOD의 섹션인지는 lods가 말한다. lods에 값이 없는 인스턴스는 컴포넌트가 고른
    // LOD 하나로 그린 것이다. 결과가 오는 사이 그 LOD가 바뀌어도 인스턴스 id는 그대로일 수 있어,
    // 렌더 장면이 frame으로 가린다(RenderSceneSubsystem::FindPickedInstanceLod).
    //
    // 사용 예(클릭한 자리의 섹션 — 가운데 칸):
    //   const usize center = static_cast<usize>(clickY - result.origin.y) * result.size.x +
    //                        static_cast<usize>(clickX - result.origin.x);
    //   if (center < result.sections.Size() &&
    //       result.sections[center] != EditorPickNoSection) { ... }
    Array<uint32> sections;
    // 그 칸을 그린 LOD 번호다. 카메라가 인스턴스마다 LOD를 고르는 묶음(55.6절)만 있다. Point:
    // instances와 같은 칸 수의 지도(없으면 EditorPickNoLod, 비면 LOD 자료 없음), Rect: 늘 비었다.
    Array<uint8> lods;
    // Point: 점 픽셀에 hit proxy 값이 있었는가(인스턴스·요소 — 해석하지 못한 값도 참이다)와 그
    // 픽셀의 hit proxy 깊이(view 거리 cm — UE SceneDepth, 요소면 요소 깊이)다.
    bool depthValid = false;
    float sceneDepth = 0.0f;
};

// 결과를 readback blob 배치(결과 텍스처 RGBA8 전체 — 높이 EditorPickResultHeight(항목 수))로
// 쓴다. DecodeEditorPickResult의 역이다(시험·도구가 렌더러 없이 결과 blob을 만든다). out은 비우고
// 다시 채운다. Point는 칸마다 값이 있는 종류(요소·지형·인스턴스)의 항목이고, Rect는 instances 뒤에
// elements, terrains를 잇는다. 다음이면 InvalidArgument다(할당 실패는 그 오류다):
//   - 항목 수가 형식 상한(uint32 texel)을 넘는다.
//   - instanceSlots가 비지 않았는데 instances와 칸 수가 다르거나, null 인스턴스에 자리가 있다.
//   - Point의 elements·terrains·sections·lods가 비지 않았는데 instances와 칸 수가 다르거나, 한 칸에
//   두
//     종류가 있다.
//   - 요소 id가 상한 밖(Rect는 0도)이거나, 지형 id가 null(Rect)이거나 마커 비트와 겹친다.
//   - 인스턴스가 없는 칸에 섹션이나 LOD가 있거나, 섹션 번호가 65534를 넘거나, LOD 번호가
//     RenderMaxInstanceLods 이상이거나, Rect에 sections나 lods가 있다.
//
// 사용 예(호스트 시험 — 가짜 picking 결과):
//   EditorPickResult fake(allocator);
//   fake.request = 7;
//   (void)fake.instances.TryPushBack(instance);
//   Array<uint8> blob(allocator);
//   REQUIRE(EncodeEditorPickResult(fake, blob));
ROCKS_RENDERDATA_API Result<void> EncodeEditorPickResult(const EditorPickResult& result,
                                                         Array<uint8>& out) noexcept;

// readback blob(결과 텍스처 RGBA8 전체 — Docs/Design/Renderer 49.4·49.8·49.10·45.2.13·55.5절, 형식
// 6)을 푼다. 요소 generation 항목은 elements로, 지형 마커가 선 항목은 terrains로 간다(Point는 여섯
// 지도를 칸마다 채운다). 실패: magic·형식 번호(앞 형식 포함)·종류·상태·크기·항목 수·요소 id
// 범위·섹션과 LOD 값이 맞지 않거나, 지형 항목의 generation이 0이거나, 인스턴스가 아닌 항목에 자리가
// 있으면 CorruptData, 할당 실패는 그 오류다. 실패하면 out은 바뀌었을 수 있다.
ROCKS_RENDERDATA_API Result<void> DecodeEditorPickResult(Span<const uint8> bytes,
                                                         EditorPickResult& out) noexcept;

} // namespace rocks::render
