# 산맥 지형 콘텐츠의 원본(Terrain 14.7.5절 TN5g2)

SandboxSource `--showcase terrain-mountain`이 쓰는 지면 텍스처, layer info, 물리 재질, 머티리얼이다. 에디터 패키지는 `/Game/Terrain`(`Content/Terrain`)이다.

## 파일

| 파일 | 내용 |
| --- | --- |
| `T_Terrain<layer>_BH.png` | RGB 색(sRGB), A 높이. `pack_textures.py`가 만든다 |
| `T_Terrain<layer>_NRA.png` | RG 법선 XY(+V 방향이 초록), B 거칠기, A 가림(선형). `pack_textures.py`가 만든다 |
| `M_TerrainMountainGrass.rmaterial` | 산맥 머티리얼에 풀과 돌을 놓는 `Terrain.GrassOutput`을 더한 소스(Terrain 6.8.7절). `make_terrain.py`가 만든다 |
| `M_TerrainGrassBlade.rmaterial`, `M_TerrainStone.rmaterial` | 풀잎과 돌의 머티리얼 소스. `make_terrain.py`가 만든다 |
| `SM_TerrainGrass*.glb`, `SM_TerrainStone*.glb` | 풀과 돌의 메시. `make_terrain.py`가 `grass_meshes.py`로 만든다 |
| `M_TerrainMountain.rmaterial` | 머티리얼 소스. `make_terrain.py`가 만든다 |
| `M_TerrainGap.rmaterial` | 지형을 감싸 틈을 찾는 상자의 머티리얼 소스. `make_terrain.py`가 만든다 |
| `M_TerrainWeights.rmaterial` | 칠 weight만 색으로 보이는 Unlit 머티리얼 소스(Terrain 16.11절). `make_terrain.py`가 만든다 |
| `M_TerrainCrater.rmaterial` | 예제 스크립트 brush가 render target에 그리는 머티리얼 소스. `make_terrain.py`가 만든다 |
| `../../Scripts/Terrain/CraterBrush.spark` | 땅에 구덩이를 파는 지형 brush 스크립트(Terrain 18장). `Shape`에 `/Game/Terrain/M_TerrainCrater`를 고른다 |
| `import_terrain.sh` | `/Game/Terrain`을 지우고 다시 만드는 명령. `make_terrain.py`가 만든다 |
| `check_cooked_level.sh` | 산맥 장면을 레벨로 저장하고 쿠킹해 게임 target의 화면을 찍는다. 견주는 명령은 스크립트 머리에 있다(Terrain 9.7.7절) |
| `check_polyte_level.sh` | 산맥, 칠 weight, 구멍의 세 장면을 Polyte를 켠 레벨로 쿠킹해 Polyte 메시와 heightmap으로 그린 화면을 찍는다. 견주는 명령과 한도는 스크립트 머리에 있다(Terrain 16.11절) |
| `check_grass_level.sh` | 풀과 돌을 놓은 산맥 레벨의 grass map을 만들고 쿠킹해, 놓은 화면과 놓지 않은 화면을 찍는다(Terrain 6.8.7절) |
| `compare_views.py` | 두 벌의 화면을 재는 도구 |

`pack_textures.py`는 높이를 1과 99 백분위로 0과 1까지 펴고, 법선에서 평균 기울기를 뺀다. 나머지 값은 원본 그대로다. 색과 거칠기의 보정은 텍스처가 아니라 머티리얼 파라미터가 한다.

## 출처와 라이선스

모두 Poly Haven의 1K PNG이고 라이선스는 CC0(퍼블릭 도메인 — 출처 표기 의무 없음)이다. 받은 원본은 저장소에 넣지 않는다. `pack_textures.py`가 아래 주소에서 받아 md5를 확인한다.

`https://dl.polyhaven.org/file/ph-assets/Textures/png/1k/<에셋>/<에셋>_<맵>_1k.png`

| layer | 에셋 | 실제 크기 | 맵 | md5 |
| --- | --- | --- | --- | --- |
| Grass | [forrest_ground_01](https://polyhaven.com/a/forrest_ground_01) | 2 m | diff | `8b85fb10bc45ac4969262edb5965133f` |
| | | | nor_dx | `409b8ede6c25d27c20f9a616319ee9aa` |
| | | | arm | `e6d08b420397de4144e872a10317c997` |
| | | | disp | `99be1c0e8b6c6856f1c41e4731a24922` |
| Scree | [rocky_trail](https://polyhaven.com/a/rocky_trail) | 2 m | diff | `ec2633210495bda16b05b05fe2128aed` |
| | | | nor_dx | `570506305dd9bd3424b81f83e182b394` |
| | | | arm | `6a1df6eea0954ae1cf8ec3be15e6b2db` |
| | | | disp | `117ca975110f58ee5b3f268d17412b5f` |
| Rock | [marble_cliff_02](https://polyhaven.com/a/marble_cliff_02) | 6.8 m | diff | `33cbff598c3bf8c6ff28c78f1fe2aedd` |
| | | | nor_dx | `6bc5d65609aef78ebdfd832438cbc6ba` |
| | | | arm | `379685ea9b80c0ceeec2a76095b5f0f2` |
| | | | disp | `c5c15b41ebb05cc501010cc4c84f997f` |
| Snow | [snow_02](https://polyhaven.com/a/snow_02) | 2 m | diff | `7fd13580f5e8e4c7b7ca7eb02b5e0c1b` |
| | | | nor_dx | `4e3122971e1c85a2a227af754006d0d7` |
| | | | arm | `4dc88ca22b319dc7ac5e1ae139be8ce8` |
| | | | disp | `ac190f15723eb0850917e8812b7a6808` |

## 다시 만들기

```text
python -I Programs/Sandbox/TestContentTerrain/Sources/Terrain/pack_textures.py <받은 원본을 둘 폴더(저장소 밖)>
python Programs/Sandbox/TestContentTerrain/Sources/Terrain/make_terrain.py
bash Programs/Sandbox/TestContentTerrain/Sources/Terrain/import_terrain.sh
```

## 머티리얼을 다른 지형에 쓰기

`M_TerrainMountain`의 머티리얼 instance를 만들고 파라미터를 바꾼다.

- `QuadSize`: 지형 한 칸의 크기(m, 기본 4). 지형은 world 축과 나란하고 X, Y, Z의 scale이 같아야 한다. 절벽을 옆에서 투영하는 좌표가 높이를 칸과 같은 단위로 읽기 때문이다.
- `<layer>Size`: 텍스처 한 장이 덮는 크기(m). `<layer>Tint`, `<layer>Saturation`, `<layer>NormalStrength`, `<layer>Roughness`: 색, 채도, 법선 세기, 거칠기 배율.
- `FarFadeStart`, `FarFadeEnd`: 가까운 크기에서 먼 크기로 넘어가는 카메라 거리(cm). `FarSizeRatio`: 두 크기의 비.
- `MacroStrength`: 수백 m 주기의 색 얼룩 세기. 0이면 끈다.
