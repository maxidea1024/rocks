#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <Object/AssetId.h>
#include <TerrainEditor/Grass/TerrainEditorGrassMaterials.h>
#include <TerrainEditor/Grass/TerrainEditorGrassTypes.h>
#include <TerrainEditor/Grass/TerrainGrassBuildSummary.h>
#include <TerrainEditor/TerrainEditorBrushImages.h>
#include <TerrainEditor/TerrainEditorCollisionSource.h>
#include <TerrainEditor/TerrainEditorHoleMasks.h>
#include <TerrainEditor/TerrainEditorHoleMaterials.h>
#include <TerrainEditor/TerrainEditorLayerColors.h>
#include <TerrainEditor/TerrainEditorLayerHardness.h>
#include <TerrainEditor/TerrainEditorPaintLayers.h>
#include <TerrainEditor/TerrainEditorPatchImages.h>
#include <TerrainEditor/TerrainEditorSplineMeshes.h>
#include <TerrainEditor/TerrainEditorSplineModulation.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Spline/TerrainSplineWorldMeshBoxes.h>

namespace rocks {

class ObjectRegistry;
class TerrainEditorHoleCheck;
class TerrainEditorMerge;
class TerrainEditorSplineMeshUpdate;
class TerrainGrassBuilder;
class TerrainGrassMapRenderer;
class TerrainGrassProgress;
class TerrainBrushScripts;
class TerrainSceneBrushRenderer;
class TerrainWorldDisplay;
class World;

namespace editor {
class EditorWorldServices;
class TransactionHistory;
} // namespace editor

// 지형 병합 편집 World 서비스다(Docs/Design/Terrain 5.7절 TN2d4c3 — UE ULandscapeSubsystem이
// 편집 World마다 TickLayers를 돌리고 layer info 변경을 구독하는 자리). 편집 World가 열리면
// 처리기(TerrainEditorMerge)를 만들어 달고(달자마자 재저장 목록을 dirty로 둔다 — TN2d5), 셸
// 프레임마다 그 Tick을, 에셋 패키지 변경 알림마다 layer info·물리 재질 변경 예약을, 레벨 저장
// 직전마다 저장 전 처리(ProcessBeforeSave — TN2d5)를 부르며, World를 놓기 전에 뗀다. 칠 layer
// 소스(TerrainEditorPaintLayers)와 충돌 값 소스(TerrainEditorCollisionSource — 4.6절 5 TN3c1)는
// 등록할 같은 서비스 목록으로 만든다. spline 감쇠 변조(TerrainEditorSplineModulation — 8.12.3절)도
// 같고, 레벨을 열거나 그 텍스처나 콘솔 변수가 바뀌면 모든 지형의 spline layer를 다시 만들게 한다.
// 병합 뒤에는 spline이 놓는 메시를 맞춘다(TerrainEditorSplineMeshUpdate — 8.13.6절).
// 처리기 Tick 뒤에는 구멍이 보이지 않는 지형을 찾고
// (TerrainEditorHoleCheck — 14.7.4절), 새로 생겼으면 SetOnInvisibleHoles의 콜백을 부른다. 그다음
// 편집 표시(TerrainWorldDisplay — 7.8절)에 보기 모드 콘솔 변수를 넘기고 바뀐 것을 장면에 보낸다.
// 마지막으로 낡은 grass map을 다시 만든다(TerrainGrassBuilder — 6.8.2절). 그리는 쪽은
// SetGrassRenderer로 받고, 레벨을 저장하기 직전에 남은 것을 끝낸다(자동 저장 사본은 빼고). 메뉴와
// 명령은 BuildGrassMaps로 끝까지 만든다. World가 보이는 grass 종류는 열린 에셋의 저장하지 않은
// 값이다(TerrainEditorGrassTypes — 6.8.4절).
//
// 모듈(TerrainEditorModule)은 이것 하나를 쥐고 셸의 목록에 등록만 한다 — 시험은 셸 없이 목록에
// 직접 등록한다.
//
// 사용 예(기능 모듈 Startup·Shutdown):
//   auto made = UniquePtr<TerrainEditorWorldService>::TryMake(allocator, shell->WorldServices());
//   if (!made) { return Result<void>::Failure(made.Error()); }
//   service_ = Move(made.Value());
//   auto token = service_->Register(context.Lease());
//   if (!token) { return Result<void>::Failure(token.Error()); }   // 열린 World의 Attach 실패 포함
//   token_ = Move(token.Value());
//   ...
//   token_.Reset();     // Shutdown — 열린 World의 처리기를 뗀다
//   service_.Reset();
//
// 수명: 서비스 목록을 빌린다. 등록 토큰을 이 객체보다 먼저 놓는다(놓으면 열린 World의 ended가 불려
// 처리기 테이블이 빈다) — 소멸 때 처리기가 남았으면 Fatal이다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorWorldService final {
public:
    // 서비스 목록에 등록하는 이름이다(로그용).
    static constexpr StringView ServiceName = "TerrainMerge";

