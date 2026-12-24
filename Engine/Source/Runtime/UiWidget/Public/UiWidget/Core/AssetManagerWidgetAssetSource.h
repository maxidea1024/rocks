#pragma once

#include <UiWidget/Core/WidgetAssetSource.h>

namespace rocks {
class AssetManager;
} // namespace rocks

namespace rocks::ui {

// AssetManager에서 위젯 에셋을 여는 실행 소스다(53.7.3절 2항). 게임 스레드에서 LoadBlocking으로
// 기다려 lease를 얻고 AssetManager::With 범위에서 visit을 부른 뒤 lease를 놓는다(template은
// 객체 그래프 byte를 복사해 쥐므로 상주를 붙잡지 않는다). 프레임 실행 중·준비 callback 안에서는
// LoadBlocking처럼 WrongContext다 — 화면을 미리 만드는 초기화 자리에서 쓴다. 프레임 안에서는
// WidgetTemplateLoad로 준비한다. manager는 이 소스보다 오래 살아야 한다.
//
// 사용 예:
//   AssetManagerWidgetAssetSource source(assets->Manager());
//   WidgetTemplateLibrary library(source, allocator);
//   auto made = library.FindOrCompile(hudAsset);
class ROCKS_UIWIDGET_API AssetManagerWidgetAssetSource final : public WidgetAssetSource {
public:
    explicit AssetManagerWidgetAssetSource(AssetManager& manager) noexcept;

    // 오류: LoadBlocking의 오류(없는 에셋 NotFound, 다른 타입 TypeMismatch, 문맥 WrongContext 등),
    // With의 오류, visit의 오류.
    Result<void> WithAsset(AssetId asset, TypeId type, Visit visit) noexcept override;

private:
    AssetManager& manager_;
};

} // namespace rocks::ui
