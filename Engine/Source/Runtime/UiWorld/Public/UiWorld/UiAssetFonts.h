#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Font/FontAssetProvider.h>
#include <Font/ResolvedFontSpec.h>
#include <Object/AssetId.h>
#include <UiFramework/Assets/UiFontSource.h>

namespace rocks::ui {

// 글꼴 에셋(Font)을 읽어 FontText에 주는 소스다(Docs/Design/UiToolkit 53.21.6절). AssetManager
// 하나에 하나를 둔다. 렌더러와 렌더 캐시가 필요 없어 UiAssetBrushes와 따로다.
//
// - 이미 메모리에 있는 글꼴은 Acquire에서 바로 준비된다. 아니면 비동기로 읽고, 읽은 것은 다음
//   Update부터 보인다.
// - 에디터에서 글꼴이나 그 face를 다시 저장하면 새 판을 읽는다. 준비될 때까지 앞 판을 준다.
// - 에셋 언어가 바뀌면 그 언어의 글꼴을 읽는다. face에만 언어별 판이 있는 글꼴은 다시 읽힐 때
//   바뀐다.
// - 읽지 못하면 Failed이고 Warning을 남긴다. 앞 판이 있으면 앞 판을 계속 준다. Font가 아닌 에셋의
//   키도 Failed다.
//
// 사용 예(게임 lane):
//   UiAssetFonts fonts(allocator, assets);
//   auto id = fontText.AddFontSource(fonts);
//   ... 프레임마다 ...
//   (void)assets.Pump();
//   const bool loading = fonts.Update();       // 참이면 아직 읽는 글꼴이 있다
//   (void)fontText.BeginFrame();               // 바뀐 글꼴이 여기서 반영된다
//   ... 종료 ...
//   fontText.RemoveFontSource(id.Value());     // 이 글꼴을 쓰는 화면을 없앤 뒤
//   fonts.Shutdown();
//   (void)assets.Shutdown();
//
// 수명: assets보다 먼저 Shutdown하거나 부순다. 스레드: assets의 소유 스레드(게임 스레드) 전용이다.
class ROCKS_UIWORLD_API UiAssetFonts final : public UiFontSource {
public:
    UiAssetFonts(Allocator& allocator, AssetManager& assets) noexcept;
    // Shutdown을 부른다.
    ~UiAssetFonts() noexcept override;

    // 오류: Shutdown 뒤 Destroyed, 할당 실패 OutOfMemory.
    Result<void> Acquire(UiAssetKey key) noexcept override;
    void Release(UiAssetKey key) noexcept override;
    UiFontState Find(UiAssetKey key) const noexcept override;
    uint64 Revision() const noexcept override {
        return revision_;
    }

    // 끝난 읽기를 반영하고 새 판과 언어가 바뀐 글꼴을 요청한다. 에셋을 Pump한 뒤, 글꼴을 쓰는
    // FontText의 BeginFrame 전에 프레임마다 부른다. 바뀐 것이 있으면 Revision이 한 번 오른다.
    // IsLoading을 돌려준다.
    bool Update() noexcept;

    // 아직 읽거나 다음 Update가 반영할 글꼴이 있는지다. 호스트가 유휴 대기를 줄이거나 캡처를
    // 미루는 데 쓴다. Shutdown 뒤에는 거짓이다.
    bool IsLoading() const noexcept;

    // 읽기를 취소하고 글꼴과 열린 글꼴 파일을 모두 놓는다. 뒤의 Acquire는 Destroyed다. 여러 번
    // 불러도 된다.
    void Shutdown() noexcept;

    // 쓰는 이가 있는 글꼴 수다(읽는 중과 실패한 것 포함 — 시험·진단).
    usize FontCount() const noexcept {
        return records_.Count();
    }

private:
    // 읽기 하나의 결과다. 준비 callback과 나눠 쥐므로 읽기를 버리거나 이 객체가 사라진 뒤의 늦은
    // 통지도 안전하다.
    struct Load {
        AssetLease lease;
        ErrorCode error = ErrorCode::None;
        bool done = false;
    };

    struct Record {
        uint32 users = 0;
        UiAssetStatus status = UiAssetStatus::Loading;
        uint64 version = 0;
        UniquePtr<ResolvedFontSpec> spec;
        // 새 판이 나올 수 있는 AssetManager에서만 쥔다(AssetManager::CanRefreshAssets).
        AssetLease lease;
        // 마지막으로 읽기 시작한 에셋이다(언어별 판이면 그 판). 비면 다음 Update가 다시 요청한다.
        AssetId asset{};
        AssetVersionWatch watch;
        LoadTicket ticket;
        // 진행 중인 읽기다.
        SharedPtr<Load> load;
        // 마지막 읽기가 실패했다.
        bool failed = false;
    };

    bool NeedsLoad(const Guid& key, const Record& record) const noexcept;
    // 앞의 읽기를 버리고 새로 요청한다.
    Result<void> StartLoad(const Guid& key, Record& record) noexcept;
    // lease의 글꼴을 record의 새 판으로 삼는다. 실패하면 record는 그대로다.
    Result<void> Adopt(Record& record, AssetLease& lease) noexcept;
    // 읽지 못한 것을 적고 알린다. 보이는 상태가 바뀌었으면 참이다.
    bool Fail(const Guid& key, Record& record, ErrorCode error) noexcept;
    bool UpdateRecord(const Guid& key, Record& record) noexcept;

    Allocator& allocator_;
    AssetManager& assets_;
    FontAssetProvider provider_;
    HashMap<Guid, Record> records_;
    uint64 revision_ = 0;
    // 모든 글꼴이 함께 쓰는 판 번호다. 놓았다가 다시 쓰는 글꼴도 앞의 번호를 다시 받지 않는다.
    uint64 lastVersion_ = 0;
    bool shutDown_ = false;
};

} // namespace rocks::ui
