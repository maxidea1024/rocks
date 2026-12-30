# HDRI 하늘 원본(Renderer 28.10.2절 RS5h2)

Sandbox `--sky hdri`가 쓰는 하늘 원본이다. 에디터 패키지는 `Content/Sky/`다.

## 출처와 라이선스

- `Kloofendal48dPartlyCloudyPureSky2k.hdr` — Poly Haven "Kloofendal 48d Partly Cloudy (Pure Sky)", 2k(2048 × 1024) Radiance HDR. 라이선스 CC0(퍼블릭 도메인 — 출처 표기 의무 없음). <https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky>
  - 받은 파일 `kloofendal_48d_partly_cloudy_puresky_2k.hdr`, md5 `2eba3a4d7eeb23cbfbeca364c97e7980`.
- `SkyHdriLight.hdr` — 위 파일에서 만든 sky light 판(아래 식), md5 `1174a25573730b81cde59d890969b288`.

## 방향

위도·경도(equirect) 그림이다. 맨 윗줄이 world +Z, 가로 가운데가 world −Y, 가로 3/4 지점이 world +X다(28.10.1절). texel (x, y)의 방향은 θ = (y + 0.5)/H · π, φ = ((x + 0.5)/W · 2 − 1) · π일 때 (sin θ sin φ, −sin θ cos φ, cos θ)다.

해(가장 밝은 영역의 휘도 가중 중심)는 u 0.59515, v 0.23394 — world 해 쪽 방향 (0.3774, −0.5542, 0.7419), 고도 47.89°다. Sandbox 해 directional은 pitch −47.89°, yaw 124.26°다.

## 에너지(원본 단위, 휘도 Y = 0.2126 R + 0.7152 G + 0.0722 B)

- 해 원뿔(해 방향 3° 안) 조도: 해에 수직 4.515, 지면 3.350.
- 해를 뺀 하늘의 지면 조도 1.439. 해 원뿔 밖 최대 휘도 35.709. 원본 최대 72559(해 원반).
- 배율 s = directional 기본 조도 10 lux ÷ 4.515 = 2.2148을 돔 emissive(M_SkyHdri)와 sky light 세기에 곱한다.

## SkyHdriLight.hdr 만드는 법

1. 해 원뿔(방향과 해 방향의 내적 > cos 3°) 안에서 휘도가 35.709를 넘는 texel은 색 비를 지키며 휘도 35.709로 줄인다(rgb × 35.709 / Y — 352 texel).
2. 4 × 4 상자 평균으로 512 × 256으로 줄인다.
3. 압축하지 않은 RGBE(줄마다 RLE 없음, 머리 `-Y 256 +X 512`)로 쓴다. 각 texel은 m = max(r, g, b), (mant, e) = frexp(m)일 때 (⌊r · mant · 256 / m⌋, ⌊g · …⌋, ⌊b · …⌋, e + 128)이다.

해 빛은 directional이 따로 비추므로 sky light에서는 뺀다(두 번 들어가지 않게).

## 임포트

```text
RocksCommandlet asset-import /Game/Sky/T_SkyHdri Programs/Sandbox/TestContent/Sources/Sky/Kloofendal48dPartlyCloudyPureSky2k.hdr --cube-layout=LongLat --project=Programs/Sandbox/TestContent
RocksCommandlet asset-import /Game/Sky/T_SkyHdriLight Programs/Sandbox/TestContent/Sources/Sky/SkyHdriLight.hdr --cube-layout=LongLat --compressionSettings=HDR --project=Programs/Sandbox/TestContent
RocksCommandlet asset-import /Game/Sky/M_SkyHdri Programs/Sandbox/TestContent/Sources/Sky/M_SkyHdri.rmaterial --project=Programs/Sandbox/TestContent
```

위도·경도 변환으로 `T_SkyHdri`는 면 1024, `T_SkyHdriLight`는 면 256 Cube가 된다(28.10.1절 면 크기 식). `M_SkyHdri`는 Unlit·isSky·양면이고 emissive = T_SkyHdri(−CameraVector) × 2.2148이다.
