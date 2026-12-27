# 가상 텍스처 — 6. 페이지 그리기

[목차](README.ko.md)

런타임 가상 텍스처의 생산자다. 장면의 물체를 위에서 내려다보며 타일에 그린다. 지형 grass map을 그리는 pass(Renderer 55.7절)와 같은 방식이다.

## 6.1 카메라

- 볼륨의 로컬 −Z를 바라보는 직교 투영이다(`MakeRuntimeVirtualTexturePageView`). 화면의 오른쪽이 U, 아래가 V다. 범위는 페이지의 UV 사각형에 테두리를 더한 것이고, 깊이는 볼륨의 Z 범위다. 볼륨의 윗면과 아랫면에 놓인 표면이 잘리지 않게 깊이를 양쪽으로 두께의 0.01%(적어도 0.01 cm) 넓힌다. 두께가 0인 볼륨도 이 덕분에 그려진다. UE는 넓히지 않는다.
- level l의 페이지는 축마다 UV로 2^l ÷ (level 0의 페이지 수)를 덮는다. 정사각형이 아니면 거친 level에서 짧은 축의 페이지가 UV 1을 넘는다. 넘은 자리에는 볼륨이 없으므로 테두리의 폭까지만 그릴 물체를 고르고, 셰이더도 읽지 않는다.
- view 상수의 원점은 페이지의 가운데, 볼륨의 윗면에서 위의 여유(0.01%)만큼 올라간 자리다. 큰 세계에서도 정점 위치의 정밀도가 페이지 크기로 정해진다.
- 머티리얼이 읽는 값: `runtimeVirtualTextureOutputLevel`은 level, `…OutputDerivative`는 texel 하나의 세계 크기, `…MaxLevel`은 가장 높은 level이다. UE는 texel 크기의 절반을 준다. `UVRange.GetExtent()`가 폭의 절반이기 때문이다(`R/RuntimeVirtualTextureRender.cpp:2197, 2215`). 이름이 뜻하는 값과 다르므로 따르지 않는다. UE에서 옮긴 머티리얼이 이 값을 쓰면 mip 하나만큼 다르다. 카메라 벡터는 (0, 0, 1)의 볼륨 회전이다. 시간은 이 프레임의 값이다. 노출은 넣지 않는다.
- 높이의 0은 볼륨의 모서리 여덟 가운데 가장 낮은 세계 Z, 1은 가장 높은 Z다. 범위는 적어도 1 cm로 본다. 읽는 쪽(7.3절)도 같은 함수 `RuntimeVirtualTextureSpace::WorldHeight`를 쓴다.
- texel의 크기를 셰이더가 알아야 하므로 화면 미분은 그대로 유효하다. 텍스처의 mip은 타일의 해상도에 맞게 골라진다.

## 6.2 그릴 물체

렌더러는 장면마다 가상 텍스처에 그려지는 물체의 목록을 id별로 갖는다. 페이지마다 이 목록을 거른다(`RuntimeVirtualTextureDraws`).

1. 물체의 세계 bounds를 볼륨 공간으로 옮겨 페이지의 사각형(테두리 포함)과 겹치는지 본다. Z 범위 밖도 뺀다. 가장자리 페이지의 테두리에는 볼륨 바로 밖의 물체도 그린다. 그런 물체가 바뀌면 그 페이지를 다시 그려야 하므로, 다시 그릴 범위는 UV를 0과 1로 자르지 않는다(`RuntimeVirtualTextureDamageRegion`).
2. d = 물체 bounding sphere의 지름 ÷ 페이지 세계 폭의 **절반**이다(UE의 식). 폭은 테두리를 포함한 투영의 가로다. `minCoverage`가 0이 아니면 `floor(d × 타일의 픽셀 폭) < 1 << minCoverage`인 페이지에서 그리지 않는다. 0이면 `maxLevel − level < cullMips`인 페이지에서 그리지 않는다.
3. LOD는 `clamp(lodBias − floor(log2(d)), 물체의 LOD 범위)`다. 범위는 6.2.1절의 목록 가운데 올라온 것이다.
4. 순서는 translucency 정렬 우선순위, 그다음은 볼륨 축으로 잰 bounds 중심의 높이(낮은 것 먼저), 그다음은 중심의 X와 Y, 그다음은 그림의 해시(6.2.1절), 마지막이 행 번호다. 순서가 곧 덮는 순서다. 위에서 내려다보는 그림이라 우선순위가 같으면 높은 것이 덮는 편이 맞다. 행 번호는 LOD가 바뀌면 달라지므로 그림이 같아 순서가 보이지 않을 때만 쓴다. UE는 우선순위가 같은 것의 순서를 정하지 않는다. 지형은 같은 우선순위에서 늘 먼저다(VT6).