    explicit TerrainEditorWorldService(editor::EditorWorldServices& services) noexcept;
    ~TerrainEditorWorldService();

    TerrainEditorWorldService(const TerrainEditorWorldService&) = delete;
    TerrainEditorWorldService& operator=(const TerrainEditorWorldService&) = delete;

    // 생성자가 받은 목록에 이 객체를 서비스로 등록한다(lease는 등록한 모듈의 코드 lease — 시험은
    // 빈 lease). 편집 World가 열려 있으면 그 자리에서 처리기를 만들어 단다. 오류는
    // 기본 파일 형식을 더하는 할당 실패와 EditorWorldServices::Add의 오류다(같은 World의 처리기가
    // 이미 있음 InvalidArgument — 같은 객체를 두 번 등록한 경우, 처리기 Attach의 오류, 서비스 콜백
    // 안 Busy, 할당 실패).
    Result<editor::EditorWorldServiceToken> Register(ModuleLease lease) noexcept;

    // 열려 있는 편집 World와 그 undo 기록이다. 없으면 둘 다 null이다.
    struct OpenWorld {
        World* world = nullptr;
        editor::TransactionHistory* history = nullptr;
    };

    // registry가 편집 World의 것이면 그 World다. Inspector처럼 객체만 아는 쪽이 쓴다. 포인터는 그
    // World의 ended까지 유효하다.
    //
    // 사용 예:
    //   if (const auto open = service.FindOpenWorld(layout.Registry()); open.world != nullptr) {
    //       editor::TransactionScope scope(*open.history, "Change Property Override");
    //   }
    OpenWorld FindOpenWorld(const ObjectRegistry& registry) const noexcept;

    // world의 처리기다(없으면 nullptr — 시험과 저장 전 처리가 쓴다). 포인터는 그 World의
    // ended(레벨 닫기·토큰 놓기)까지 유효하다.
    TerrainEditorMerge* Find(const World& world) noexcept;

    // world의 spline 메시 갱신이다(없으면 nullptr). 포인터 수명은 Find와 같다.
    TerrainEditorSplineMeshUpdate* FindSplineMeshUpdate(const World& world) noexcept;

    // world의 구멍 검사다(없으면 nullptr). 포인터 수명은 Find와 같다.
    TerrainEditorHoleCheck* FindHoleCheck(const World& world) noexcept;

    // world의 편집 표시다(없으면 nullptr). 편집 모드가 선택과 붓을 넘긴다. 보기 모드는 콘솔 변수
    // terrain.debug_view_mode를 따르므로 여기서 바꾸지 않는다. 포인터 수명은 Find와 같다.
    TerrainWorldDisplay* FindDisplay(const World& world) noexcept;

    // world의 grass map 만들기다(없으면 nullptr). 포인터 수명은 Find와 같다.
    TerrainGrassBuilder* FindGrassBuilder(const World& world) noexcept;

    // world의 남은 병합을 끝내고 낡은 grass map을 모두 만든 뒤, 저장하지 않은 새 map이 있으면
    // 레벨을 dirty로 만든다(6.8.5절 — UE ULandscapeSubsystem::BuildGrassMaps). 진행 창을 띄우고
    // 취소할 수 있다. 편집 중이거나 world가 열린 편집 World가 아니면 아무것도 만들지 않는다. 서비스
    // 콜백 밖에서 부른다.
    //
    // 사용 예:
    //   const TerrainGrassBuildSummary built = service.BuildGrassMaps(world);
    //   if (built.unsaved != 0) { ... 레벨을 저장한다 ... }
    TerrainGrassBuildSummary BuildGrassMaps(World& world) noexcept;

    // grass map을 그리는 쪽을 정한다. 열린 World와 다음에 여는 World가 모두 쓴다. null이면 낡은
    // map을 그대로 둔다. renderer는 다른 것으로 바꾸거나 이 객체가 끝날 때까지 살아 있어야 한다.
    //
    // 사용 예:
    //   service->SetGrassRenderer(&renderer_);
    //   ...
    //   service->SetGrassRenderer(nullptr);   // renderer_를 부수기 전
    void SetGrassRenderer(TerrainGrassMapRenderer* renderer) noexcept;

