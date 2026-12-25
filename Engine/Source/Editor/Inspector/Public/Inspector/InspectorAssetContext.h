#pragma once

namespace rocks::editor {

class AssetKindRegistry;
class AssetThumbnailService;
class EditorAssetSession;
class ShellAssetBrowsing;

// Inspector가 에셋 참조 행에 쓰는 에셋 문맥이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE
// 에셋 고르기의 Asset Registry·Content Browser 몫). assets는 후보를 고를 에셋 색인을 주는 셸 에셋
// 세션, browsing은 "Use Selected"·찾아가기가 쓰는 셸 에셋 브라우저 연결이다. 둘 다 Inspector
// 원본보다 오래 산다(셸이 패널보다 오래 쥔다). 비어 있으면 에셋 후보·고르기가 NotReady다. kinds는
// 에셋 칸 메뉴 Edit가 쓰는 종류 등록부다(Docs/Design/RocksStrata 33.13절 5 — 없으면 Edit가 꺼진다).
// thumbnails가 있으면 에셋 칸이 썸네일을 보인다(52.4절 10).
//
// 사용 예(패널이 원본에 준다):
//   view.SetAssetContext(
//       {.assets = context.assets, .browsing = context.assetBrowsing, .kinds = context.kinds,
//        .thumbnails = context.thumbnails});
struct InspectorAssetContext {
    EditorAssetSession* assets = nullptr;
    ShellAssetBrowsing* browsing = nullptr;
    AssetKindRegistry* kinds = nullptr;
    AssetThumbnailService* thumbnails = nullptr;
};

} // namespace rocks::editor
