#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UnrealExchange/ExchangeBundle.h>
#include <UnrealExchange/ExchangeSettings.h>
#include <UnrealExchange/UnrealExchangeImportOptions.h>

// 교환 A2f 임포터들이 같이 쓰는 검사 단계와 설정 적용이다(Docs/Design/UnrealExchange 10.6절
// 5–8번). UnrealExchange 모듈 안에서만 쓴다.
namespace rocks::exchange_detail {

// 오류가 할당 실패면 그대로, 아니면 진단 code로 실패한다.
Result<void> FailImport(AssetImportContext& context, AssetDiagnosticCode code, ErrorCode error,
                        uint64 detail = 0) noexcept;

// 10.6절 6번 1–3: 문서(고정 역할 asset)를 읽고 클래스와 옵션 objectPath를 대조한다. 성공하면
// asset이 문서를 가지고 options가 문맥의 옵션을 가리킨다. 실패(context.Fail): 문서 없음
// MissingSource / NotFound, 문서 읽기 CorruptBundle 또는 플러그인 error 진단의 코드 / 그 오류,
// 클래스가 expected가 아님 InvalidSource / InvalidArgument, objectPath 불일치 InvalidImportOption /
// InvalidArgument.
Result<void> ReadImportDocument(AssetImportContext& context, ExchangeClass expected,
                                ExchangeAsset& asset,
                                const UnrealExchangeImportOptions*& options) noexcept;

// 10.6절 6번 4·5: 문서 blob 참조마다 역할 `blob:<hex>` 원본 byte를 찾고 검사한다(out[i] =
// asset.blobs[i]의 byte). 실패: 원본 없음 MissingSource / NotFound(detail = blob 번호), 쓰지 않는
// blob 원본 InvalidImportOption / InvalidArgument(detail = 원본 번호), 검사 CorruptBundle / 그
// 오류(detail = blob 번호).
Result<void> CollectImportBlobs(AssetImportContext& context, const ExchangeAsset& asset,
                                Array<Span<const uint8>>& out) noexcept;

// 10.6절 7번: ObjectPath, FormerPaths = 옵션 ∪ 옛 FormerPaths ∪ 옛 ObjectPath(지금과 다르면).
Result<void> AddExchangeTags(AssetImportContext& context,
                             const UnrealExchangeImportOptions& options) noexcept;

// 10.6절 8번: asset.settings를 rows로 번역해(TranslateExchangeSettings) output에
// ImportJson·게시하고 번역 경고를 context.Warn으로 남긴다(텍스처·물리 재질). 참조 텍스트는
// options.references의 AssetId로 열어 Hard로 건다. 실패: 번역의 CorruptData와 진단을 남긴
// ImportJson 거부는 덤프 내용이라 InvalidSource / CorruptData, 행 표 결함·writer·Publish 오류와
// 할당 실패는 진단 없이 그 오류다.
Result<void> ApplyExchangeSettings(AssetImportContext& context, const ExchangeAsset& asset,
                                   const UnrealExchangeImportOptions& options,
                                   Span<const ExchangeSettingRow> rows, ObjectHandle output,
                                   Allocator& allocator) noexcept;

// output의 참조 필드 field 하나를 objectPath 대상에 Hard로 건다(19.3절): {field: objectPath}를
// ImportJson하고 게시한다(참조는 ApplyExchangeSettings와 같은 resolver — options.references의
// AssetId). objectPath가 비었거나(UE null) references에 없으면 필드를 비운다(재임포트가 옛 참조를
// 남기지 않게 — 누락 진단은 계획이 냈다). 실패: 대상 클래스가 필드 타입이 아님 등 ImportJson 거부
// InvalidSource / CorruptData, 그 밖은 진단 없이 그 오류다.
Result<void> ImportReferenceField(AssetImportContext& context,
                                  const UnrealExchangeImportOptions& options, ObjectHandle output,
                                  StringView field, StringView objectPath,
                                  Allocator& allocator) noexcept;

// 변환 실패를 진단으로 옮긴다: code가 None이면(행 표 결함·할당 실패 등) 진단 없이 error,
// 아니면 context.Fail(code, error, detail)이다.
Result<void> FailTranslation(AssetImportContext& context, AssetDiagnosticCode code, ErrorCode error,
                             uint64 detail) noexcept;

// 변환 경고를 context.Warn(code, detail)으로 남긴다.
Result<void> ForwardSettingWarnings(AssetImportContext& context,
                                    Span<const ExchangeSettingWarning> warnings) noexcept;

// text(Rocks 리플렉션 JSON 객체 하나 — 참조는 UE objectPath 텍스트)를 output에 ImportJson하고
// 게시한다. 참조는 options.references의 AssetId로 열어 Hard로 건다. 진단을 남긴 거부는
// InvalidSource / CorruptData, 그 밖은 진단 없이 그 오류다.
Result<void> ImportExchangeJson(AssetImportContext& context,
                                const UnrealExchangeImportOptions& options, StringView text,
                                ObjectHandle output, Allocator& allocator) noexcept;

// 머티리얼·함수 그래프의 스키마 진단이다(8.7절 14번 UX4b1b2 3 — MaterialCook 파일 임포터와 같다):
// 오류가 있으면 InvalidSource / InvalidArgument(detail = 첫 오류의 진단 코드), 경고는
// MaterialTranslationWarning(detail = 진단 코드), info는 남기지 않는다. graph.domain의 schema가
// registry에 없으면 InvalidSource / InvalidArgument다.
Result<void> ValidateMaterialGraphSchema(AssetImportContext& context,
                                         const nodegraph::NodeTypeRegistry& registry,
                                         const nodegraph::GraphDocument& graph) noexcept;

} // namespace rocks::exchange_detail
