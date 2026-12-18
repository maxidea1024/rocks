#pragma once

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NativeClass.h>
#include <Object/PropertyPath.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Extensions/UserWidgetExtension.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/ViewModelCollection.generated.h>
#include <UiWidget/ViewModel/ViewModelResolver.generated.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>

// ViewModel 시험 공용 도우미다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5절
// — WidgetViewModelTests·WidgetViewModelDirectionTests가 함께 쓴다).
namespace rocks::ui {

namespace {

// 정의·결합 id다(시험마다 low만 바꾼다).
constexpr uint64 ViewModelTestIdHigh = 0x564D54455354ull;

constexpr Guid ViewModelTestId(uint64 low) noexcept {
    return Guid{ViewModelTestIdHigh, low};
}

struct ViewModelBench {
    explicit ViewModelBench(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator), objects(allocator, types, {0x564D5442, 1}),
          keep(allocator), access(objects.OwnerAccess()), scope(access) {
    }

    TypeRegistry types;
    ModuleRegistration modules;
    ObjectRegistry objects;
    Array<RootRef<WidgetAsset>> keep;
    ObjectAccessContext access;
    ObjectAccessScope scope;
};

// 새 WidgetAsset(트리 포함)이다.
ObjectHandle ViewModelMakeAsset(ViewModelBench& bench) noexcept {
    auto made =
        bench.objects.NewObject<WidgetAsset>(bench.access, GeneratedType<WidgetAsset>::Id());
    if (!made) {
        return {};
    }

    auto asset = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, made.Value().Handle());
    if (!asset || !asset.Value().Get().Value()->Initialize(bench.objects)) {
        return {};
    }

    const ObjectHandle handle = made.Value().Handle();
    return bench.keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// asset 트리에 type의 name Widget을 만든다. root가 참이면 트리 root로 세운다.
ObjectHandle ViewModelConstruct(ViewModelBench& bench, ObjectHandle asset, TypeId type,
                                StringView name, bool root) noexcept {
    auto owner = bench.objects.Resolve<WidgetAsset>(bench.access, asset);
    if (!owner) {
        return {};
    }

    auto tree = bench.objects.ResolveForWrite<WidgetTree>(bench.access,
                                                          owner.Value().Get().Value()->Tree());
    if (!tree) {
        return {};
    }

    auto made = tree.Value().Get().Value()->ConstructWidget(bench.objects, type, name);
    if (!made) {
        return {};
    }

    if (root && !tree.Value().Get().Value()->SetRoot(bench.objects, made.Value().Handle())) {
        return {};
    }

    return made.Value().Handle();
}

Guid ViewModelStableId(ViewModelBench& bench, ObjectHandle widget) noexcept {
    auto borrowed = bench.objects.Resolve<Widget>(bench.access, widget);
    return borrowed ? borrowed.Value().Get().Value()->StableId() : Guid{};
}

// object의 도구 이름 field의 필드 id다.
Guid ViewModelField(ViewModelBench& bench, ObjectHandle object, StringView field) noexcept {
    PropertyPathBuffer path;
    if (!ParsePropertyPath(bench.objects, bench.access, object, field, path)) {
        return {};
    }

    return path.steps[0].fieldId;
}

// asset의 ViewModel 자료를 만든다.
ObjectHandle ViewModelData(ViewModelBench& bench, ObjectHandle asset) noexcept {
    auto owner = bench.objects.ResolveForWrite<WidgetAsset>(bench.access, asset);
    if (!owner) {
        return {};
    }

    auto created = owner.Value().Get().Value()->CreateExtension(
        bench.objects, GeneratedType<ViewModelAssetData>::Id());
    return created ? created.Value().Handle() : ObjectHandle{};
}

// definition의 공통 칸을 채운다(생성 방식 자료는 시험이 따로 채운다).
template <class Model>
Result<void> ViewModelFill(ViewModelDefinition& definition, Guid id, StringView name,
                           ViewModelCreation creation, bool settable = false) noexcept {
    if (auto named = definition.name.TryAssign(name); !named) {
        return named;
    }

    definition.id = id;
    definition.type = GeneratedType<Model>::Id();
    definition.creation = creation;
    definition.settable = settable;
    return Result<void>::Success();
}

Result<void> ViewModelAddDefinition(ViewModelBench& bench, ObjectHandle data,
                                    const ViewModelDefinition& definition) noexcept {
    auto models = bench.objects.ResolveForWrite<ViewModelAssetData>(bench.access, data);
    return models ? models.Value().Get().Value()->AddDefinition(definition)
                  : Result<void>::Failure(models.Error());
}

template <class Model>
Result<void> ViewModelDefine(ViewModelBench& bench, ObjectHandle data, Guid id, StringView name,
                             ViewModelCreation creation, bool settable = false) noexcept {
    ViewModelDefinition definition(bench.objects.ObjectAllocator());
    if (auto filled = ViewModelFill<Model>(definition, id, name, creation, settable); !filled) {
        return filled;
    }

    return ViewModelAddDefinition(bench, data, definition);
}

// 시험 해석기의 호출 기록이다(시험 시작마다 비운다).
struct ViewModelResolverLog {
    int32 resolves = 0;
    int32 releases = 0;
    ObjectHandle lastReleased;
    // 참이면 정의 클래스가 아닌 객체(ProgressBar)를 돌려준다.
    bool wrongClass = false;
};

ViewModelResolverLog& ViewModelResolverCalls() noexcept {
    static ViewModelResolverLog log;
    return log;
}

// Resolve마다 새 CheckBox(또는 ProgressBar)를 만들고 호출을 센다.
class ViewModelTestResolver final : public ViewModelResolver {
    ROCKS_NATIVE_TYPE(ViewModelTestResolver, ViewModelResolver, 0x8b3e5d17c4a2496full,
                      0xb7d1e0a6c9f35284ull)

public:
    explicit ViewModelTestResolver(Allocator& allocator) noexcept : ViewModelResolver(allocator) {
    }

