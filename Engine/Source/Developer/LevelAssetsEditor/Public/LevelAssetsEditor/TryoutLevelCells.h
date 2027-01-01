#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssets/WorldLayerType.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <World/Streaming/StreamingGrid.h>
#include <World/World.h>

// Tryout 레벨을 쿠킹과 같은 규칙으로 셀로 나눈다(Docs/Design/WorldStreaming 4.12절). 셀 본문은
// 나눌 때 모두 떠 두므로 Tryout 중의 편집이 섞이지 않는다.
namespace rocks {

class EditorPackageSet;
class AssetTypeHookTable;

// 나눈 셀이다. 셀 번호는 records의 자리다.
struct TryoutLevelCells {
    explicit TryoutLevelCells(Allocator& allocator) noexcept
        : records(allocator), bodies(allocator), layerTypes(allocator), nativeNodes(allocator),
          navigation(allocator), hlodGrids(allocator) {
    }

    // 셀 표다. 본문 자리(body)와 에셋 목록은 비어 있다. Tryout은 본문을 bodies에서 읽고, 에셋은 주
    // 본문처럼 편입한 객체가 스스로 읽는다.
    Array<StreamingCellRecord> records;
    // 셀마다의 Cooked 본문이다.
    Array<Array<uint8>> bodies;
    // WorldStreamingSettings::layers와 같은 순서의 층 종류다.
    Array<WorldLayerType> layerTypes;
    // 셀마다의 TryoutLevelBody::nativeNodes 번호다.
    Array<Array<uint32>> nativeNodes;
    // 셀마다의 navigation 데이터다(NavLevelDataKind::Cell). 비면 셀에 tile이 없다.
    Array<Array<uint8>> navigation;
    // HLOD 셀의 격자다. 번호는 레벨 설정의 격자 뒤에 이어진다(LevelAsset::hlodStreamingGrids).
    Array<StreamingGrid> hlodGrids;
};

// EncodeLevelForTryout으로 뜬 body에 셀로 나눌 값을 더한다. EncodeLevelForTryout 바로 뒤에, 편집
// World를 바꾸지 않고 부른다. 스트리밍을 켜지 않은 레벨이나 주 Level이 아닌 레벨이면 아무것도
// 더하지 않고 성공한다. 부르지 않으면 레벨을 나누지 않는다.
//
// hooks는 packages와 같은 편집기의 표이고 Tryout이 끝날 때까지 산다. 층 에셋은 packages에서 연다
// (저장하지 않은 편집도 보인다). 색인에 없는 층은 쿠킹처럼 없는 층으로 다루고 Warning을 남긴다.
//
// navigation 데이터는 편집 World의 navmesh에서 내보낸다. 이 세션에서 navmesh를 짓지 않았으면 레벨
// 에셋에 저장된 것을 쓴다. 읽지 못하면 Warning을 남기고 데이터 없이 이어 간다
// (Docs/Design/Navigation 8.2절 ND70).
//
// 레벨에 구운 HLOD가 있으면 마지막으로 구운 결과를 packages에서 읽어 함께 뜬다(Docs/Design/Hlod
// 7.8절). 굽지 않았거나 낡았으면 나눌 때 한 줄로 알리고, 읽거나 나눌 수 없으면 Warning을 남기고
// HLOD 없이 이어 간다.
//
// 나누는 레벨에 Embedded 레벨 인스턴스가 있으면 안쪽 레벨을 body의 본문과 native 데이터에 굽는다
// (Docs/Design/WorldStreaming 3.8절 11). 안쪽 레벨은 packages의 레벨 에셋, 곧 마지막으로 저장한
// 상태다. 이때 본문의 EditorOnly 객체도 여기서 빠지므로, 그 뒤 준비의 report는 세지 않는다.
//
// 오류(Error 로그): 월드 층이 아닌 에셋을 층으로 씀 TypeMismatch, 층 에셋 열기 오류, 안쪽 레벨을
// 구울 수 없음(쿠킹과 같은 오류 — 낡은 저장 CorruptData, 고리·강한 참조 InvalidArgument 등), 객체
// 접근 오류, 할당 실패. 실패하면 body.streaming은 비고 본문은 그대로다.
//
// 사용 예:
//   auto encoded = EncodeLevelForTryout(allocator, edit, level, body);
//   if (encoded) {
//       encoded = EncodeLevelStreamingForTryout(allocator, edit, level, hooks, packages, body);
//   }
ROCKS_LEVELASSETSEDITOR_API Result<void>
EncodeLevelStreamingForTryout(Allocator& allocator, World& edit, ObjectHandle level,
                              const AssetTypeHookTable& hooks, EditorPackageSet& packages,
                              TryoutLevelBody& body) noexcept;

// PrepareTryoutLevel처럼 body를 준비하되, 셀로 간 Actor는 빼고 cells에 셀을 채운다. body는
// EncodeLevelStreamingForTryout이 채운 것이어야 한다. report의 Actor·native 수는 주 본문만 센다.
//
// 오류: 나눌 것이 없는 body(streaming.enabled 거짓) InvalidArgument, 쿠킹이 멈출 레벨이면 쿠킹과
// 같은 오류(묶음을 격자에 놓을 수 없음 InvalidArgument — 진단 StreamingCellTooLarge), 나머지는
// PrepareTryoutLevel과 같다. 실패하면 cells는 빈다.
//
// 사용 예:
//   TryoutLevelCells cells(allocator);
//   auto map = PrepareTryoutStreamingLevel(allocator, world, body, cells, report, &code);
//   ... map을 편입한다 ...
//   auto cell = PrepareTryoutCell(allocator, world, body, cells, 0, &code);
ROCKS_LEVELASSETSEDITOR_API Result<PreparedLevel>
PrepareTryoutStreamingLevel(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                            TryoutLevelCells& cells, TryoutLevelAdoption& report,
                            AssetDiagnosticCode* diagnostic) noexcept;

// body에서 셀 본문을 다시 뜬다. Cooked 본문은 클래스가 뜰 때와 다르면 읽을 수 없으므로 스크립트를
// 다시 읽은 뒤에 부른다. 셀 번호와 자리는 그대로다. 오류: PrepareTryoutStreamingLevel의 나누기
// 오류. 실패하면 cells는 그대로다.
ROCKS_LEVELASSETSEDITOR_API Result<void> RefreshTryoutCells(Allocator& allocator, World& tryout,
                                                            const TryoutLevelBody& body,
                                                            TryoutLevelCells& cells) noexcept;

// 셀 cell을 편입 전까지 준비한다(PreparedLevel::StreamingCell()이 cell). native 편집 데이터를 읽지
// 못하면 Error 로그만 남기고 준비는 성공한다. 같은 셀을 여러 번 준비해도 된다. diagnostic은
// nullptr이어도 된다. 오류: 없는 셀 InvalidArgument, 본문 해석·검증 오류, 할당 실패.
ROCKS_LEVELASSETSEDITOR_API Result<PreparedLevel>
PrepareTryoutCell(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                  const TryoutLevelCells& cells, uint32 cell,
                  AssetDiagnosticCode* diagnostic) noexcept;

} // namespace rocks
