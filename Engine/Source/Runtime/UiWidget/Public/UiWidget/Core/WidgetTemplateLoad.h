#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>

namespace rocks::ui {

// 화면 template 하나를 막지 않고 준비한다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.8절). 화면과 거기서 닿는 목록 엔트리·스타일 시트를 비동기로 읽고, 모두
// 오면 WidgetTemplateLibrary::FindOrCompile과 같은 규칙으로 이어 라이브러리 캐시에 남긴다. World
// Tick처럼 LoadBlocking을 쓸 수 없는 자리에서 쓴다.
//
// 콜백은 없다. 쥔 쪽이 매 프레임 Poll을 부르고, 읽기와 Compile은 모두 그 안에서 한다. 놓거나
// Cancel하면 기다림이 끝난다.
//
// 수명: library와 manager는 이 객체보다 오래 살아야 한다. 늦은 로드 알림이 라이브러리의
// allocator에서 잡은 상자를 들고 있으므로, 그 allocator는 이 객체를 놓은 뒤 다음
// AssetManager::Pump(또는 manager 파괴)까지 살아야 한다. 스레드: 게임 스레드
// 전용이다(AssetManager와 같다).
//
// 사용 예:
//   AssetManagerWidgetAssetSource source(manager);
//   WidgetTemplateLibrary library(source, allocator);
//   WidgetTemplateLoad load(library, manager);
//   if (auto started = load.Start(subtitleScreen); !started) { return started; }
//   ...
//   // 프레임마다
//   WidgetCompileDiagnostic why(allocator);
//   if (auto done = load.Poll(&why)) {
//       if (*done) { screen = done->Value()->Instantiate(objects); }
//       else { Log::Error(..., WidgetCompileDiagnosticName(why.code)); }
//   }
class ROCKS_UIWIDGET_API WidgetTemplateLoad {
public:
    WidgetTemplateLoad(WidgetTemplateLibrary& library, AssetManager& manager) noexcept;
    ~WidgetTemplateLoad();

    WidgetTemplateLoad(const WidgetTemplateLoad&) = delete;
    WidgetTemplateLoad& operator=(const WidgetTemplateLoad&) = delete;

    // asset의 준비를 시작한다. 이미 캐시에 있으면 다음 Poll이 바로 돌려준다. 에셋이 없거나 타입이
    // 다른 오류, 로더가 요청을 받지 못한 오류(그 안의 할당 실패 포함)는 Poll의 결과로 온다.
    // priority는 엔트리와 시트에도 쓴다. 오류: 빈 ID InvalidArgument, 준비 중 Busy, 이 객체의 할당
    // 실패 OutOfMemory(시작하지 않은 상태로 돌아간다).
    Result<void> Start(AssetId asset, LoadPriority priority = LoadPriority::Normal) noexcept;

    // 도착한 에셋을 읽고 더 필요한 것을 요청한다. 아직이면 비어 있고, 끝났으면 결과를 한 번
    // 돌려준 뒤 시작 전 상태로 돌아간다. 오류와 diagnostic은 WidgetTemplateLibrary::FindOrCompile과
    // 같다. 준비 중에 라이브러리의 캐시를 버리면(Invalidate) 읽던 것을 버리고 비어 있는 값을 준 뒤,
    // 다음 Poll부터 처음부터 다시 읽는다. 그 사이에 AssetManager::Pump가 돌아야 앞 내용이 놓인다.
    // 다른 곳이 lease를 쥔 에셋은 로더가 쥔 내용 그대로 온다(FindOrCompile도 같다).
    Optional<Result<SharedPtr<const WidgetTemplate>>>
    Poll(WidgetCompileDiagnostic* diagnostic = nullptr) noexcept;

    // 준비 중인지다(Start 성공부터 Poll이 결과를 주거나 Cancel할 때까지).
    bool IsActive() const noexcept;

    // 기다림을 그만둔다. 이미 캐시에 남은 template은 그대로다. 준비 중이 아니면 아무 일도 하지
    // 않는다.
    void Cancel() noexcept;

private:
    using PreparedAsset = WidgetTemplateLibrary::PreparedAsset;

    // 준비 callback이 결과를 두는 상자다. 이 객체가 먼저 사라져도 callback이 함께 쥔다.
    struct Inbox {
        bool closed = false;
        bool arrived = false;
        Result<AssetLease> lease = Result<AssetLease>::Failure(ErrorCode::NotReady);
    };

    // 필요한 에셋 하나다.
    struct Wanted {
        AssetId asset{};
        bool styleSheet = false;

        bool operator==(const Wanted&) const noexcept = default;
    };

    // 기다리는 로드 하나다.
    struct Request {
        Wanted wanted;
        LoadTicket ticket;
        SharedPtr<Inbox> inbox;
    };

    // 화면에서 닿는 에셋을 걸으며 없는 것을 요청한다. 모두 모였으면 참이다. 오류: OutOfMemory.
    Result<bool> RequestMissing() noexcept;
    // 도착한 요청을 prepared_로 옮긴다. 하나라도 옮겼으면 참이다. 오류: OutOfMemory.
    Result<bool> TakeArrived() noexcept;
    Result<void> RequestAsset(const Wanted& wanted) noexcept;
    Result<void> Want(const Wanted& wanted) noexcept;
    // 읽어 둔 것과 기다림을 버린다(준비할 화면은 남긴다).
    void Discard() noexcept;
    PreparedAsset* FindPrepared(const Wanted& wanted) noexcept;
    bool IsRequested(const Wanted& wanted) const noexcept;
    bool IsCached(const Wanted& wanted) const noexcept;

    WidgetTemplateLibrary& library_;
    AssetManager& manager_;
    AssetId root_{};
    LoadPriority priority_ = LoadPriority::Normal;
    // 읽기 시작할 때의 WidgetTemplateLibrary::invalidations_다.
    uint64 invalidations_ = 0;
    // 마지막 걷기에서 닿은 에셋이다(걷기마다 다시 채운다).
    Array<Wanted> wanted_;
    Array<Request> requests_;
    Array<PreparedAsset> prepared_;
};

} // namespace rocks::ui
