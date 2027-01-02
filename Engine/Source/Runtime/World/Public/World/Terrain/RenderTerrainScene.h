#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/SceneTerrainGrassMap.h>
#include <World/Terrain/SceneTerrainOverlay.h>
#include <World/Terrain/SceneTerrainTarget.h>

namespace rocks::render {

// RenderData 값이다(World는 RenderData에 의존하지 않는다 — 앞선 선언과 const 참조로만 받는다).
struct TerrainRenderDesc;
struct TerrainTextureDesc;

} // namespace rocks::render

namespace rocks {

// 지형의 렌더 장면 접점이다(Docs/Design/Renderer 45.2.1절 TNR1 — UE FLandscapeComponentSceneProxy
// 생성·갱신과 heightmap·weightmap 텍스처 생성·사각형 갱신의 게임 쪽 몫). World 모듈은 렌더 장면을
// 모르므로 지형 모듈(TN4)이 이 접점에 삽입 텍스처와 component 렌더 값을 보내고,
// 구현(WorldIntegration RenderSceneSubsystem)이 머티리얼을 렌더 id로 바꿔 프레임 끝 렌더러 변경
// 목록으로 보낸다. World::SetRenderTerrainScene으로 꽂는다.
//
// 사용 예(지형 component Render 상태 — 렌더 값은 RenderData RenderTerrainDesc.h):
//   RenderTerrainScene* scene = GetWorld().GetRenderTerrainScene();
//   auto heightmap = scene->AddTexture(textureDesc, pixels);          // 삽입 텍스처
//   desc.heightmap = render::RenderTextureRef{heightmap.Value()};     // 같은 slot 값
//   auto added = scene->AddComponent(Handle(), desc, materials);  // CreateSystemState(Render)
//   scene->UpdateTextureRegion(heightmap.Value(), 0, x, y, w, h, rect);  // 편집 붓
//   // DestroySystemState(Render):
//   scene->RemoveComponent(added.Value());
//   scene->RemoveTexture(heightmap.Value());
//
// 스레드: World의 게임 스레드 전용이고, 렌더 연결의 BuildFrame과 Commit 사이에 부르면 Fatal이다.
// 렌더 연결이 없으면 추가가 null handle을 돌려주고(그 값은 보내지 않는다) 나머지는 무동작이다.
class RenderTerrainScene {
public:
    virtual ~RenderTerrainScene() = default;

    // 지금 렌더 연결의 번호다. 연결이 없으면 0이고, 연결이 붙을 때마다 이 장면이 전에 쓰지 않은
    // 값이다. 연결이 떨어지면 삽입 텍스처와 component가 모두 사라지므로, 부르는 쪽은 handle과 함께
    // 이 번호를 기억하고 다르면 옛 handle을 쓰지 않고 새로 만든다.
    //
    // 사용 예:
    //   if (heightmapSerial != scene->ConnectionSerial()) { /* AddTexture를 다시 부른다 */ }
    virtual uint64 ConnectionSerial() const noexcept = 0;

    // heightmap·weightmap 삽입 텍스처를 만든다(텍스처 에셋이 아니다 — Terrain 9.4절). pixels는 mip
    // 0부터 꽉 찬 행으로 이은 mip 사슬 전체(BGRA8 — 4 byte texel)이고 구현이 복사한다(호출 뒤
    // 버려도 된다). 돌려준 handle의 slot이 render::RenderTextureRef 값이다. 오류: 크기 0·mip 수 0
    // 또는 그 크기의 mip 수 초과·픽셀 byte 수 불일치 InvalidArgument, 할당·lane 오류.
    virtual Result<SlotHandle> AddTexture(const render::TerrainTextureDesc& desc,
                                          Span<const uint8> pixels) noexcept = 0;

    // 텍스처를 놓는다. 렌더러에 간 값이 그 텍스처를 더는 가리키지 않게 된 packet이 받아들여진 뒤
    // 렌더 lane Retire를 건다(그 텍스처를 쓰는 component는 빼거나 다른 텍스처로 갱신한다).
    // 모르는 handle은 무동작이다.
    virtual void RemoveTexture(SlotHandle texture) noexcept = 0;