    // world의 표시가 보기 모드 콘솔 변수를 따르는지다. 렌더 연결이 있는 World만 따른다
    // (TerrainWorldSubsystem::IsTickable과 같은 까닭 — 그리지 않는 World에는 설정 문맥이 없을 수
    // 있다).
    static bool FollowsViewMode(const World& world) noexcept;

    // 보기 모드가 바뀌어 화면을 다시 그려야 할 때 부를 콜백이다. 콘솔, 메뉴, 편집 모드 어디에서
    // 바꿔도 부른다. 규칙은 SetOnInvisibleHoles와 같다.
    void SetOnViewModeChanged(Delegate<void()>&& callback) noexcept {
        onViewModeChanged_ = Move(callback);
    }

    // 스크립트 brush의 상태가 바뀌었거나(TerrainEditorBrushes::StatusSerial) 도는 단이 오래 걸리기
    // 시작했을 때 부를 콜백이다. 레벨이 그대로여도 부른다. 규칙은 SetOnInvisibleHoles와 같다.
    void SetOnBrushStatusChanged(Delegate<void()>&& callback) noexcept {
        onBrushStatusChanged_ = Move(callback);
    }

    // 칠한 구멍이 보이지 않는 component가 새로 생겼을 때 부를 콜백이다(사용자에게 알린다). 다시
    // 주면 바꾸고, 빈 것을 주면 부르지 않는다. 콜백 안에서 이 객체를 바꾸지 않는다.
    //
    // 사용 예:
    //   service->SetOnInvisibleHoles(
    //       Delegate<void()>::CreateLambda([this]() noexcept { notice_->Show(); }));
    void SetOnInvisibleHoles(Delegate<void()>&& callback) noexcept {
        onInvisibleHoles_ = Move(callback);
    }

    // 처리기 수다(목록은 한 번에 World 하나만 열므로 0 또는 1이다).
    usize Count() const noexcept {
        return entries_.Size();
    }

    // 칠 layer 소스다(처리기가 빌린다).
    TerrainEditorPaintLayers& PaintLayers() noexcept {
        return paintLayers_;
    }

    // 지형 파일 형식들이다(7.9.5절). Register가 기본 형식을 더한다. 편집 모드의 가져오기가 쓴다.
    TerrainFileFormatRegistry& FileFormats() noexcept {
        return fileFormats_;
    }

    // material(머티리얼 패키지)이 쓰는 칠 layer의 이름을 names의 이름으로 out에 담는다(7.9.6절).
    // 저장하지 않은 편집도 보인다. 오류(out은 빈다): 패키지를 열지 못한 오류, 머티리얼이 아니면
    // InvalidArgument, CollectTerrainMaterialLayers의 그 밖의 오류. 서비스 목록이 에셋을 열 수 있는
    // 자리에서 부른다.
    Result<void> CollectMaterialLayers(const AssetId& material, NamePool& names,
                                       Array<Name>& out) noexcept;

    // 에셋 패키지가 바뀔 때마다 달라지는 번호다. 에셋에서 읽은 값을 적어 둔 쪽이 다시 읽을 때를
    // 안다.
    uint64 PackagesRevision() const noexcept {
        return packagesRevision_;
    }

    // 칠 layer의 표시 색이다. Layer Usage 보기와 Target Layers 목록이 쓴다.
    TerrainEditorLayerColors& LayerColors() noexcept {
        return layerColors_;
    }

    // Alpha와 Pattern 붓의 그림이다(8.9.4절). 편집 모드가 쓴다.
    TerrainEditorBrushImages& BrushImages() noexcept {
        return brushImages_;
    }

    // 텍스처 패치가 읽는 텍스처다(15.5절). 셸이 render target을 잇는다.
    TerrainEditorPatchImages& PatchImages() noexcept {
        return patchImages_;
    }

    // spline 점 메시의 socket을 읽는 곳이다(8.13.3절).
    TerrainSplineMeshSource& SplineMeshes() noexcept {
        return splineMeshes_;
    }

    // Visibility 도구가 구멍을 낼 수 있는 component인지 묻는 곳이다(8.9.6절). 편집 모드가 쓴다.
    TerrainEditorHoleMasks& HoleMasks() noexcept {
        return holeMasks_;
    }

