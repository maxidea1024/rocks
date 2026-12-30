#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Core/WidgetTree.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui::gallery {

// 갤러리 Game UI 탭의 Widget 층 호스트다(Docs/Design/UiToolkit 39.3.1절). 형식 등록부·이름 풀·객체
// 등록부와 견본 위젯 트리를 소유하고, 글꼴은 FontTextShaper를 트리에 준다. Widget 객체 접근은 Edit
// 마다 소유자 접근 범위를 연다(입력 콜백 포함 — 핸들로 다시 찾는다, GameHud와 같은 규칙). 만든
// 위젯과 인스턴스는 RootRef로 붙잡아 탭이 있는 동안 산다. 탭 Element보다 오래 살아야
// 한다(GalleryWindow가 탭보다 먼저 만들고 나중에 부순다).
//
// 사용 예:
//   auto label = host.Construct(GeneratedType<TextLabelWidget>::Id(), "Title");
//   auto set = host.Edit<TextLabelWidget>(label.Value(), [](TextLabelWidget& w) noexcept { ... });
//   if (!set) { return set; }
//   auto element = host.Take(label.Value());
class GalleryWidgetHost {
public:
    explicit GalleryWidgetHost(Allocator& allocator) noexcept;
    ~GalleryWidgetHost() noexcept;

    GalleryWidgetHost(const GalleryWidgetHost&) = delete;
    GalleryWidgetHost& operator=(const GalleryWidgetHost&) = delete;

    // 위젯·화면 형식을 등록하고 견본 트리를 만든다. 한 번만 부른다(AlreadyExists). names가 있으면
    // 객체 등록부가 그 이름 pool을 쓴다(갤러리 UI 머티리얼의 엔진 pool — 머티리얼 트랙 이름이 같은
    // pool이어야 찾는다, Docs/Design/UiToolkit 41.15절 b7b1 2항). names는 이 호스트보다 오래 살아야
    // 한다. 없으면 자기 pool이다.
    Result<void> Initialize(FontText& text, NamePool* names = nullptr) noexcept;
    // 위젯·화면 형식 밖의 형식(결합할 모델 등)을 등록할 자리다. Initialize 전에 등록한다(객체
    // 등록부를 만들기 전 — Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6c 6항).
    //
    // 사용 예:
    //   if (auto registered = budget::RegisterBudgetModelTypes(host.Modules()); !registered) { ...
    //   }
    ModuleRegistration& Modules() noexcept;
    ObjectRegistry& Objects() noexcept;
    Allocator& GetAllocator() noexcept;
    NamePool& Names() noexcept;
    const SharedPtr<TextShaper>& Shaper() const noexcept;

    // 견본 트리에 type 위젯을 만들고 붙잡는다.
    Result<ObjectHandle> Construct(TypeId type, StringView name) noexcept;
    // 견본 트리에 type 위젯을 만든다(붙잡지 않는다 — 다른 객체가 참조하면 루트를 놓는다. 목록
    // 항목은 목록이 강한 참조를 가진다).
    Result<RootRef<Widget>> ConstructRoot(TypeId type, StringView name) noexcept;
    // 템플릿 인스턴스(화면)를 붙잡는다. 화면이 컨테이너에서 빠지면 Release로 놓는다.
    Result<void> Keep(RootRef<UserWidget>&& instance) noexcept;
    void Release(ObjectHandle instance) noexcept;
    // user의 위젯 트리에 글꼴을 준다(템플릿 인스턴스·항목 위젯 — 견본 트리 밖).
    Result<void> ShareShaper(ObjectHandle user) noexcept;
    // widget의 Element다(Widget::TakeElement).
    Result<SharedPtr<Element>> Take(ObjectHandle widget) noexcept;

    // 붙잡은 위젯과 화면의 Element를 모두 명시로 놓는다(OnDestruct 짝). 갤러리는 자신을 그린
    // Application보다 오래 살아, 그냥 부서지면 해체 통지를 받을 대기열이 없다(Docs/Design/UiToolkit
    // 21.4절). 화면 컨테이너는 먼저 비운다. 두 번 불러도 된다.
    void ReleaseElements() noexcept;

    // handle 객체를 T로 쓰기 빌려 edit(T&)를 부른다. 형식이 다르거나 없으면 그 오류다.
    template <typename T, typename F>
    Result<void> Edit(ObjectHandle handle, F&& edit) noexcept {
        if (!objects_) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        const auto access = objects_->OwnerAccess();
        ObjectAccessScope scope(access);
        auto borrow = objects_->ResolveForWrite<T>(access, handle);
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto target = borrow.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        return edit(*target.Value());
    }

private:
    Allocator& allocator_;
    NamePool names_;
    // 객체 등록부가 쓰는 pool이다(바깥 pool 또는 names_).
    NamePool* activeNames_ = &names_;
    TypeRegistry types_;
    ModuleRegistration modules_;
    UniquePtr<ObjectRegistry> objects_;
    RootRef<WidgetTree> tree_;
    Array<RootRef<Widget>> widgets_;
    Array<RootRef<UserWidget>> instances_;
    SharedPtr<TextShaper> shaper_;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
