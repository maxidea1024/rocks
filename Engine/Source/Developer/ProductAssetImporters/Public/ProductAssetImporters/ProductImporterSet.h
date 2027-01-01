#pragma once

#include <AudioTools/ImpulseResponseImporter.h>
#include <AudioTools/SoundClipImporter.h>
#include <AudioTools/WaveTableBankImporter.h>
#include <CurveAssetTools/CurveAssetImporterSet.h>
#include <FontTools/FontFaceImporter.h>
#include <FontTools/PrebakedFontImporter.h>
#include <MaterialCook/MaterialSourceImporter.h>
#include <MeshTools/Import/BasicShapeImporter.h>
#include <MeshTools/Import/PhysicalMaterialMaskImporter.h>
#include <PlumeCook/PlumeScriptSourceImporter.h>
#include <TextureTools/SparseVolumeTextureImporter.h>
#include <TextureTools/TextureImport.h>

namespace rocks {

// 제품 임포터 묶음이다(Docs/Design/RocksStrata 23장 STD50 — Programs/Commandlet에서 옮김): 텍스처
// 9개 → 사운드 하나 → 임펄스 응답 하나(Docs/Design/AudioSystem 3.56.4절 — 기본 확장자 없음) →
// WaveTable bank 하나(3.57.47절 f10c — 기본 확장자 없음) → 커브
// 에셋 다섯(Docs/Design/CurveAssets 5.1절) → 글꼴 파일(Docs/Design/Font 14.4절) → 미리
// 구운 글꼴(Docs/Design/Font 16장 — 기본 확장자 없음) → 머티리얼 텍스트
// 원본(Docs/Design/MaterialSystem 4.7절) → Plume 스크립트 텍스트 원본(Docs/Design/Plume 6.12.13절)
// → 기본 도형 원본(Docs/Design/ RocksStrata 36.3절 24) → 물리 재질
// 마스크(Docs/Design/PhysicsModule 14.12절 — 기본 확장자 없음) 순서로 등록한다. 명령 실행 파일과
// 에디터 셸이 같은 묶음으로 임포트한다. Unreal 교환 임포터는 플러그인이라 넣지 않는다(명령 호스트가
// 따로 건다 — BuildTargets BD39).
//
// 사용 예:
//   ProductImporterSet importers;                       // 표보다 오래 산다
//   importers.font.SetInspector(&text::InspectFontFile); // 없으면 글꼴 임포트가 Unsupported다
//   importers.prebakedFont.SetBaker(&text::BakeFontGlyphs); // 없으면 글꼴 굽기가 Unsupported다
//   Array<AssetImporterRegistration> tokens(allocator); // 표보다 먼저 놓는다
//   if (auto registered = RegisterProductImporters(&importers, table, tokens); !registered) { ... }
//
// 수명: 등록한 표·토큰보다 오래 산다. 소유 스레드에서만 쓴다.
struct ProductImporterSet {
    TextureImporterSet textures;
    SparseVolumeTextureImporterSet sparseVolumeTextures;
    SoundClipImporter sound;
    ImpulseResponseImporter impulse;
    WaveTableBankImporter waveTableBank;
    CurveAssetImporterSet curves;
    FontFaceImporter font;
    PrebakedFontImporter prebakedFont;
    MaterialSourceImporter material;
    PlumeScriptSourceImporter plume;
    BasicShapeImporter shapes;
    PhysicalMaterialMaskImporter masks;
};

// state(ProductImporterSet)의 임포터를 위 순서로 table에 등록하고 토큰을 tokens에 붙인다
// (AssetImporterSetup 칸 모양). 오류: state가 null이면 InvalidArgument, 처음 실패한 등록의 오류
// (앞서 붙인 토큰은 tokens에 남는다 — 놓으면 해제된다).
ROCKS_PRODUCTASSETIMPORTERS_API Result<void>
RegisterProductImporters(void* state, AssetImporterTable& table,
                         Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
