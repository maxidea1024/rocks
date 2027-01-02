#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks {

class ScriptAssetBridge;
class ScriptInputBridge;
class ScriptRenderingBridge;

// 플러그인 모듈이 Sparks에 host 정의 함수를 넣는 bridge의 기반이다(Docs/Design/ScriptRuntime/
// 59-PluginBridges.ko.md). ScriptProgramHost가 session마다 하나씩 만들어 session보다 오래 갖는다.
// 여러 session이 한꺼번에 열릴 수 있으므로(게임, 편집 World, 쿠킹) session의 상태는 전역이 아니라
// 이 객체에 둔다.
class ROCKS_SCRIPTGAME_API ScriptSessionBridge {
public:
    ScriptSessionBridge() noexcept = default;
    virtual ~ScriptSessionBridge();
    ScriptSessionBridge(const ScriptSessionBridge&) = delete;
    ScriptSessionBridge& operator=(const ScriptSessionBridge&) = delete;

    // session에 넣을 확장이다. context는 이 객체다. 이름은 다른 확장과 겹치지 않아야 한다.
    virtual ScriptSessionExtension Extension() noexcept = 0;
};

// 플러그인 bridge가 쓸 수 있는 엔진 bridge들이다. 모두 같은 session의 것이고 플러그인 bridge보다
// 먼저 install되며 오래 산다. 늘 있다(null이 아니다).
struct ScriptEngineBridges {
    // 에셋 인자를 AssetId로 바꿀 때 쓴다.
    ScriptAssetBridge* assets = nullptr;
    ScriptInputBridge* input = nullptr;
    // `RenderTarget`과 `DynamicMaterial` 인자를 읽거나(TargetOf·MaterialOf) 돌려줄 때(HoldTarget)
    // 쓴다.
    ScriptRenderingBridge* rendering = nullptr;
};

// bridge 하나를 만드는 함수다. 실패하면 그 session을 여는 일이 실패한다. engine의 포인터는 만든
// bridge가 사는 동안 유효하다.
using ScriptSessionBridgeCreate = Result<UniquePtr<ScriptSessionBridge>> (*)(
    Allocator& allocator, const ScriptEngineBridges& engine) noexcept;

// 적재된 모듈이 내놓는 bridge 목록이다. ScriptGame 모듈의 Startup이 만들어 호스트 서비스로 올리고,
// 다른 모듈은 자기 Startup에서 ScriptBridgeOffer로 올리고 Shutdown에서 내린다.
// ScriptProgramHost를 여는 쪽이 ScriptProgramBridges::catalog로 넘기면, host는 엔진 bridge 뒤에 이
// 목록의 것을 올린 순서(모듈 시작 순서)로 만들어 넣는다.
//
// 계약:
// - 올린 뒤에 여는 host에만 들어간다. 이미 연 host는 바뀌지 않는다.
// - 이 목록으로 연 host를 모두 닫고 없앤 뒤에 내린다(bridge의 코드가 그 모듈에 있다). 엔진 묶음의
//   모듈은 엔진 Subsystem과 편집기 셸이 끝난 뒤에 내려가므로 지켜진다.
// - 스레드: 모듈 로더 스레드(게임 스레드) 전용이다(내부 동기화 없음).
class ROCKS_SCRIPTGAME_API ScriptBridgeCatalog final {
public:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : owner(allocator) {
        }

        // 진단에 적는 모듈 이름이다.
        String owner;
        ScriptSessionBridgeCreate create = nullptr;
    };

    // allocator는 목록용이며 이 객체보다 오래 살아야 한다.
    explicit ScriptBridgeCatalog(Allocator& allocator) noexcept;
    // 남은 등록은 모듈마다 Warning이다.
    ~ScriptBridgeCatalog();
    ScriptBridgeCatalog(const ScriptBridgeCatalog&) = delete;
    ScriptBridgeCatalog& operator=(const ScriptBridgeCatalog&) = delete;

    // owner 모듈의 bridge를 올린다. 모듈 하나가 하나를 올린다. 오류(Error 로그, 아무것도 바꾸지
    // 않는다): 빈 owner나 null create InvalidArgument, 같은 owner AlreadyExists, 할당 실패.
    Result<void> Add(StringView owner, ScriptSessionBridgeCreate create) noexcept;

    // owner의 bridge를 내린다. 없으면 Warning이다.
    void Remove(StringView owner) noexcept;

    // 올린 순서의 목록이다. 다음 Add나 Remove까지 유효하다.
    Span<const Entry> Entries() const noexcept {
        return entries_.View();
    }

private:
    Allocator& allocator_;
    Array<Entry> entries_;
};

// 모듈 수명 객체가 자기 bridge를 올리고 내리는 도우미다(소멸자도 내린다).
//
// 사용 예(플러그인 모듈 — Build.cs가 ScriptGame에 의존한다):
//   Result<UniquePtr<ScriptSessionBridge>> MakeCanvasBridge(
//       Allocator& allocator, const ScriptEngineBridges& engine) noexcept {
//       using Out = Result<UniquePtr<ScriptSessionBridge>>;
//       auto made = UniquePtr<CanvasBridge>::TryMake(allocator, *engine.rendering);
//       return made ? Out::Success(UniquePtr<ScriptSessionBridge>(Move(made.Value())))
//                   : Out::Failure(made.Error());
//   }
//
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       return offer_.Offer(context.Services().Find<ScriptBridgeCatalog>(), "ScreenCanvasScript",
//                           &MakeCanvasBridge);
//   }
//   void Shutdown() noexcept override { offer_.Withdraw(); }
//   ScriptBridgeOffer offer_;
class ROCKS_SCRIPTGAME_API ScriptBridgeOffer final {
public:
    ScriptBridgeOffer() noexcept = default;
    ~ScriptBridgeOffer();
    ScriptBridgeOffer(const ScriptBridgeOffer&) = delete;
    ScriptBridgeOffer& operator=(const ScriptBridgeOffer&) = delete;

    // owner는 정적 수명의 모듈 이름이다. 오류: catalog가 null이면 Error 로그와
    // NotFound(ScriptGame에 의존하지 않는 모듈), 이미 올렸으면 InvalidArgument, 그 밖은
    // ScriptBridgeCatalog::Add와 같다.
    Result<void> Offer(ScriptBridgeCatalog* catalog, StringView owner,
                       ScriptSessionBridgeCreate create) noexcept;

    // 올린 것을 내린다(올리지 않았으면 아무 일도 하지 않는다).
    void Withdraw() noexcept;

private:
    ScriptBridgeCatalog* catalog_ = nullptr;
    StringView owner_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::ScriptBridgeCatalog, ROCKS_SCRIPTGAME_API)
