#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Font/PrebakedFontMetrics.h>
#include <Font/PrebakedTextLayout.h>
#include <UiCore/PaintList.h>

namespace rocks {

enum class ScreenCanvasFontState : uint8 {
    Loading,
    // 필요할 때 그리는 글꼴이라 UI 글꼴 서비스가 그린다.
    OnDemand,
    Prebaked,
    // 읽지 못했거나 값이 잘못된 글꼴이다. 까닭은 로그에 있다.
    Failed
};

// 화면에 바로 그리는 글자의 글꼴 하나다.
struct ScreenCanvasFont {
    explicit ScreenCanvasFont(Allocator& allocator) noexcept
        : metrics(allocator), pages(allocator), layout(allocator), textures(allocator) {
    }

    ScreenCanvasFontState state = ScreenCanvasFontState::Loading;
    // state가 Prebaked일 때의 값이다. pages는 페이지 번호마다 텍스처 에셋이다.
    PrebakedFontMetrics metrics;
    Array<AssetId> pages;
    // 글을 놓고 그릴 때 다시 쓰는 자리다.
    PrebakedTextLayout layout;
    Array<ui::UiTextureId> textures;
    // 미리 구운 글꼴이 하지 못하는 것을 한 번 알렸다.
    bool warnedWrap = false;
    bool warnedOutline = false;
};

// 화면에 바로 그리는 글자가 쓰는 글꼴 에셋을 쥔다(Docs/Design/ScreenCanvas 5.3절). 미리 구운 글꼴은
// UI 글꼴 서비스가 그리지 못하므로 여기서 종류를 가리고 값을 읽는다. 처음 쓸 때 읽기 시작하고,
// IdleFrames 동안 쓰지 않으면 놓는다. 게임 스레드 전용이다.
class ROCKS_SCREENCANVAS_API ScreenCanvasFonts {
public:
    static constexpr uint32 IdleFrames = 120;

    explicit ScreenCanvasFonts(Allocator& allocator) noexcept;
    ~ScreenCanvasFonts() noexcept;

    // 프레임을 시작한다. 끝난 읽기를 받고, 에디터에서 다시 저장한 글꼴을 새로 읽는다. manager가
    // 바뀌었으면 모두 놓는다.
    void Begin(AssetManager* manager) noexcept;
    // font를 쓴다고 알린다. 돌려준 글꼴은 다음 Begin이나 Use까지 유효하다. manager가 없으면
    // null이고 UI 글꼴 서비스에 맡긴다. 오류: 할당 실패.
    Result<ScreenCanvasFont*> Use(AssetId font) noexcept;
    void Clear() noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    // 읽기 하나의 결과다. 이 객체가 사라진 뒤의 늦은 통지도 안전하게 나눠 쥔다.
    struct Load {
        AssetLease lease;
        ErrorCode error = ErrorCode::None;
        bool done = false;
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : font(allocator) {
        }

        AssetId key{};
        // 언어에 맞춘 실제 에셋이다.
        AssetId asset{};
        ScreenCanvasFont font;
        AssetLease lease;
        AssetVersionWatch watch;
        LoadTicket ticket;
        SharedPtr<Load> load;
        bool failed = false;
        uint32 idle = 0;
    };

    bool NeedsLoad(const Entry& entry) const noexcept;
    Result<void> StartLoad(Entry& entry) noexcept;
    Result<void> Adopt(Entry& entry, AssetLease& lease) noexcept;
    void Update(Entry& entry) noexcept;
    void Fail(Entry& entry, ErrorCode error) noexcept;

    Allocator& allocator_;
    AssetManager* manager_ = nullptr;
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks
