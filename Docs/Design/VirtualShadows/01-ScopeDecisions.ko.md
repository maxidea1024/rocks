# 1. 범위와 결정

[목차](README.ko.md)

## 1.1 이름

| Rocks | UE | 뜻 |
|---|---|---|
| 가상 그림자, `VirtualShadow…`, `render.virtual_shadows.*` | Virtual Shadow Map, `r.Shadow.Virtual.*` | 이 기능 |
| 맵(`VirtualShadowMap`) | `FVirtualShadowMap` | 투영 하나. 가상 크기 16384², mip 8단 |
| 페이지 | page | 맵의 128 × 128 조각 |
| 페이지 표 | page table | 가상 페이지가 풀의 어디에 있는지 적은 텍스처 |
| 풀 | physical page pool | 실제로 메모리를 가진 페이지들의 텍스처 |
| 페이지 기록(`VirtualShadowPageRecord`) | physical page metadata | 풀의 페이지마다 주인, 나이, 상태 |
| 정적 층, 동적 층 | static/dynamic cached | 움직이지 않는 물체의 깊이, 모두 합친 깊이 |
| 거친 페이지 | coarse page | 화면 밖을 읽는 곳(안개, 반투명)을 위해 늘 두는 성긴 페이지 |
| 받는 곳 mask | receiver mask | 페이지 안에서 화면이 정말 읽는 8 × 8 칸 |
| 그림자 맵 안의 광선 | SMRT | 광원의 크기만큼 번지는 그림자를 맵에서 구하는 방법 |

## 1.2 언제 쓰는가

아래를 모두 만족하는 view와 광원이다. 나머지는 지금의 atlas 그림자(Renderer 9장)를 쓴다.

| 대상 | 조건 |
|---|---|
| 설정 | `render.virtual_shadows.enabled`(기본 끔. UE 엔진 기본값도 끔이다) |
| 장치 | Polyte를 그릴 수 있고(`PolyteCaps::supported`: D3D12, Vulkan) PS가 storage image에 쓸 수 있으며(`features.pixelStores`) 대상 없는 pass가 16384²까지 된다(5.3절) |
| view | Deferred이고 Wireframe이 아니며 반사·하늘빛 capture가 아니다 |
| 광원 | 동적 그림자를 드리우고, 이 view들에서 구운 그림자 mask를 쓰지 않는다(VSD4) |

판정은 광원과 그림자 묶음(`ShadowViewGroup`)마다 한다. 묶음 안에 가상 그림자를 쓰지 않는 view가 하나라도 있으면 그 view를 위해 atlas 그림자도 만든다. 화면 분할에서 한쪽만 Forward+인 때가 그렇다.

Polyte 메시가 하나도 없는 장면에서도 쓴다. 보통 메시도 페이지에 그린다(5.3절).

## 1.3 지금 그림자와의 관계

| 지금 있는 것 | 가상 그림자를 쓰는 광원에서 |
|---|---|
| CSM 단, spot·point·rect의 atlas 타일 | 만들지 않는다(1.2절의 섞인 묶음은 빼고) |
| directional의 물체별 그림자(inset, 자기 전용) | 만들지 않는다. clipmap이 물체에 필요한 해상도를 이미 준다. 자기 전용은 6.5절 |
| 정적 그림자 캐시(`RendererShadowCache.cpp`) | 쓰지 않는다. 4장이 대신한다 |
| 접촉 그림자, 물체별 반투명 그림자, 구름 그림자, 이종 볼륨 그림자 | 그대로 곱하거나 최솟값을 취한다 |
| 광선 추적 그림자(RayScene 7장) | 광선을 고른 광원은 화면에서 광선을 쓴다. 가상 그림자는 반투명과 안개가 읽으므로 거친 페이지만 둔다 |
| 거리장 그림자 | clipmap의 끝 뒤를 잇는다. 지금의 CSM 끝과 같은 fade다 |
| voxel 태양 그림자(`VoxelSun`) | 그대로 atlas에 만든다. 화면 조명이 읽지 않는 다른 용도다 |