그리는 종류는 렌더 메시를 가진 물체(정적 메시, 인스턴스 메시, 스플라인 메시, 절차 메시)와 지형이다. Polyte 메시는 대체 메시로 그린다. 스킨드 메시와 입자는 그리지 않는다. 내용이 프레임마다 바뀌어 캐시와 맞지 않는다. 목록에 넣은 component는 에디터의 지도 검사가 알린다.

인스턴스 메시는 페이지마다 겹치는 자리 묶음(64개씩)만 그린다. LOD와 cull은 묶음 전체의 bounds로 정한다. 묶음 안에서는 섹션마다 바로 선 자리를 먼저, 뒤집힌 자리(음수 배율)를 나중에 그리고, 그 안에서는 자리 순서다. 뒤집힌 자리는 컬 방향이 달라 다른 그리기가 된다. 자리 순서를 끝까지 지키려면 뒤집힌 자리마다 그리기를 나눠야 하므로 이렇게 정했다.

이어서 그리는 물체의 메시와 섹션과 머티리얼이 같으면 그리기 하나로 합친다. 인스턴스는 목록 순서로 그려지므로 덮는 순서가 그대로다. 머티리얼이 다른 섹션이 여럿인 메시는 물체마다 나뉜다.

섹션마다의 머티리얼은 주 pass와 같은 함수(`ChooseMeshSectionMaterial`)로 고르고 두 가지를 다르게 한다.

- 자기 머티리얼에 이 가상 텍스처로 낼 값이 없으면 그리지 않는다. 준비되기를 기다리지도, 엔진 기본 머티리얼로 대신하지도 않는다.
- 컴파일하는 동안은 그리지 않는다. 주 pass는 그동안 엔진 기본 머티리얼로 그린다. 컴파일에 실패한 것은 여기서도 기본 머티리얼로 그린다.

Volume 도메인은 그리지 않는다.

빠진 것이 있는 페이지는 `RuntimeVirtualTexturePageDraws::isIncomplete`로 알린다: 아직 준비되지 않은 머티리얼, GPU Scene의 버퍼가 느는 동안 행을 받지 못한 인스턴스, 색인의 상한에 걸린 인스턴스다. 이런 페이지는 임시 타일이다(6.6절).

### 6.2.1 물체의 LOD 목록

메인 화면의 LOD는 게임이 카메라로 골라 인스턴스 하나에 메시 하나만 보낸다(EngineRuntime 30.9절). 페이지의 LOD는 카메라와 상관없으므로 그 메시로 그리면 안 된다. 카메라가 움직일 때마다 타일이 달라지고, 가까운 카메라가 만든 타일과 먼 카메라가 만든 타일의 모양이 섞인다.

