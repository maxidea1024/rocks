# 가상 텍스처 — 6. 페이지 그리기

[목차](README.ko.md)

런타임 가상 텍스처의 생산자다. 장면의 물체를 위에서 내려다보며 타일에 그린다. 지형 grass map을 그리는 pass(Renderer 55.7절)와 같은 방식이다.

## 6.1 카메라

- 볼륨의 로컬 −Z를 바라보는 직교 투영이다. 범위는 페이지의 UV 사각형에 테두리를 더한 것이고, 깊이는 볼륨의 Z 범위다.
- level l의 페이지는 축마다 UV로 2^l ÷ (level 0의 페이지 수)를 덮는다. 정사각형이 아니면 거친 level에서 짧은 축의 페이지가 UV 1을 넘는다. 넘은 자리에는 볼륨이 없으므로 빈 채로 두고, 셰이더도 읽지 않는다.
- view 상수의 원점은 페이지의 가운데다. 큰 세계에서도 정점 위치의 정밀도가 페이지 크기로 정해진다.
- 머티리얼이 읽는 값: `runtimeVirtualTextureOutputLevel`은 level, `…OutputDerivative`는 texel 하나의 세계 크기, `…MaxLevel`은 가장 높은 level이다. 카메라 벡터는 (0, 0, 1)의 볼륨 회전이다. 시간은 이 프레임의 값이다.
- texel의 크기를 셰이더가 알아야 하므로 화면 미분은 그대로 유효하다. 텍스처의 mip은 타일의 해상도에 맞게 골라진다.

## 6.2 그릴 물체

렌더러는 장면마다 가상 텍스처에 그려지는 물체의 목록을 id별로 갖는다. 페이지마다 이 목록을 거른다.

1. 물체의 세계 bounds를 볼륨 공간으로 옮겨 페이지의 사각형과 겹치는지 본다. Z 범위 밖도 뺀다.
2. d = 물체 bounding sphere의 지름 ÷ 페이지 세계 폭의 **절반**이다(UE의 식). `minCoverage`가 0이 아니면 `floor(d × 타일의 픽셀 폭) < 1 << minCoverage`인 페이지에서 그리지 않는다. 0이면 `maxLevel − level < cullMips`인 페이지에서 그리지 않는다.
3. LOD는 `clamp(lodBias − floor(log2(d)), 물체의 LOD 범위)`다. 아직 스트리밍되지 않은 자세한 LOD는 범위에서 뺀다.
4. 순서는 translucency 정렬 우선순위, 그다음은 물체의 정해진 번호다. 순서가 곧 덮는 순서다.

그리는 종류는 렌더 메시를 가진 물체(정적 메시, 인스턴스 메시, 스플라인 메시, 절차 메시)와 지형이다. Polyte 메시는 대체 메시로 그린다. 스킨드 메시와 입자는 그리지 않는다. 내용이 프레임마다 바뀌어 캐시와 맞지 않는다. 목록에 넣은 component는 에디터의 지도 검사가 알린다.

인스턴스 메시는 페이지마다 겹치는 인스턴스만 그린다. 묶음의 cluster 트리로 거른다.

## 6.3 셰이더 `RuntimeVirtualTexturePass`

- 정점 입력 축과 머티리얼 축이 있는 pass다. `MakeMaterialPass`로 등록한다. permutation은 여섯이다(1.2절 16).
- 컴파일하는 머티리얼: Surface 도메인이고 `RuntimeVirtualTextureOutput` 노드가 있는 것과 엔진 기본 머티리얼이다. 연결한 출력의 bit는 번역 결과 `virtualTextureOutputMask`에 이미 있다. 쿠킹한 머티리얼에 이 값을 싣고, 셰이더를 고르는 머티리얼 사실에도 더한다. 노드가 없는 머티리얼은 그려지지 않으며 지도 검사가 알린다.
- 연결한 출력이 종류와 하나도 겹치지 않으면 그리지 않는다. 기본 머티리얼은 모든 출력을 가진 것으로 본다. 셰이더를 컴파일하는 동안의 대체도 기본 머티리얼이다.

target마다의 값이다. a는 불투명도이고, 높이를 뺀 모든 값에 a를 곱해 적는다. 네 번째 채널은 섞는 데만 쓴다. 높이에 a를 곱하면 `Max`로 섞을 때 땅이 낮아진다. 법선의 배치는 2.4절과 같고 z는 부호를 정하는 데만 쓴다.

| 셰이더 | target 0 | target 1 | target 2 |
| --- | --- | --- | --- |
| `BaseColor` | 색 | | |
| `BaseColorNormalRoughness` | 색 | 법선 x, Roughness, 법선 y | |
| `BaseColorNormalSpecular`(세 종류) | 색 | 법선 x, 법선 y, Mask | Specular, Roughness, 법선 z |
| `Mask4` | Mask4 xyz | Mask4 w | |
| `WorldHeight` | 높이(`R16Unorm`) | | |
| `Displacement` | 변위(`R16Unorm`) | | |