## 1.4 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| VSD1 | 풀은 `R32Uint` 텍스처 배열이고 깊이를 `InterlockedMax`로 쓴다. 64 bit atomic은 쓰지 않는다 | 깊이만 남기므로 32 bit로 충분하다. UE도 이 자리는 32 bit다(`NS/NaniteWritePixel.ush` 87). UE가 64 bit를 요구하는 것은 Nanite의 지원 조건을 빌려 쓰기 때문이다(`RenderUtils.cpp` 1519) |
| VSD2 | D3D11과 GLES는 지원하지 않는다 | UE와 같다. 두 backend는 Polyte가 없고, 셰이더를 더하면 쿠킹 시간만 는다 |
| VSD3 | Forward+ view는 atlas를 쓴다 | 요청 표시에 화면 깊이가, 마스크에 GBuffer 법선이 필요하다. UE도 forward에서 끈다 |
| VSD4 | 구운 그림자 mask를 쓰는 Mixed 광원은 atlas에 남긴다 | 그 광원의 그림자 view는 "굽지 않은 물체만", "구운 물체만"으로 나뉜다(Renderer 30.6.6절). 한 페이지에 두 뜻을 담을 수 없다. 굽지 않았거나 채널이 모자라 mask가 없는 광원은 가상 그림자를 쓴다 |
| VSD5 | 머티리얼 셰이더를 늘리지 않는다. 지금의 그림자 머티리얼 셰이더가 상수 하나로 "atlas에 깊이", "풀에 쓰고 버림"을 가른다 | UE는 대상마다 퍼뮤테이션을 둔다. Rocks에서는 WPO나 Masked를 쓰는 머티리얼마다 셰이더가 넷씩 늘어 쿠킹이 길어진다(5.4절) |
| VSD6 | 무효화는 CPU가 아는 변경 목록(상자와 층)을 올려 GPU가 페이지에 표시한다 | UE는 GPU 장면 갱신의 앞뒤로 두 번 나눠 옛 자리와 새 자리를 읽는다(`VSM/VirtualShadowMapCacheManager.cpp`). Rocks의 `RenderScene`은 옛 상자와 새 상자를 함께 알므로 한 번이면 된다 |
| VSD7 | 그림자 값은 화면 마스크로 만든다 | 광선 여러 개를 쏘는 계산을 조명 셰이더의 광원 loop 안에 넣으면 셰이더가 커지고 갈래가 갈린다. UE도 마스크다(`VSS/VirtualShadowMapProjection.usf`) |
| VSD8 | 풀이 모자라면 해상도를 낮춰 맞추고, 그래도 모자라면 받지 못한 요청 수를 로그와 통계로 알린다 | 조용히 그림자가 빠지지 않게 한다(Renderer 9.2절의 규칙) |
| VSD9 | 막는 물체 가림(HZB)은 첫 단계에서 빼고 VS7에서 넣는다 | 없어도 그림은 같다. 비용만 다르다 |
| VSD10 | 넣지 않는 것: 실험 기능인 froxel 표시(`MarkPagesUsingFroxels`), 머리카락 가닥과 1인칭 전용 맵, 미리 거른 먼 clipmap | 앞의 하나는 UE에서도 기본 꺼짐이다. 나머지는 Rocks에 그 대상(가닥, 1인칭 표면 표시)이 없다. 먼 clipmap은 기본 꺼짐이고 VS9 뒤에 재서 정한다 |
| VSD11 | Graphics에 대상(attachment)이 없는 pass를 더한다 | 풀에 쓰는 하드웨어 래스터는 대상이 필요 없다. 16384² 가짜 대상은 R8로도 256 MiB다. API 다섯이 모두 지원하는 기능이다(5.3절) |
| VSD12 | 보통 메시는 mip마다 viewport를 바꿔 따로 그린다 | UE는 한 번에 그리고 `SV_ClipDistance`로 mip의 끝을 자른다. Rocks의 셰이더 규칙에는 이 시맨틱이 없고, 머티리얼 VS마다 출력이 느는 것보다 간접 그리기 몇 번이 싸다(5.5절). VS9에서 잰다 |