- 게임은 목록(`virtualTextures`)이 있는 정적 메시, 인스턴스 메시, 스플라인 메시의 LOD를 최소 LOD부터 마지막까지 모두 올리고, `SceneChangeList::virtualTextureLods`로 인스턴스마다 LOD 번호, 메시, 섹션 머티리얼의 목록을 보낸다. Polyte가 있는 메시, LOD가 하나인 메시, 실행 중에 만든 메시, LOD를 고정한 컴포넌트는 보내지 않는다. 이런 물체는 인스턴스의 메시로 그린다.
- 목록은 인스턴스를 더한 뒤에 따로 보낸다. 다른 LOD를 기다리느라 물체가 화면에 늦게 나오지 않는다. 모든 LOD의 준비가 끝나거나 실패한 뒤 한 번 보낸다. 실패한 LOD는 목록에서 빼고 Warning을 한 번 낸다. 없는 머티리얼의 섹션은 화면과 같이 엔진 기본 머티리얼로 그리고 Warning을 낸다. 목록이 오면 그 물체의 범위를 다시 그린다.
- 인스턴스의 LOD만 바뀌면 옛 행을 빼고 새 행을 더하지만, 올려 둔 목록을 같은 packet에 실으므로 그림은 같다. 렌더러는 한 번의 적용에서 빠진 그림과 같은 그림(가상 텍스처 목록, 상자, 해시가 같다)이 다시 들어오면 두 범위를 모두 버린다. 그림의 해시는 목록이 있으면 인스턴스의 메시 대신 목록을 본다.
- 렌더러는 목록의 메시와 머티리얼을 인스턴스의 것과 똑같이 사용 중으로 센다.
- LOD를 화면에서 강제하는 CVar와 편집 화면이 섹션을 숨기거나 하나만 보이는 표시(Renderer 49.10절)는 목록에 넣지 않는다. 보기 설정이 타일에 굳으면 끈 뒤에도 남는다. 메시가 끈 섹션은 어느 LOD에서도 그리지 않는다.
- 상자는 WPO를 뺀 메시 상자다. 페이지는 WPO를 그리지 않는다(6.3절).

## 6.3 셰이더 `RuntimeVirtualTexturePass`

- 정점 입력 축과 머티리얼 축이 있는 pass다. 타입은 `RuntimeVirtualTextureVertex`와 `RuntimeVirtualTexturePixel`이고, 픽셀 셰이더의 permutation은 여섯이다(1.2절 16). 정점 셰이더는 종류와 상관없다.
- 컴파일하는 머티리얼: Surface 도메인이고 `RuntimeVirtualTextureOutput` 노드에 연결한 출력이 있는 것과 엔진 기본 머티리얼이다. 연결한 출력의 bit(`MaterialVirtualTextureOutput`)는 번역 결과 `virtualTextureOutputMask`에 있다. 셰이더를 고르는 머티리얼 사실에 `virtualTextureOutputs`로 싣고, 쿠킹한 머티리얼은 그 사실을 이미 담으므로 렌더러도 같은 값을 읽는다. 노드가 없는 머티리얼은 그려지지 않으며 지도 검사가 알린다.
- 픽셀 셰이더는 연결한 출력이 그 permutation의 출력과 하나라도 겹칠 때만 컴파일한다. 색만 내는 머티리얼에는 높이 셰이더가 없다. 엔진 기본 머티리얼은 모든 출력을 가진 것으로 보고 여섯을 다 컴파일한다.
- 정점 입력은 `StaticMesh`(인스턴스 묶음도 이것이다), `SplineMesh`, `Terrain` 셋이다. 스킨드 메시, 입자, Polyte에는 없다.
- 픽셀 단계 저장 이미지가 없는 형식에는 타입이 없다(VTD14). 셰이더가 저장 이미지를 쓰지는 않지만, 읽을 수 없는 가상 텍스처를 그릴 까닭이 없다.
- 연결한 출력이 가상 텍스처의 종류와 하나도 겹치지 않으면 그리지 않는다. 컴파일에 실패한 머티리얼은 기본 머티리얼로 그린다. 아직 컴파일하는 머티리얼은 그리지 않는다(6.6절).
- 정점 위치에는 World Position Offset을 더하지 않는다(UE와 같다). 바람에 흔들리는 순간이 타일에 굳는 것을 막는다. 그리기 거리로 버리지도 않는다. 페이지에 보일지는 6.2절이 정한다. Radia 카드와 같은 규칙이라 정점 함수 하나(`MeshPassMaterialVertexWithoutOffset`)를 함께 쓴다.
- 렌더러는 머티리얼의 다른 메시 pass를 열 때 그 머티리얼이 내는 출력마다 셰이더를 함께 연다. 셰이더가 없는 옛 쿠킹이면 그릴 때 Warning을 한 번 내고 그 머티리얼을 뺀다. target과 블렌드는 `RuntimeVirtualTexturePageTargets`가 정한다.
- 타일마다 상수 블록 `RuntimeVirtualTexturePass`를 묶는다: 에셋의 `customMaterialData`(노드 `RuntimeVirtualTextureCustomData`가 읽는다), texel의 세계 크기, level과 가장 높은 level, 볼륨의 가장 낮은 높이와 높이 범위의 역수.
- 노드가 없는 머티리얼(엔진 기본 머티리얼뿐이다)은 표면의 색, Specular, Roughness, 픽셀 법선, 세계 Z를 내고, 불투명도는 1, 나머지는 0이다.

