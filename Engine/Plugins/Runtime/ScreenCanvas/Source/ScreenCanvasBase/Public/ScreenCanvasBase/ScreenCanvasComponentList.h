#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks {

class ScreenTargetPainter;

// 게임 World의 켜진 ScreenCanvasComponent 목록이다(Docs/Design/ScreenCanvas 12.2절). 컴포넌트가
// 스스로 들고 난다. ScreenCanvas 모듈이 읽어 화면에 그린다. 서버에서는 읽는 곳이 없다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCREENCANVASBASE_API ScreenCanvasComponentList final : public WorldSubsystem {
public:
    explicit ScreenCanvasComponentList(Allocator& allocator) noexcept : components_(allocator) {
    }

    // World Subsystem 목록에 넣을 생성 정보다(이름 "ScreenCanvasComponents").
    static WorldSubsystemType Type() noexcept;

    void Deinitialize(World& world) noexcept override;

    // 켜진 차례다. 스크립트를 부르면 바뀔 수 있으므로 도는 동안 부르지 않는다.
    Span<const ObjectHandle> Components() const noexcept {
        return components_.View();
    }

    // 컴포넌트가 render target에 그리는 길이다(없으면 null). 건 쪽이 없어지기 전에 뗀다.
    void SetTargetPainter(ScreenTargetPainter* painter) noexcept {
        targetPainter_ = painter;
    }

    ScreenTargetPainter* TargetPainter() const noexcept {
        return targetPainter_;
    }

private:
    friend class ScreenCanvasComponent;

    Result<void> Add(ObjectHandle component) noexcept;
    void Remove(ObjectHandle component) noexcept;

    Array<ObjectHandle> components_;
    ScreenTargetPainter* targetPainter_ = nullptr;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScreenCanvasComponentList, ROCKS_SCREENCANVASBASE_API)
