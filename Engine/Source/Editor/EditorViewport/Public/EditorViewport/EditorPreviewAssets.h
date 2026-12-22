#pragma once

#include <Object/AssetId.h>

// 미리보기 장면이 쓰는 엔진 에셋의 고정 AssetId다(Docs/Design/RocksStrata 48.4절 1). 원본은
// Engine/SourceArt/Editor/Preview이고 다시 만드는 방법은 그 폴더의 README.ko.md에 있다. 아래
// 다섯은 `Engine/Config/EngineContent.json5`의 필수 항목이다. 이 값과 표 항목은 그대로 둔다(시험
// EditorPreviewAssets_AreRequiredEngineContent가 대조한다).
namespace rocks::editor {

// `/Engine/Editor/Preview/T_PreviewStudio` — 하늘빛 cubemap이다.
inline constexpr AssetId PreviewStudioCubemapId{Guid{0xa6934670fbed42f1ull, 0x86c91a372ce4eee2ull}};
// `/Engine/Editor/Preview/M_PreviewSky` — 하늘 구 머티리얼이다.
inline constexpr AssetId PreviewSkyMaterialId{Guid{0xd11e14930623450eull, 0x8f7f3556b8e43e9dull}};
// `/Engine/Editor/Preview/M_PreviewFloor` — 바닥 머티리얼이다.
inline constexpr AssetId PreviewFloorMaterialId{Guid{0xed8027a3b27a42f5ull, 0x9911f6f4765977f5ull}};
// 기본 도형이다(`/Engine/BasicShapes/Sphere`·`Cylinder` — 지름·높이 100 cm, 중심 원점).
inline constexpr AssetId PreviewSphereMeshId{Guid{0x9f2daab65b0c4e2eull, 0x8fcb8653934fec46ull}};
inline constexpr AssetId PreviewCylinderMeshId{Guid{0xd8c54f30a1c74c2eull, 0xb702a0ecaf89275aull}};

} // namespace rocks::editor