target마다의 값이다. a는 불투명도이고, 높이를 뺀 모든 값에 a를 곱해 적는다. 네 번째 채널은 섞는 데만 쓴다. 높이에 a를 곱하면 `Max`로 섞을 때 땅이 낮아진다. 법선의 배치는 2.4절과 같고 z는 부호를 정하는 데만 쓴다.

| 셰이더 | target 0 | target 1 | target 2 |
| --- | --- | --- | --- |
| `BaseColor` | 색 | | |
| `BaseColorNormalRoughness` | 색 | 법선 x, Roughness, 법선 y | |
| `BaseColorNormalSpecular`(세 종류) | 색 | 법선 x, 법선 y, Mask | Specular, Roughness, 법선 z |
| `Mask4` | Mask4 xyz | Mask4 w | |
| `WorldHeight` | 높이(`R16Unorm`) | | |
| `Displacement` | 변위(`R16Unorm`) | | |

- 형식은 `RGBA8Unorm`이고 색은 sRGB다. `BaseColorNormalRoughness`의 색은 sRGB 형식이 아니고 셰이더가 바꾼 값을 적는다. 낮은 품질 압축이면 두 target이 `R5G6B5Unorm`이고 정리 단계 없이 그대로 복사한다. 블렌드는 색 `One, InvSrcAlpha`, alpha `Zero, One`이다. `WorldHeight`는 `Max`로 섞는다.
- 머티리얼이 연결하지 않은 출력의 채널은 쓰지 않는다. 길 메시가 색만 내면 밑의 법선이 남는다. 색 쓰기 mask로 막는다. 출력마다 여는 채널은 아래 표다.
- 법선은 볼륨 공간이 아니라 세계 공간이다.
- 투명 물체처럼 섞으므로 깊이를 쓰지 않는다. 한 메시 안에서 겹치는 면은 삼각형 순서로 덮는다.

| 셰이더 | BaseColor | Normal | Roughness | Specular | Mask | Mask4 |
| --- | --- | --- | --- | --- | --- | --- |
| `BaseColor` | t0 rgb | | | | | |
| `BaseColorNormalRoughness` | t0 rgb | t1 rb | t1 g | | | |
| `BaseColorNormalSpecular` | t0 rgb | t1 rg, t2 b | t2 g | t2 r | t1 b | |
| `Mask4` | | | | | | t0 rgb, t1 r |

alpha 채널은 늘 닫는다. UE는 alpha를 열고 `Zero, One`으로 남기는데 결과가 같다.

masked 머티리얼은 opacity mask로 자른다. 불투명도는 노드의 Opacity 입력이고 기본은 1이다.

## 6.4 지형

- 지형 component는 LOD 하나의 고정 격자로 그린다. morph와 이웃 LOD 맞추기가 없다. LOD는 `maxLod − virtualTextureNumLods … maxLod`에서 페이지의 texel 크기로 고른다.
- `virtualTextureRenderWithQuad`를 켜면 가장 거친 격자(component마다 사각형)로 그리고, 픽셀 셰이더가 높이와 법선을 heightmap에서 읽는다. `virtualTextureQuadHighQuality`는 높이를 네 점으로 보간한다. 높이가 필요 없는 종류에는 아무 차이가 없다.
- 구멍은 heightmap 경로와 같은 mask로 자른다.
- grass map pass의 `BindTerrainHeightmap`과 정점 격자를 함께 쓴다.

## 6.5 압축과 복사

