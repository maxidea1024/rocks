#include "GameWidgetBudgetScene.h"

#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Object/PropertyPath.h>
#include <UiBudgetModels/BudgetCellModel.generated.h>
#include <UiCore/Brush.h>
#include <UiCore/VectorImageKey.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Controls/ProgressBarWidget.generated.h>
#include <UiWidget/Core/ContentWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/UniformGridPanelWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>

namespace rocks::ui::budget {

namespace {

// 칸 트리의 Widget 이름이다(인스턴스에서 아이콘을 찾는다).
constexpr StringView GameWidgetCellName = "Cell";
constexpr StringView GameWidgetTitleName = "Title";
constexpr StringView GameWidgetValueName = "Value";
constexpr StringView GameWidgetBarName = "Bar";
constexpr StringView GameWidgetButtonName = "Button";
constexpr StringView GameWidgetIconName = "Icon";
constexpr StringView GameWidgetGridName = "Grid";

// object의 path 첫 필드 ID다(결합 정의에 쓴다).
Result<Guid> GameWidgetFieldId(ObjectRegistry& objects, ObjectHandle object,
                               StringView path) noexcept {
    PropertyPathBuffer parsed;
    if (auto read = ParsePropertyPath(objects, objects.OwnerAccess(), object, path, parsed);
        !read) {
        return Result<Guid>::Failure(read.Error());
    }

    return Result<Guid>::Success(parsed.steps[0].fieldId);
}

// 글 Widget의 글꼴 크기를 예산 글꼴로 맞춘다.
Result<void> GameWidgetSizeText(ObjectRegistry& objects, ObjectHandle label) noexcept {
    auto text = objects.ResolveForWrite<TextLabelWidget>(objects.OwnerAccess(), label);
    return text ? text.Value().Get().Value()->SetFontSize(BudgetFont.size)
                : Result<void>::Failure(text.Error());
}

// 칸 모델 ViewModel 정의의 id·이름이다(수동 소스 — 칸마다 SetViewModel로 준다).
constexpr Guid GameWidgetModelId{0x4757424D4F44454Cull, 1};
constexpr StringView GameWidgetModelName = "Cell";

// 단방향 결합 하나(모델 sourcePath → 대상 Widget targetPath)를 ViewModel 자료에 더한다.
Result<void> GameWidgetBind(ObjectRegistry& objects, ViewModelAssetData& data, Guid id,
                            ObjectHandle model, StringView sourcePath, ObjectHandle target,
                            StringView targetPath) noexcept {
    auto source = GameWidgetFieldId(objects, model, sourcePath);
    auto destination = GameWidgetFieldId(objects, target, targetPath);
    auto widget = objects.Resolve<Widget>(objects.OwnerAccess(), target);
    if (!source || !destination || !widget) {
        return Result<void>::Failure(!source        ? source.Error()
                                     : !destination ? destination.Error()
                                                    : widget.Error());
    }

    return data.AddBinding({.id = id,
                            .source = GameWidgetModelId,
                            .sourceField = source.Value(),
                            .widget = widget.Value().Get().Value()->StableId(),
                            .targetField = destination.Value()});
}

} // namespace

GameWidgetBudgetScene::GameWidgetBudgetScene(Allocator& allocator) noexcept
    : allocator_(allocator), models_(allocator) {
}

GameWidgetBudgetScene::~GameWidgetBudgetScene() noexcept {
    ReleaseRoot();
    models_.Clear();
}

StringView GameWidgetBudgetScene::CaseName(uint32) const noexcept {
    return "GameWidget";
}

Result<WidgetTemplate> GameWidgetBudgetScene::CompileCell(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto made = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
    if (!made) {
        return Result<WidgetTemplate>::Failure(made.Error());
    }

    auto editor = objects.ResolveForWrite<WidgetAsset>(access, made.Value().Handle());
    if (!editor) {
        return Result<WidgetTemplate>::Failure(editor.Error());
    }

    WidgetAsset& asset = *editor.Value().Get().Value();
    if (auto ready = asset.Initialize(objects); !ready) {
        return Result<WidgetTemplate>::Failure(ready.Error());
    }

    auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, asset.Tree());
    if (!treeBorrow) {
        return Result<WidgetTemplate>::Failure(treeBorrow.Error());
    }

