# 에셋 미리보기 배경 원본

메시·머티리얼 편집기의 미리보기 장면이 쓰는 하늘과 바닥이다([48장](../../../../Docs/Design/RocksStrata/48-AssetPreview.ko.md) 48.4절 1). 모두 직접 만든 그림이라 외부 라이선스가 없다. 에셋은 `/Engine/Editor/Preview`에 있다.

| 원본 | 내용 |
|---|---|
| `T_PreviewStudio.hdr` | 1024 × 512 위도·경도 HDR. 회색 바탕(아래 0.10, 지평선 0.30, 위 0.55)과 면광원 셋(key 14, fill 3, rim 7). 색을 넣지 않아 미리보는 에셋의 색이 물들지 않는다 |
| `T_PreviewGrid.png` | 512 × 512 sRGB 격자. 한 장이 100 cm이고 10 cm마다 가는 선이 있다 |
| `M_PreviewSky.rmaterial` | Unlit, isSky. 구의 안쪽 면만 그린다(양면 + `TwoSidedSign` 마스크) — 구 밖의 카메라(직교 보기, 먼 원근)에서도 앞쪽 반구가 에셋을 가리지 않는다. 하늘 메시의 로컬 방향으로 표본하므로 메시를 돌리면 하늘이 돈다. 파라미터 `Intensity`(기본 0.88 — 기본 프로필의 sky light 세기) |
| `M_PreviewFloor.rmaterial` | DefaultLit, 거칠기 0.8. world XY로 격자를 표본한다 |
| `ShaderBall.rshape` | 머티리얼 편집기의 Shader Ball 도형. 기하는 `basic_shape` 임포터가 짓는다([MaterialEditor 12.5절](../../../../Docs/Design/MaterialEditor/12-ApplyAndLiveUpdate.ko.md) MED36) |

## 그림 다시 만들기

```text
python Engine/SourceArt/Editor/Preview/generate.py          # 두 그림을 쓴다
python Engine/SourceArt/Editor/Preview/generate.py --check  # 지금 파일과 같은지만 본다
```

면광원의 자리와 밝기는 스크립트 위쪽 표에 있다. key는 미리보기 directional(pitch −40°, yaw −67.5°)의 빛이 오는 쪽이다. 평균 휘도는 1.162, 위를 보는 면의 조도는 7.015다.

## 임포트

id는 고정이다. 새로 만들 때만 `--asset-id`를 준다. 원본을 고쳤으면 `asset-reimport`를 쓴다. 저장소 루트에서 부를 때는 아무 프로젝트나 `--project=<폴더>`로 준다.

```text
RocksCommandlet asset-import /Engine/Editor/Preview/T_PreviewStudio Engine/SourceArt/Editor/Preview/T_PreviewStudio.hdr --cube-layout=LongLat --compressionSettings=HDR --asset-id=a6934670-fbed-42f1-86c9-1a372ce4eee2
RocksCommandlet asset-import /Engine/Editor/Preview/T_PreviewGrid Engine/SourceArt/Editor/Preview/T_PreviewGrid.png --asset-id=d2398a62-c58d-4e21-b717-9d1609eb739a
RocksCommandlet asset-import /Engine/Editor/Preview/M_PreviewSky Engine/SourceArt/Editor/Preview/M_PreviewSky.rmaterial --asset-id=d11e1493-0623-450e-8f7f-3556b8e43e9d
RocksCommandlet asset-import /Engine/Editor/Preview/M_PreviewFloor Engine/SourceArt/Editor/Preview/M_PreviewFloor.rmaterial --asset-id=ed8027a3-b27a-42f5-9911-f6f4765977f5
RocksCommandlet asset-import /Engine/Editor/Preview/ShaderBall Engine/SourceArt/Editor/Preview/ShaderBall.rshape --asset-id=5c0e7b1d-3f4a-4c86-9a52-e1d06b47c9f3
```