    // 편집 붓이 바꾼 사각형만 올린다(RenderBase 6.2절 TNR2). pixels는 꽉 찬 행(width × 4 byte
    // 간격)이다. 그 texel을 heightmap으로 읽는 component와 이 텍스처를 보이는 런타임 머티리얼은
    // 캐시된 그림자와 간접광을 다시 만든다. 그 texel을 읽고 가상 텍스처에 그리는 component는 고친
    // 자리의 페이지만 다시 그린다. mip 0을 먼저 올린다. 낮은 mip은 앞선 mip 0의 자리에서 왔는지를
    // 본다. 오류: 모르는 handle StaleHandle, mip·사각형이 텍스처
    // 밖이거나 byte 수 불일치 InvalidArgument, 할당·lane 오류.
    virtual Result<void> UpdateTextureRegion(SlotHandle texture, uint32 mipLevel, uint32 x,
                                             uint32 y, uint32 width, uint32 height,
                                             Span<const uint8> pixels) noexcept = 0;

    // component 렌더 값을 장면에 넣는다. owner는 그 지형 component다. 편집기의 선택 표시와 viewport
    // picking이 이 handle로 짝을 짓는다(null이면 고를 수 없는 지형이다). materials는 LOD 머티리얼
    // 목록 순 머티리얼 에셋이나 런타임 머티리얼(RenderMaterialScene — null은 엔진 기본
    // 머티리얼)이다. 런타임 머티리얼의 사용자는 부르는 쪽이 다른 머티리얼로 바꾼 UpdateComponent나
    // RemoveComponent까지 잡는다(그 뒤에는 바로 놓아도 된다 — 아직 그려지는 옛 값은 구현이 잡는다).
    // desc.materials는 무시한다(구현이 렌더 id로 채운다). desc의 Span은 호출 동안만 빌린다.
    // 머티리얼이 모두 준비된 프레임에 보낸다. 오류: materials 또는 desc.lodToMaterial이 비었거나
    // lodToMaterial이 목록 밖을 가리킴 InvalidArgument, 이 World가 모르는 런타임 머티리얼 NotFound,
    // 할당 실패, id 상한 CapacityExceeded.
    virtual Result<SlotHandle> AddComponent(ObjectHandle owner,
                                            const render::TerrainRenderDesc& desc,
                                            Span<const SceneMaterialRef> materials) noexcept = 0;

    // 값 전체를 다시 보낸다(인자 규칙은 AddComponent와 같다 — 머티리얼이 바뀌면 새 머티리얼이
    // 준비된 프레임에 보낸다). 오류: 모르는 handle StaleHandle, 나머지는 AddComponent와 같다.
    virtual Result<void> UpdateComponent(SlotHandle component,
                                         const render::TerrainRenderDesc& desc,
                                         Span<const SceneMaterialRef> materials) noexcept = 0;

    // component의 편집 표시를 바꾼다(Renderer 45.2.14절 TNR5). 에디터 viewport에만 보이고 그림자와
    // picking은 그대로다. baseMaterials는 원래 머티리얼 대신 그릴 불투명·마스크 머티리얼이고 LOD
    // n은 min(n, 수 - 1)번을 쓴다. overlays는 그 위에 차례로 덧그릴 투명 머티리얼이다. 둘 다 비면
    // 표시를 없앤다.
    //
    // 새 표시는 머티리얼이 모두 준비된 프레임에 보이고 그때까지 앞 표시가 남는다. 준비하지 못한
    // 덧그리기는 표시에서 빠지고, 바탕은 하나라도 준비하지 못하면 모두 원래 머티리얼로 그린다(둘 다
    // Warning). UpdateComponent는 표시를 바꾸지 않는다. 런타임
    // 머티리얼은 표시를 바꾸거나 component를 뺄 때까지 부르는 쪽이 잡는다. 오류: 모르는 handle
    // StaleHandle, null 머티리얼 InvalidArgument, 이 World가 모르는 런타임 머티리얼 NotFound, 할당
    // 실패(모두 앞 표시 그대로).
    //
    // 사용 예(붓이 닿은 component):
    //   const SceneTerrainOverlay brush[] = {{SceneMaterialRef(brushMaterial)}};
    //   scene->SetEditorDisplay(component, {}, brush);
    //   scene->SetEditorDisplay(component, {}, {});   // 붓이 떠났다
    virtual Result<void> SetEditorDisplay(SlotHandle component,
                                          Span<const SceneMaterialRef> baseMaterials,
                                          Span<const SceneTerrainOverlay> overlays) noexcept = 0;