- 그리는 중간 텍스처는 타일 여럿을 담는 격자 하나다. 격자의 타일을 한 번에 그린다. 타일마다 viewport와 scissor를 바꾼다. 물체의 묶음은 페이지마다 만든다.
- 격자(`RuntimeVirtualTexturePageGrid`)의 한 변은 2048 texel까지다. 타일이 그보다 크면 하나씩 그린다. 한 프레임의 타일이 격자에 다 들어가지 않으면 격자를 여럿 그린다. 칸 수는 축마다 2의 거듭제곱이다. 프레임마다 타일 수가 조금씩 달라도 같은 크기의 임시 텍스처를 다시 쓰게 하기 위해서다. 압축과 정리는 타일이 있는 줄까지만 한다.
- 압축 CS `RuntimeVirtualTextureCompress`가 격자 전체를 한 번에 정수 텍스처로 만든다. permutation은 내용 종류(압축하지 않는 `WorldHeight`는 뺀다)와 BC, ETC다. D3D에는 ETC 텍스처가 없으므로 ETC를 굽지 않는다. 8 byte 블록의 layer는 `RGBA16Uint`, 16 byte 블록의 layer는 `RGBA32Uint` 텍스처에 적는다. sRGB 형식인 layer의 색은 압축하기 전에 sRGB로 바꾼다. 법선 z의 부호는 0이나 1로 반올림한다. 아무것도 그리지 않은 자리의 값은 지울 때의 값이다: 색과 나머지는 0, 법선은 (0, 0, 1)이다.
- 압축하지 않는 풀은 압축 CS 대신 정리 CS `RuntimeVirtualTexturePack`이 target들을 2.4절의 layer 배치로 옮긴다(`Mask4`와 `BaseColorNormalSpecular` 셋). `RGBA8Unorm`에 적고, sRGB인 layer의 색은 셰이더가 sRGB로 바꾼다. 풀의 sRGB 형식과는 복사로 이어진다. target과 layer의 배치가 같은 종류(`BaseColor`, `WorldHeight`, `Displacement`, `BaseColorNormalRoughness`)는 이 단계를 건너뛴다.
- 어느 쪽이든 4.1절의 복사로 타일마다 풀에 놓는다. layer마다 복사 pass 하나가 격자의 타일을 모두 옮긴다.
- 압축 CS와 정리 CS는 그 종류의 타일을 처음 넣을 때 연다. 가상 텍스처를 쓰지 않는 프로젝트가 셰이더를 읽지 않게 한다. 클래스는 `RuntimeVirtualTexturePageGpu`다. 가상 텍스처를 만들 때 `Open(shape)`이 그 종류의 셰이더를 미리 열어, 없으면 만들지 않게 한다(5.5절). 없는 셰이더는 타입 이름과 함께 Error를 한 번 남기고, 엔진 셰이더를 바꿀 때까지 다시 찾지 않는다. 메모리가 모자라 열지 못한 것은 기억하지 않고 다음에 다시 연다.

## 6.6 임시 타일

타일을 그릴 때 다음 가운데 하나면 임시로 표시한다.

- 물체의 머티리얼 셰이더나 메시가 아직 준비되지 않았다. 준비되지 않은 물체는 그리지 않는다. 에디터에서 컴파일 중인 머티리얼도 같다. 기본 머티리얼의 무늬가 지형에 찍히지 않게 하기 위해서다.
- 인스턴스가 GPU Scene의 행을 아직 받지 못했다. 행을 받아도 그림이 바뀐 것으로 치지 않으므로 여기서 다시 그려야 한다.
- 머티리얼의 텍스처가 아직 올라오지 않았다. 지금은 텍스처가 모든 mip과 함께 한 번에 올라오므로 "있음"과 "없음"뿐이다. mip 스트리밍(TextureStreaming TS2)이 생기면 이 타일에 필요한 mip까지 올라왔는지를 본다.

처리:

