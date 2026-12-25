#pragma once

#include <AssetDatabase/AssetImporter.h>

// OpenVDB 파일(.vdb)을 sparse volume texture로 가져오는 임포터 둘이다(Docs/Design/Renderer 48.11절
// 6 — UE USparseVolumeTextureFactory 대응). 옵션은 SparseVolumeTextureImportOptions다.
//
// - sparse_volume(확장자 vdb 기본): 파일 하나를 StaticSparseVolumeTexture로 가져온다. 이어지는
// 번호의
//   파일이 둘 이상이면(`smoke_0001.vdb`, `smoke_0002.vdb`…) 시퀀스 임포터에 넘긴다. 하나만
//   가져오려면
//   `--importer=sparse_volume`으로 고른다.
// - sparse_volume_sequence: 고른 파일을 포함하는 빈틈없는 번호 구간을 AnimatedSparseVolumeTexture의
//   프레임으로 가져온다(번호 순). 재임포트하면 늘고 준 파일이 반영된다.
//
// 데이터 칸(sourceFrames·volumeResolution·mipCount·형식·fallback)은 매번 다시 쓴다. 주소 모드는 새
// 에셋만 Clamp로 정하고, 재임포트는 사용자가 바꾼 설정을 모두 남긴다.
//
// 사용 예(표 등록):
//   SparseVolumeTextureImporterSet importers;
//   auto registered = RegisterSparseVolumeTextureImporters(&importers, table, tokens);
namespace rocks {

inline constexpr StringView SparseVolumeImporterName = "sparse_volume";
inline constexpr StringView SparseVolumeSequenceImporterName = "sparse_volume_sequence";
// 주 원본이 아닌 프레임의 역할 접두다(`frame:000000012`).
inline constexpr StringView SparseVolumeFrameRolePrefix = "frame:";

enum class SparseVolumeImportKind : uint8 {
    // 파일 하나다.
    Static,
    // 번호 붙은 파일들이다.
    Sequence
};

// 임포터 하나다. 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_TEXTURETOOLS_API SparseVolumeTextureImporter final : public AssetImporter {
public:
    explicit SparseVolumeTextureImporter(SparseVolumeImportKind kind) noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    Result<void> Inspect(const AssetImportSource& source,
                         AssetImportInspection& out) noexcept override;

    // 임포트 창의 내용이다(48.11절 8 — UE SOpenVDBImportWindow): 속성마다 형식과 성분 네 칸, 파일의
    // grid 표. 처음 값은 자동 배정이다. 오류: grid가 하나도 없음 NotFound, 읽을 수 있는 grid가
    // 없거나 지원하지 않는 판 Unsupported, 손상 CorruptData, 너무 많은 grid CapacityExceeded, 할당
    // 실패.
    Result<void> PreviewOptions(const AssetImportSource& source,
                                AssetImportOptionPreview& out) noexcept override;
    Text OptionsHeading() const noexcept override;

    // 실패 진단(detail = 원본 번호): 손상·프레임끼리 맞지 않음·데이터 없음·너무 큰 볼륨
    // InvalidSource, 읽을 수 있는 grid가 없거나 지원하지 않는 판 UnsupportedSourceFormat, 옵션의
    // 이름이 파일에 없음 InvalidImportOption(detail = 칸 번호, A.x가 0). 까닭은 로그에 적는다.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    SparseVolumeImportKind kind_;
    AssetImporterInfo info_;
};

struct SparseVolumeTextureImporterSet {
    SparseVolumeTextureImporter single{SparseVolumeImportKind::Static};
    SparseVolumeTextureImporter sequence{SparseVolumeImportKind::Sequence};
};

// state(SparseVolumeTextureImporterSet*)의 임포터 둘을 table에 등록하고 토큰을 tokens에 둔다. 오류:
// null state InvalidArgument, 등록 오류(Texture 타입이 등록되지 않았으면 NotFound), 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void>
RegisterSparseVolumeTextureImporters(void* state, AssetImporterTable& table,
                                     Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
