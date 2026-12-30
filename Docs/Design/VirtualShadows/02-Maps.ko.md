# 2. 맵

[목차](README.ko.md)

맵 하나는 투영 하나다. 가상 해상도는 언제나 16384²(페이지 128 × 128)이고, 지역 광원은 그 아래로 mip 7단(8192² … 128²)을 더 가진다.

| 광원 | 맵 |
|---|---|
| 방향광 | 화면 view마다 clipmap 단계 수만큼. 단계마다 mip 0만 쓴다 |
| spot | 하나 |
| point, rect | 면 여섯 |
| 화면에서 아주 작은 지역 광원 | 면마다 페이지 하나짜리 맵(2.3절) |

## 2.1 깊이

- 풀에는 reversed-Z 깊이의 float bit를 `uint`로 넣는다. 가까울수록 크므로 `InterlockedMax`가 가장 가까운 것을 남긴다. 0은 비어 있음(가장 먼 곳)이다.
- 직교는 선형, 원근은 `near / z`다. 양의 float는 bit 순서와 값 순서가 같다.
- 그릴 때 bias를 더하지 않는다. 치우침은 읽는 쪽이 준다(6.3절).
- 깊이 방향으로 광원 쪽 바깥에 있는 직교 시전 물체는 가까운 면에 눌러 그린다(지금의 CSM과 같다).

## 2.2 방향광의 clipmap

단계 `L`은 카메라를 가운데 둔 정사각형이다. 단계가 하나 오르면 두 배 넓고 두 배 성기다.

| 값 | 규칙 | UE |
|---|---|---|
| 단계 범위 | `render.virtual_shadows.clipmap.first_level`(6) – `.last_level`(22) | `r.Shadow.Virtual.Clipmap.FirstLevel` 6, `LastLevel` 22 |
| 단계가 맡는 반지름 | `2^(L+1)` cm | `FVirtualShadowMapClipmap::GetLevelRadius` |
| 투영의 반폭 | 반지름 × 2. 중심을 옮겨 맞춘 뒤에도 반지름이 모두 들어온다 | 같다 |
| 중심 | 광원 기저에서 카메라 위치를 반지름 단위로 내림. 곧 페이지 32개 단위로만 움직인다 | 같다 |
| 깊이 범위 | 중심 ± 반지름 × `.z_range_scale`(1000) | `ZRangeScale` |

중심이 페이지 단위로 움직이므로 카메라가 이동해도 겹치는 페이지의 내용은 그대로다. 페이지 주소만 옮긴다(4.2절).

**단계 고르기.** 표면 점이 읽는 단계는 `floor(log2(카메라까지의 거리) + bias)`이고 범위로 자른다. bias는 아래 합이다.

1. `render.virtual_shadows.resolution_bias.directional`(움직이는 광원은 `.directional_moving`. 둘은 광원의 최근 움직임으로 잇는다)
2. `log2(0.5 / 투영의 M00 × 16384 / 화면 폭)`. 화면 화소 하나와 그림자 texel 하나의 크기를 맞춘다. 0보다 작아지지 않는다
3. 풀이 찰 때의 전역 bias(3.7절)

요청할 때와 읽을 때 같은 함수를 부른다(`VirtualShadowCommon.rsh`). 식이 어긋나면 요청하지 않은 페이지를 읽어 구멍이 난다.

**끝.** 마지막 단계의 반지름 밖은 그림자가 없다. 광원의 `dynamicShadowDistance`는 쓰지 않는다(UE `UseFarShadowCulling` 0과 같다). 거리장 그림자가 켜져 있으면 마지막 단계의 끝에서 이어진다.

## 2.3 지역 광원

- spot은 바깥 원뿔을 담는 원근 투영 하나, point와 rect는 90° 면 여섯이다. 면의 순서는 지금의 `ShadowPointFaceCount` 순서다. 가까운 면은 광원의 값, 먼 면은 감쇠 반경이다.
- 표면 점이 읽는 mip은 `그 점에서 화면 화소 하나의 크기 ÷ 맵 texel 하나의 크기`의 log2에 bias를 더해 내림한 것이다. bias는 `.resolution_bias.local`(움직이면 `.local_moving`)과 전역 bias다.
- **작은 광원.** 모든 view에서 필요한 가장 또렷한 mip이 마지막 mip이면(그림자 전체가 페이지 하나에 들어간다) 페이지 하나만 가진 맵을 쓴다. 페이지 표의 자리를 21845칸이 아니라 1칸 쓴다. 상한은 8192개다. 프레임마다 `render.virtual_shadows.max_small_light_updates`(1)개만 새로 그리고, 나머지는 지난 내용을 쓴다. 가장 오래 기다린 것부터다. 처음 나타난 광원은 이 수에 매이지 않는다: 그림자가 없는 프레임을 보이지 않게 한다. 종류가 바뀌면 캐시는 버린다(UE `DistantLightMode` 1, `MaxDistantUpdatePerFrame` 1).

## 2.4 맵 자료

`VirtualShadowMapData`는 맵마다 하나이고 storage buffer에 둔다.

| 칸 | 내용 |
|---|---|
| 투영 | translated world → 광원 view(3 × 3과 원점의 상위와 하위), view → clip |
| 종류 | 방향광·원근·페이지 하나, clipmap 단계 번호, 남은 단계 수 |
| clipmap | 이 단계의 중심이 첫 단계의 중심에서 떨어진 페이지 수, 단계 고르기 bias |
| 캐시 | 지난 프레임의 맵 번호, 페이지 이동량, 플래그(정적 층을 쓰지 않음, 거친 페이지 규칙) |
| 광원 | 광원 자료의 번호, 반지름, 깊이 cull 범위 |

광원 자료(`ForwardLightRecords`)에는 첫 맵 번호 한 칸을 더한다. 없으면 0이고 있으면 번호 + 1이다.

맵 번호는 프레임마다 새로 매긴다. 앞의 8192개는 페이지 하나짜리 맵의 자리다.