- 형식은 `BGRA8Unorm`이고(GLES는 2.4절) 색은 sRGB다. `BaseColorNormalRoughness`의 색은 sRGB 형식이 아니고 셰이더가 바꾼 값을 적는다. 낮은 품질 압축이면 두 target이 `R5G6B5Unorm`이고 정리 단계 없이 그대로 복사한다. 블렌드는 색 `One, InvSrcAlpha`, alpha `Zero, One`이다. `WorldHeight`는 `Max`로 섞는다.
- 머티리얼이 연결하지 않은 출력의 채널은 쓰지 않는다. 길 메시가 색만 내면 밑의 법선이 남는다.
- 법선은 볼륨 공간이 아니라 세계 공간이다.
- 투명 물체처럼 섞으므로 깊이를 쓰지 않는다. 한 메시 안에서 겹치는 면은 삼각형 순서로 덮는다.

masked 머티리얼은 opacity mask로 자른다. 불투명도는 노드의 Opacity 입력이고 기본은 1이다.

## 6.4 지형

- 지형 component는 LOD 하나의 고정 격자로 그린다. morph와 이웃 LOD 맞추기가 없다. LOD는 `maxLod − virtualTextureNumLods … maxLod`에서 페이지의 texel 크기로 고른다.
- `virtualTextureRenderWithQuad`를 켜면 가장 거친 격자(component마다 사각형)로 그리고, 픽셀 셰이더가 높이와 법선을 heightmap에서 읽는다. `virtualTextureQuadHighQuality`는 높이를 네 점으로 보간한다. 높이가 필요 없는 종류에는 아무 차이가 없다.
- 구멍은 heightmap 경로와 같은 mask로 자른다.
- grass map pass의 `BindTerrainHeightmap`과 정점 격자를 함께 쓴다.

## 6.5 압축과 복사

- 그리는 중간 텍스처는 타일 여럿을 담는 격자 하나다. 한 프레임의 타일을 한 번에 그린다. 타일마다 viewport와 scissor를 바꾼다. 물체의 묶음은 페이지마다 만든다.
- 압축 CS `RuntimeVirtualTextureCompress`가 격자 전체를 한 번에 정수 텍스처로 만든다. 아무것도 그리지 않은 자리의 값은 지울 때의 값이다: 색과 나머지는 0, 법선은 (0, 0, 1)이다.
- 압축하지 않는 풀은 압축 CS 대신 정리 CS `RuntimeVirtualTexturePack`이 target들을 2.4절의 layer 배치로 옮긴다. target과 layer의 배치가 같은 종류(`BaseColor`, `WorldHeight`, `Displacement`, `BaseColorNormalRoughness`)는 이 단계를 건너뛴다.
- 어느 쪽이든 4.1절의 복사로 타일마다 풀에 놓는다.

## 6.6 임시 타일

타일을 그릴 때 다음 가운데 하나면 임시로 표시한다.

- 물체의 머티리얼 셰이더나 메시가 아직 준비되지 않았다. 준비되지 않은 물체는 그리지 않는다. 에디터에서 컴파일 중인 머티리얼도 같다. 기본 머티리얼의 무늬가 지형에 찍히지 않게 하기 위해서다.
- 머티리얼의 텍스처가 아직 올라오지 않았다. 지금은 텍스처가 모든 mip과 함께 한 번에 올라오므로 "있음"과 "없음"뿐이다. mip 스트리밍(TextureStreaming TS2)이 생기면 이 타일에 필요한 mip까지 올라왔는지를 본다.

처리:

- 임시 타일도 보인다. 비어 있는 것보다 낫다.
- 타일은 기다리는 것의 목록을 갖는다(머티리얼, 메시, 텍스처와 필요한 mip). **모두** 끝나면 한 번 다시 그린다. 그 전에 다시 그리는 것은 많아야 한 번이고, 60프레임을 넘게 기다릴 때다. 상태가 바뀔 때마다 그리면 mip 하나마다 타일을 다시 그려 예산이 바닥난다.
- **끝나는 경우는 성공만이 아니다.** 셰이더 컴파일 실패, 없는 메시, 읽기 실패, 승인되지 않은 mip 요구는 목록에서 지운다. 실패한 머티리얼은 기본 머티리얼로 그린다. 그래서 기다림은 늘 끝난다.
- mip 스트리밍이 생긴 뒤에는 필요한 mip을 TextureStreaming의 pin(그 문서 4.6절: owner, 목표 mip, 기한, 예산 승인)으로 요구한다. 관찰 지점은 카메라 거리만 알기 때문이다. 타일이 확정되거나 풀리면 놓는다. pin이 생기는 TS3에서 함께 잇고, 그 전에는 필요 없다.
- 확정된 타일을 다시 그릴 때는 지금 있는 mip으로 그린다. 새 pin을 걸고 임시로 되돌리는 것은 다시 그리는 까닭이 내용의 변화일 때뿐이다. 이어 고치기는 pin을 걸지 않는다.