    // Erosion 도구가 묻는 칠 layer의 단단함이다(8.9.5절). 편집 모드가 쓴다.
    TerrainEditorLayerHardness& LayerHardness() noexcept {
        return layerHardness_;
    }

    // 충돌 값 소스다(처리기가 빌린다).
    TerrainEditorCollisionSource& Collision() noexcept {
        return collision_;
    }

private:
    struct Entry {
        World* world = nullptr;
        editor::TransactionHistory* history = nullptr;
        // merge가 빌리므로 먼저 둔다.
        UniquePtr<TerrainSceneBrushRenderer> brushRenderer;
        UniquePtr<TerrainBrushScripts> brushScripts;
        UniquePtr<TerrainEditorMerge> merge;
        // splineMeshes가 빌리므로 먼저 두어 나중에 부순다.
        UniquePtr<TerrainSplineWorldMeshBoxes> splineMeshBoxes;
        UniquePtr<TerrainEditorSplineMeshUpdate> splineMeshes;
        UniquePtr<TerrainEditorHoleCheck> holes;
        UniquePtr<TerrainWorldDisplay> display;
        UniquePtr<TerrainGrassBuilder> grass;
        UniquePtr<TerrainGrassProgress> grassProgress;
        // 마지막으로 본 콘솔 명령 terrain.grass.map.rebuild의 횟수다.
        uint32 grassRebuilds = 0;
        // 마지막 Ticked의 시각이다(ns). 0이면 지난 시간을 모른다.
        uint64 tickedAt = 0;
        // 마지막으로 알린 스크립트 brush의 상태다.
        uint64 brushStatus = 0;
        bool isBrushSlow = false;
    };

    // 서비스 콜백이다(context는 이 객체).
    static Result<void> Started(void* context, World& world,
                                editor::TransactionHistory& history) noexcept;
    static void Ended(void* context, World& world) noexcept;
    static void Saving(void* context, World& world, AssetId level, bool copy) noexcept;
    static void PackagesChanged(void* context, World& world, Span<const AssetId> packages) noexcept;
    static void Ticked(void* context, World& world) noexcept;
    // Tryout 동안 grass map 만들기의 프레임 요구와 배경 작업 표시를 거두고, 도는 스크립트 brush를
    // 버린다.
    static void Suspended(void* context, World& world) noexcept;

    // 스크립트 brush의 프레임 일이다. 병합보다 먼저 부른다.
    static void TickBrushes(Entry& entry) noexcept;
    // 스크립트 brush의 상태가 앞 프레임과 달라졌는지다.
    static bool TakeBrushStatus(Entry& entry) noexcept;

    // 낡은 grass map을 조금 만들고 상태 표시줄의 작업을 맞춘다.
    void TickGrass(World& world, Entry& entry) noexcept;
    // 병합에서 패치가 빠진 레벨을 경로로 알린다(15.7절).
    void ReportMissingPatchLevels(TerrainEditorMerge& merge) noexcept;
    // world의 모든 지형에 spline layer 갱신을 요청한다. 다음 Tick이 처리한다.
    static void RequestSplineUpdates(World& world) noexcept;
    // world의 텍스처 패치가 이 서비스의 텍스처를 읽게 하거나, 읽지 않게 한다.
    void UsePatchImages(World& world, bool isUsed) noexcept;

    // world 항목의 index다(없으면 Count()).
    usize IndexOf(const World& world) const noexcept;

    editor::EditorWorldServices& services_;
    TerrainEditorPaintLayers paintLayers_;
    TerrainEditorCollisionSource collision_;
    TerrainEditorHoleMaterials holeMaterials_;
    TerrainEditorLayerColors layerColors_;
    TerrainEditorLayerHardness layerHardness_;
    TerrainEditorBrushImages brushImages_;
    TerrainEditorSplineModulation splineModulation_;
    TerrainEditorPatchImages patchImages_;
    TerrainEditorSplineMeshes splineMeshes_;
    TerrainEditorHoleMasks holeMasks_;
    TerrainEditorGrassMaterials grassMaterials_;
    TerrainEditorGrassTypes grassTypes_;
    TerrainGrassMapRenderer* grassRenderer_ = nullptr;
    TerrainFileFormatRegistry fileFormats_;
    Array<Entry> entries_;
    uint64 packagesRevision_ = 0;
    Delegate<void()> onInvisibleHoles_;
    Delegate<void()> onViewModeChanged_;
    Delegate<void()> onBrushStatusChanged_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
