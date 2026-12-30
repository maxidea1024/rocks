# Rocks Files VS Code 확장

Rocks 파일 형식을 VS Code 언어에 연결하는 선언형 확장이다(코드·빌드 단계 없음). 저장소 안 개발용이며 마켓에 올리지 않는다. Sparks(`.spark`)는 [sparks](../sparks/README.md) 확장이 맡는다.

| 확장자 | 언어 | 비고 |
|---|---|---|
| `.rsh`·`.rsf` | HLSL(VS Code 내장) | 셰이더 머리·엔트리. 아래 이름을 더 칠한다 |
| `.rocksproject`·`.rocksplugin` | JSON | 기술자는 엄격 JSON이다(주석·끝 쉼표 불가, `Programs/Rocks.Build/Descriptors.cs`) |

셰이더는 내장 HLSL 언어(`hlsl`)에 확장자만 더하므로 HLSL을 다루는 다른 확장도 그대로 붙는다. 내장 문법 위에 injection 문법(`syntaxes/rocks-shader.injection.tmLanguage.json`)을 얹어 다음을 칠한다.

- `Engine/Shaders/Public/Platform.rsh`의 이름: `ROCKS_*` 매크로(함수형 `ROCKS_IMAGE_FORMAT(...)`·`ROCKS_ROOT_CONSTANTS(...)`와 정의 값 `ROCKS_BACKEND_*` 등), `RWTextureCube`·`RWTextureCubeArray`, `RocksDebugBuffer`
- 내장 문법이 모르는 HLSL 이름: `StructuredBuffer`, `RaytracingAccelerationStructure`, 16·64비트 형식(`uint64_t`·`float16_t` 등), `template`·`typename`·`enum`, 속성(`[numthreads(...)]`·`[unroll]`·`[branch]` 등), `[[vk::...]]`

## 설치

VS Code 명령 `Developer: Install Extension from Location...`에 이 폴더를 준다. 문법을 고치며 쓸 때는 이 폴더를 VS Code로 열고 F5(확장 개발 창), 칠해진 범위는 `Developer: Inspect Editor Tokens and Scopes`로 본다.

## 한계

- 어휘 강조만 한다. 진단·자동완성·정의 이동은 없다(셰이더 언어 서버가 필요하면 HLSL 언어 서버 확장을 따로 쓴다 — 다만 Rocks 정의 조립이 넣는 `ROCKS_*` 값은 모른다).
- injection은 `source.hlsl` 전체에 걸리므로 일반 `.hlsl` 파일에서도 위 이름이 칠해진다.