    // component의 custom primitive data만 바꾼다(Docs/Design/Renderer 58.7절). 머티리얼이 번호로
    // 읽는 값이고, values가 0번부터다. 비면 모든 번호가 0이다. 호출 동안만 빌린다. 값 전체를 다시
    // 보내지 않으므로 색만 바꾸는 값은 그림자를 다시 그리지 않는다. 처음 값은 AddComponent의 desc에
    // 싣는다. 오류: 모르는 handle StaleHandle.
    //
    // 사용 예:
    //   scene->SetCustomPrimitiveData(component, terrain.CustomPrimitiveData());
    virtual Result<void> SetCustomPrimitiveData(SlotHandle component,
                                                Span<const float> values) noexcept = 0;

    // component가 든 묶음을 Polyte로 그릴 메시 component다(Terrain 16.7절 —
    // RenderInstancePolyteOnly 인스턴스를 만드는 정적 메시). null이면 heightmap으로만 그린다.
    // 묶음의 모든 component에 같은 메시를 준다. Polyte를 그리는 view에서는 메시가, 다른 view에서는
    // heightmap이 보인다.
    //
    // 메시가 아직 렌더 장면에 없으면 있을 때까지 heightmap이다. 메시 component를 지우거나 그 렌더
    // 상태를 없애도 바로 heightmap으로 돌아온다. UpdateComponent는 이 값을 바꾸지 않는다. 오류:
    // 모르는 handle StaleHandle, 할당 실패(앞 메시 그대로).
    virtual Result<void> SetPolyteMesh(SlotHandle component, ObjectHandle mesh) noexcept = 0;

    // component를 뺀다(편집 표시도 사라진다). 모르는 handle은 무동작이다.
    virtual void RemoveComponent(SlotHandle component) noexcept = 0;

    // --- grass map(Docs/Design/Renderer 55.7절 TNR10 — 지형 에디터) ---
    // component의 LOD 0 머티리얼을 정점마다 그려 GrassWeight 출력, 물리 머티리얼 번호와 WPO까지
    // 더한 높이를 읽어 달라고 한다. 0이 아닌 번호를 주고, 취소하지 않으면 TakeGrassMap에 결과가 꼭
    // 하나 나온다. 화면 밖이거나 view가 없어도 그린다.
    //
    // 결과는 부른 때의 값, 텍스처와 머티리얼로 그린 것이다. 그것이 아직 렌더러에 없거나 다음
    // packet 전에 바뀌면 기다리지 않고 NotReady로 끝난다. 다시 저장한 머티리얼의 새 판을 아직
    // 준비하고 있어도 그렇다.
    //
    // 오류: 렌더 연결이 없으면 NotFound, 모르는 handle StaleHandle, weightCount가
    // render::TerrainGrassMapMaxWeights를 넘으면 InvalidArgument, 할당 실패.
    //
    // 사용 예(프레임마다):
    //   auto request = scene->RequestGrassMap(component, {.weightCount = 2});
    //   ...
    //   SceneTerrainGrassMap map(allocator);
    //   while (scene->TakeGrassMap(map)) {
    //       if (map.error == ErrorCode::None) { /* map.heights, map.weights */ }
    //   }
    virtual Result<uint32> RequestGrassMap(SlotHandle component,
                                           const SceneTerrainGrassMapRequest& wanted) noexcept = 0;

    // 요청을 버린다. 그 결과는 나오지 않는다. 모르는 번호면 무동작이다.
    virtual void CancelGrassMap(uint32 request) noexcept = 0;

    // 끝난 결과 하나를 out에 옮기고 참을 준다. 없으면 거짓이다.
    virtual bool TakeGrassMap(SceneTerrainGrassMap& out) noexcept = 0;

    // --- render target에 그리기(Docs/Design/Terrain 17.9.5절 TN15r2) ---
    // 지금의 텍스처로 지형을 render target의 mip 0에 그리고 mip을 다시 만든다. 대상의 모든 층을
    // 먼저 지운다. 그리기는 렌더 lane에서 한다. 성공은 lane에 올렸다는 뜻이고, 그 뒤에 텍스처를
    // 빼도 된다. 부르는 쪽이 대상의 사용자여야 한다.
    //
    // 오류(대상은 그대로다): 렌더 연결이 없음 Unsupported, 모르는 대상 NotFound, 대상의 GPU
    // 텍스처가 아직 없음 NotReady, 모르는 텍스처 StaleHandle, 담을 수 없는 형식이나 차원, 모자란
    // 채널, 넓이가 없는 범위, 맞지 않는 목록 InvalidArgument, 할당·lane 오류. mip을 다시 만드는
    // 작업을 올리지 못한 오류만 그린 뒤에 난다. 그때 mip 0은 새 내용이다.
    virtual Result<void> DrawToTarget(const SceneTerrainTarget& wanted) noexcept = 0;
};

} // namespace rocks