    Result<ObjectHandle> Resolve(ObjectRegistry& objects, ObjectHandle, TypeId) noexcept override {
        ViewModelResolverLog& calls = ViewModelResolverCalls();
        ++calls.resolves;
        const TypeId type = calls.wrongClass ? GeneratedType<ProgressBarWidget>::Id()
                                             : GeneratedType<CheckBoxWidget>::Id();
        auto created = objects.NewObject<Object>(objects.OwnerAccess(), type);
        if (!created) {
            return Result<ObjectHandle>::Failure(created.Error());
        }

        return Result<ObjectHandle>::Success(created.Value().Handle());
    }

    void Release(ObjectRegistry&, ObjectHandle, ObjectHandle model) noexcept override {
        ViewModelResolverLog& calls = ViewModelResolverCalls();
        ++calls.releases;
        calls.lastReleased = model;
    }
};

// display(CheckBox) 하나와 ViewModel 자료를 가진 에셋이다. 정의 하나(id low 1)와 결합
// checked → targetField 하나를 더한다.
struct ViewModelOneDisplay {
    ObjectHandle asset;
    ObjectHandle display;
    ObjectHandle data;
    Guid checked;
};

// 이 헤더를 쓰는 시험 파일 중 일부만 쓴다.
[[maybe_unused]] ViewModelOneDisplay ViewModelMakeOneDisplay(ViewModelBench& bench) noexcept {
    ViewModelOneDisplay made;
    made.asset = ViewModelMakeAsset(bench);
    made.display =
        ViewModelConstruct(bench, made.asset, GeneratedType<CheckBoxWidget>::Id(), "display", true);
    made.data = ViewModelData(bench, made.asset);
    if (!made.display.IsNull()) {
        made.checked = ViewModelField(bench, made.display, "checked");
    }

    return made;
}

// 새 CheckBox 모델이다(checked 값을 정한다). keep이 강한 참조를 쥔다.
[[maybe_unused]] ObjectHandle ViewModelMakeBox(ViewModelBench& bench, Array<RootRef<Object>>& keep,
                                               bool checked) noexcept {
    auto made = bench.objects.NewObject<Object>(bench.access, GeneratedType<CheckBoxWidget>::Id());
    if (!made) {
        return {};
    }

    auto box = bench.objects.ResolveForWrite<CheckBoxWidget>(bench.access, made.Value().Handle());
    if (!box) {
        return {};
    }

    box.Value().Get().Value()->SetChecked(checked);
    const ObjectHandle handle = made.Value().Handle();
    return keep.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
}

// widget이 Check된 상태인지다.
[[maybe_unused]] bool ViewModelIsChecked(ViewModelBench& bench, ObjectHandle widget) noexcept {
    auto box = bench.objects.Resolve<CheckBoxWidget>(bench.access, widget);
    return box && box.Value().Get().Value()->IsChecked();
}

Result<void> ViewModelBind(ViewModelBench& bench, ObjectHandle data,
                           const ViewModelBinding& binding) noexcept {
    auto models = bench.objects.ResolveForWrite<ViewModelAssetData>(bench.access, data);
    return models ? models.Value().Get().Value()->AddBinding(binding)
                  : Result<void>::Failure(models.Error());
}

Result<WidgetTemplate> ViewModelCompile(ViewModelBench& bench, ObjectHandle asset,
                                        Allocator& allocator,
                                        WidgetCompileDiagnostic* diagnostic = nullptr) noexcept {
    auto owner = bench.objects.Resolve<WidgetAsset>(bench.access, asset);
    if (!owner) {
        return Result<WidgetTemplate>::Failure(owner.Error());
    }

    return owner.Value().Get().Value()->Compile(bench.objects, allocator, nullptr, diagnostic);
}

// 인스턴스 트리에서 name Widget이다.
ObjectHandle ViewModelFind(ViewModelBench& bench, const UserWidget& screen,
                           StringView name) noexcept {
    auto tree = bench.objects.Resolve<WidgetTree>(bench.access, screen.Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(bench.objects, name);
    return found ? found.Value() : ObjectHandle{};
}

// 인스턴스의 WidgetViewModels 구독 수다.
usize ViewModelActive(ViewModelBench& bench, UserWidget& screen) noexcept {
    const ObjectHandle extension =
        screen.FindExtension(bench.objects, GeneratedType<WidgetViewModels>::Id());
    auto models = bench.objects.Resolve<WidgetViewModels>(bench.access, extension);
    return models ? models.Value().Get().Value()->ActiveBindingCount() : 0;
}

} // namespace

} // namespace rocks::ui