- 임시 타일도 보인다. 비어 있는 것보다 낫다.
- 타일은 기다리는 것의 목록을 갖는다(머티리얼, 메시, 텍스처와 필요한 mip). **모두** 끝나면 한 번 다시 그린다. 그 전에 다시 그리는 것은 많아야 한 번이고, 60프레임을 넘게 기다릴 때다. 상태가 바뀔 때마다 그리면 mip 하나마다 타일을 다시 그려 예산이 바닥난다.
- **끝나는 경우는 성공만이 아니다.** 셰이더 컴파일 실패, 없는 메시, 읽기 실패, 승인되지 않은 mip 요구는 목록에서 지운다. 실패한 머티리얼은 기본 머티리얼로 그린다. 그래서 기다림은 늘 끝난다.
- mip 스트리밍이 생긴 뒤에는 필요한 mip을 TextureStreaming의 pin(그 문서 4.6절: owner, 목표 mip, 기한, 예산 승인)으로 요구한다. 관찰 지점은 카메라 거리만 알기 때문이다. 타일이 확정되거나 풀리면 놓는다. pin이 생기는 TS3에서 함께 잇고, 그 전에는 필요 없다.
- 확정된 타일을 다시 그릴 때는 지금 있는 mip으로 그린다. 새 pin을 걸고 임시로 되돌리는 것은 다시 그리는 까닭이 내용의 변화일 때뿐이다. 이어 고치기는 pin을 걸지 않는다.

## 6.7 렌더러의 프레임

`RuntimeVirtualTextureGpu`가 `VirtualTextureGpu`(4.5절), `RuntimeVirtualTexturePageGpu`(6.5절), `RuntimeVirtualTextures`(5.5절)를 갖는다. 렌더러 하나에 하나다. 물체를 그리는 일은 머티리얼 pass를 아는 `RendererGpu`가 한다.

장면마다 다음 순서로 돈다. 자리는 물체의 GPU 자료가 준비된 뒤, 그림자를 비롯해 머티리얼을 읽는 첫 pass의 앞이다.

1. `Update`: 볼륨에 가상 텍스처를 맞추고, 만들지 못한 것을 볼륨 표에 적고, 바뀐 범위와 미리 부르기를 받는다. 이어서 이 프레임의 페이지를 고르고 페이지 테이블을 고친다.
2. `Paints`가 준 가상 텍스처마다 페이지를 격자로 나눈다. 격자마다 중간 텍스처를 만들고, 그릴 물체를 모으고(6.2절), raster pass 하나로 모든 칸을 그린다. 그릴 것이 없는 격자도 지우는 pass는 둔다.
3. `AddStorePasses`: 압축하거나 정리해 풀에 넣는다(6.5절).

- 페이지마다 `View`와 `RuntimeVirtualTexturePass` 상수 블록이 하나씩이다. 하늘 광과 대기의 블록은 장면의 것을 묶는다. 머티리얼이 읽을 수 있기 때문이다. 그림자와 반사처럼 화면에 매인 것은 빈 자원이다.
- view 상수의 나머지(시간, 바람 등)는 그 packet의 첫 view를 따른다.
- 그릴 view가 없거나 머티리얼 셰이더가 없는 프레임에는 페이지를 고르지 않는다. 바뀐 범위는 그때도 받으므로 잃지 않는다.
- 물체의 색인 상한(`texelBufferElements`)을 넘겨 빠진 인스턴스가 있으면 Error를 한 번 남긴다.
- 어느 단계든 실패하면 그 장면의 기록이 실패하고 `Fail`을 부른다. 그래프가 끝난 뒤의 `Complete`는 프레임의 가상 텍스처를 실패로 다룬다. 그 프레임의 타일은 풀고, 다음 프레임에 다시 고른다.
- 앞 프레임의 `Complete` 없이 새 프레임이 오면 앞 프레임을 실패로 본다.

이 기능을 쓸 수 있는 장치(`IsSupported`)는 다음을 모두 갖춘다. 하나라도 없으면 `render.virtual_texture.enabled`가 꺼진 것과 같다.

| 조건 | 쓰는 곳 |
| --- | --- |
| 픽셀 단계의 저장 이미지 | 피드백(4.4절) |
| compute 셰이더 | 테이블 고치기, 압축, 정리 |
| target마다 다른 블렌드와 쓰기 mask(`independentBlend`) | 머티리얼이 내지 않는 채널을 남기기(6.3절) |
| 엔진 셰이더 | 픽셀 단계 저장 이미지가 없는 형식에는 타입이 없다(VTD14) |

에디터가 실행 중에 엔진 셰이더를 바꾸면 셰이더를 닫았다가 다시 연다. 이미 만든 가상 텍스처와 타일은 그대로 두고, 다음에 그릴 때 새 셰이더를 쓴다.