    WidgetTree& tree = *treeBorrow.Value().Get().Value();
    auto box =
        tree.ConstructWidget(objects, GeneratedType<VerticalBoxWidget>::Id(), GameWidgetCellName);
    auto title =
        tree.ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), GameWidgetTitleName);
    auto value =
        tree.ConstructWidget(objects, GeneratedType<TextLabelWidget>::Id(), GameWidgetValueName);
    auto bar =
        tree.ConstructWidget(objects, GeneratedType<ProgressBarWidget>::Id(), GameWidgetBarName);
    auto button =
        tree.ConstructWidget(objects, GeneratedType<ButtonWidget>::Id(), GameWidgetButtonName);
    auto icon = tree.ConstructWidget(objects, GeneratedType<ImageWidget>::Id(), GameWidgetIconName);
    if (const ErrorCode error = FirstBudgetFailure(box, title, value, bar, button, icon);
        error != ErrorCode::None) {
        return Result<WidgetTemplate>::Failure(error);
    }

    Result<void> built = tree.SetRoot(objects, box.Value().Handle());
    if (built) {
        built = GameWidgetSizeText(objects, title.Value().Handle());
    }

    if (built) {
        built = GameWidgetSizeText(objects, value.Value().Handle());
    }

    // 아이콘은 단추 안에 둔 글 없는 아이콘 단추다. 단추는 칸 왼쪽에 제 크기로 둔다(Element 판과
    // 같다 — 세로 상자의 기본 Fill 정렬이면 칸 너비로 늘어난다).
    if (built) {
        auto content = objects.ResolveForWrite<ButtonWidget>(access, button.Value().Handle());
        if (!content) {
            built = Result<void>::Failure(content.Error());
        } else {
            // Element 판의 단추처럼 아이콘을 여백 없이 붙인다.
            auto placed =
                content.Value().Get().Value()->AddAlignedChild(objects, icon.Value().Handle(), {});
            built = placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
        }
    }

    if (built) {
        auto panel = objects.ResolveForWrite<VerticalBoxWidget>(access, box.Value().Handle());
        if (!panel) {
            built = Result<void>::Failure(panel.Error());
        } else {
            VerticalBoxWidget& stack = *panel.Value().Get().Value();
            const ObjectHandle parts[] = {title.Value().Handle(), value.Value().Handle(),
                                          bar.Value().Handle()};
            for (const ObjectHandle part : parts) {
                if (auto added = stack.AddChild(objects, part); !added) {
                    built = Result<void>::Failure(added.Error());
                    break;
                }
            }

            if (built) {
                auto added = stack.AddAt(objects, button.Value().Handle(),
                                         StackSlot{.alignment = StackAlignment::Start});
                built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            }
        }
    }

    // 결합은 첫 모델로 소스 필드 ID를 읽는다(모델 형식이 같다).
    const ObjectHandle model = models_[0].Handle();
    ObjectHandle dataHandle{};
    if (built) {
        auto created = asset.CreateExtension(objects, GeneratedType<ViewModelAssetData>::Id());
        built = created ? Result<void>::Success() : Result<void>::Failure(created.Error());
        dataHandle = created ? created.Value().Handle() : ObjectHandle{};
    }

    if (built) {
        auto edited = objects.ResolveForWrite<ViewModelAssetData>(access, dataHandle);
        if (!edited) {
            return Result<WidgetTemplate>::Failure(edited.Error());
        }

        ViewModelAssetData& data = *edited.Value().Get().Value();
        ViewModelDefinition definition(allocator_);
        definition.id = GameWidgetModelId;
        definition.type = GeneratedType<BudgetCellModel>::Id();
        built = definition.name.TryAssign(GameWidgetModelName);
        if (built) {
            built = data.AddDefinition(definition);
        }

        if (built) {
            built = GameWidgetBind(objects, data, {GameWidgetModelId.high, 2}, model, "title",
                                   title.Value().Handle(), "text");
        }

        if (built) {
            built = GameWidgetBind(objects, data, {GameWidgetModelId.high, 3}, model, "value",
                                   value.Value().Handle(), "text");
        }

        if (built) {
            built = GameWidgetBind(objects, data, {GameWidgetModelId.high, 4}, model, "progress",
                                   bar.Value().Handle(), "value");
        }
    }

    if (!built) {
        return Result<WidgetTemplate>::Failure(built.Error());
    }

    return asset.Compile(objects, allocator_);
}

Result<ObjectHandle> GameWidgetBudgetScene::WrapCell(ObjectHandle cell, uint32, uint32) noexcept {
    return Result<ObjectHandle>::Success(cell);
}

