#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Localization/TextContext.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/World.h>
#include <WorldText/TextRenderFontState.h>

namespace rocks {

class RuntimeMaterialStore;

namespace detail {

class TextRenderPageMaterials;

} // namespace detail

// World 하나의 TextRenderComponent들이 함께 쓰는 것이다(Docs/Design/Font 18.5·18.7절): 글을 풀 언어
// 문맥, 바뀐 글의 메시를 프레임마다 한 번 다시 만드는 목록, 글꼴 페이지마다의 머티리얼.
//
// WorldText 모듈이 World catalog에 올리므로 엔진의 World에는 늘 있다. 직접 만든 World에서는
// Subsystem 목록에 TextRenderSubsystem::Type()을 넣는다. 없으면 언어를 바꿔도 글이 그대로이고,
// 머티리얼이 글꼴의 페이지를 받지 못해 글자 모양이 나오지 않는다.
//
// 언어: 게임과 Tryout World는 기본 공급자의 언어를 따르고, 편집과 미리보기 World는 원문을 쓴다.
// 편집기의 기본 공급자는 편집기 UI의 언어라 레벨의 글에 쓰지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLDTEXT_API TextRenderSubsystem final : public WorldSubsystem {
public:
    explicit TextRenderSubsystem(Allocator& allocator) noexcept;
    ~TextRenderSubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "TextRender", 미리보기 World에도 만든다).
    static WorldSubsystemType Type() noexcept;

    // kind World가 지금 글을 풀 문맥이다. Subsystem이 없는 World가 쓴다.
    static TextContextSnapshot ContextFor(WorldKind kind) noexcept;

    // 이번 프레임의 문맥이다. 프레임마다 새로 물으므로 프레임 안에서는 언어가 섞이지 않는다.
    const TextContextSnapshot& Context() const noexcept {
        return context_;
    }

    // component가 언어를 따르게 한다(TextRenderComponent가 등록될 때 부른다). 이미 있으면 아무것도
    // 하지 않는다. 오류: 할당 실패.
    Result<void> Add(ObjectHandle component) noexcept;
    void Remove(ObjectHandle component) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 컴포넌트의 글꼴을 바꿨거나 다 읽었을 때 지금 상태를 알린다(편집기의 글꼴 칸 안내). 받는 쪽은
    // 그 컴포넌트를 빌리는 중이므로 상태만 적고 나중에 쓴다.
    //
    // 사용 예:
    //   (void)texts->FontStateChanged().TryAddWeakLambda(view, [view = view.Get()](
    //       ObjectHandle text, TextRenderFontState state) noexcept { view->Show(text, state); });
    MulticastDelegate<void(ObjectHandle, TextRenderFontState)>& FontStateChanged() noexcept {
        return fontStateChanged_;
    }
#endif

    // component의 메시를 이 프레임 끝(편집 World는 다음 편집 프레임)에 다시 맞춘다. 오류: 할당
    // 실패.
    Result<void> RequestRefresh(ObjectHandle component) noexcept;

    // parent로 글꼴 페이지 page를 그리는 머티리얼의 사용자를 하나 더한다(TextRenderComponent가
    // render state를 만들 때 부른다). parent와 page가 같은 글자들이 하나를 나눠 쓴다. parent가
    // 런타임 머티리얼이면 그 값을 따라간다. 오류: 렌더 장면이 없는 World NotReady, null parent
    // InvalidArgument, 모르는 런타임 머티리얼 NotFound, 할당 실패.
    Result<RuntimeMaterialId> AcquirePageMaterial(const SceneMaterialRef& parent,
                                                  AssetId page) noexcept;
    // 사용자를 하나 뺀다. 마지막이면 다음에 글자를 맞출 때 지운다.
    void ReleasePageMaterial(const SceneMaterialRef& parent, AssetId page) noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickWhenPaused() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    bool WantsEditorFrame() const noexcept override;

    // 편집과 미리보기 World에서 바뀐 글을 맞춘다.
    void OnTick(World& world, const TickContext& context) noexcept override;
    // 게임이 이 프레임에 바꾼 글을 맞춘다. 일시정지 중에도 한다.
    void OnFrameEnd(World& world, const TickContext& context) noexcept override;

private:
    void Refresh(World& world) noexcept;
    // World의 런타임 머티리얼 저장소다(렌더 장면이 없으면 null).
    RuntimeMaterialStore* MaterialStore() const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    UniquePtr<detail::TextRenderPageMaterials> pageMaterials_;
    TextContextSnapshot context_ = TextContextSnapshot::Source();
    HashSet<ObjectHandle> texts_;
    Array<ObjectHandle> stale_;
#if ROCKS_WITH_EDITOR_DATA
    MulticastDelegate<void(ObjectHandle, TextRenderFontState)> fontStateChanged_;
#endif
};

} // namespace rocks

// 다른 모듈이 GetSubsystem<TextRenderSubsystem>()으로 찾는다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::TextRenderSubsystem, ROCKS_WORLDTEXT_API)