Result<void> GameWidgetBudgetScene::AddCell(const WidgetTemplate& cell, ObjectHandle grid,
                                            uint32 index, uint32 caseIndex) noexcept {
    gallery::GalleryWidgetHost& host = Host();
    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    StringBuilder<> name(allocator_);
    if (auto written = name.TryAppendFormat("Cell{}", index); !written) {
        return written;
    }

    auto outer = objects.GetOuter(access, grid);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    auto instance = cell.Instantiate(objects, outer.Value(), name.View());
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    const ObjectHandle user = instance.Value().Handle();
    // 결합은 Construct 때 실행한다 — 소스는 칸을 붙이기 전에 준다(53.5.1절 3항).
    auto modelled = host.Edit<UserWidget>(user, [&](UserWidget& widget) noexcept {
        return widget.SetViewModel(objects, GameWidgetModelName, models_[index].Handle());
    });
    if (!modelled) {
        return modelled;
    }
    if (auto kept = host.Keep(Move(instance.Value())); !kept) {
        return kept;
    }

    if (auto shared = host.ShareShaper(user); !shared) {
        return shared;
    }

    // 아이콘은 벡터 이미지라 인스턴스마다 넣는다(WidgetAsset에 벡터 그림 형식이 없다 — 51.4절).
    ObjectHandle iconHandle{};
    auto found = host.Edit<UserWidget>(user, [&](UserWidget& widget) noexcept {
        auto tree = objects.Resolve<WidgetTree>(access, widget.Tree());
        if (!tree) {
            return Result<void>::Failure(tree.Error());
        }

        auto icon = tree.Value().Get().Value()->FindWidget(objects, GameWidgetIconName);
        if (!icon) {
            return Result<void>::Failure(icon.Error());
        }

        iconHandle = icon.Value();
        return Result<void>::Success();
    });
    if (!found) {
        return found;
    }

    auto brushed = host.Edit<ImageWidget>(iconHandle, [](ImageWidget& image) noexcept {
        return image.SetBrush(
            Brush::Vector(VectorImageKey::FromPath(GameBudgetIconPath), GameBudgetIconSize));
    });
    if (!brushed) {
        return brushed;
    }

    auto placed = WrapCell(user, index, caseIndex);
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    return host.Edit<UniformGridPanelWidget>(grid, [&](UniformGridPanelWidget& panel) noexcept {
        const IntVec2 at{static_cast<int32>(index % GameBudgetColumns),
                         static_cast<int32>(index / GameBudgetColumns)};
        // 칸을 꽉 채운다(Element 판의 격자와 같은 배치라야 비교된다).
        auto added =
            panel.AddAt(objects, placed.Value(), at, StackAlignment::Fill, StackAlignment::Fill);
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    });
}

Result<SharedPtr<Element>> GameWidgetBudgetScene::Build(BudgetSceneContext& context,
                                                        uint32 caseIndex) noexcept {
    if (auto ready = PrepareHost(context); !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    ReleaseRoot();
    updates_ = 0;
    models_.Clear();
    gallery::GalleryWidgetHost& host = Host();
    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    if (auto reserved = models_.TryReserve(GameBudgetCellCount); !reserved) {
        return Result<SharedPtr<Element>>::Failure(reserved.Error());
    }

    // 모델을 먼저 짓는다(이름·값 "0"·진행률 0 — 결합 전이라 통지가 닿을 곳이 없다).
    for (uint32 index = 0; index < GameBudgetCellCount; ++index) {
        auto model =
            objects.NewObject<BudgetCellModel>(access, GeneratedType<BudgetCellModel>::Id());
        if (!model) {
            return Result<SharedPtr<Element>>::Failure(model.Error());
        }

        StringBuilder<> title(allocator_);
        if (auto written = title.TryAppendFormat("Unit {}", index); !written) {
            return Result<SharedPtr<Element>>::Failure(written.Error());
        }

        auto cell = objects.ResolveForWrite<BudgetCellModel>(access, model.Value().Handle());
        if (!cell) {
            return Result<SharedPtr<Element>>::Failure(cell.Error());
        }

        Result<void> set = cell.Value().Get().Value()->SetTitle(Text::FromValue(title.View()));
        if (set) {
            set = cell.Value().Get().Value()->SetValue(Invariant("0"));
        }

        if (!set) {
            return Result<SharedPtr<Element>>::Failure(set.Error());
        }

        if (auto kept = models_.TryPushBack(Move(model.Value())); !kept) {
            return Result<SharedPtr<Element>>::Failure(kept.Error());
        }
    }

    auto compiled = CompileCell(objects);
    if (!compiled) {
        return Result<SharedPtr<Element>>::Failure(compiled.Error());
    }

    auto grid = host.Construct(GeneratedType<UniformGridPanelWidget>::Id(), GameWidgetGridName);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    for (uint32 index = 0; index < GameBudgetCellCount; ++index) {
        if (auto added = AddCell(compiled.Value(), grid.Value(), index, caseIndex); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return TakeRoot(grid.Value());
}

Result<void> GameWidgetBudgetScene::Update(uint64 frame) noexcept {
    if (models_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& objects = Host().Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    for (const uint64 target = GameBudgetUpdatesThrough(frame); updates_ < target; ++updates_) {
        StringBuilder<> text(allocator_);
        if (auto written = text.TryAppendFormat("{}", updates_); !written) {
            return written;
        }

        auto cell = objects.ResolveForWrite<BudgetCellModel>(
            access, models_[GameBudgetCellOf(updates_)].Handle());
        if (!cell) {
            return Result<void>::Failure(cell.Error());
        }

        BudgetCellModel& model = *cell.Value().Get().Value();
        if (auto set = model.SetValue(Text::FromValue(text.View())); !set) {
            return set;
        }

        if (auto set = model.SetProgress(GameBudgetProgressOf(updates_)); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

usize GameWidgetBudgetScene::ExpectedPaintingElements() const noexcept {
    return static_cast<usize>(GameBudgetCellCount) * GameBudgetElementsPerCell;
}

BudgetTargets GameWidgetBudgetScene::Targets() const noexcept {
    return {.gameUi = GameBudgetGameUiTarget,
            .laneUi = GameBudgetLaneUiTarget,
            .gpu = GameBudgetGpuTarget};
}

} // namespace rocks::ui::budget
