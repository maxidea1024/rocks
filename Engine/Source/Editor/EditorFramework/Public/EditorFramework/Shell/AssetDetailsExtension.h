#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Localization/Loc.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::ui {

class Element;
class TextShaper;
struct PropertyGridCustomFilter;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class AssetKindRegistry;
class AssetThumbnailService;
class EditDocument;
class EditorAssetSession;
class InspectorDefaultsProvider;
class ShellAssetBrowsing;

// 일반 에셋 창 내용을 만들 재료다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.10절 3).
// document는 그 에셋의 편집 문서, commands는 값 쓰기가 가는 편집 명령, object는 보일 대표 에셋
// 객체다. assets·browsing·kinds는 에셋 참조 칸(후보·Use Selected·메뉴 Edit)이 쓴다(없으면 null).
// 모두 내용의 release까지 산다. shaper는 창 글자 셰이퍼다. instanceLayouts는 이 내용의 보기에만
// 거는 배치다(29장 ST6d4 — 같은 타입의 등록부 배치 대신, 비면 없음). 공장이 빌리므로 배열과
// customize가 잡은 상태는 내용의 release까지 살아야 한다. emptyText는 보일 대상이 없을 때의 안내
// 글이다(비면 기본 글). 이 글을 주면 object는 비어도 된다(대상을 나중에 retarget으로 주는 내용).
struct AssetDetailsArgs {
    Allocator* allocator = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    ObjectHandle object{};
    EditorAssetSession* assets = nullptr;
    ShellAssetBrowsing* browsing = nullptr;
    AssetKindRegistry* kinds = nullptr;
    // 에셋 칸의 썸네일이다(없으면 null — 52장).
    AssetThumbnailService* thumbnails = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    Span<const InspectorInstanceLayout> instanceLayouts{};
    Optional<TextLiteral> emptyText{};
    // 보기 메뉴에 더하는 거르기다(비면 없음 — UE SetCustomFilterDelegate). 내용이 함께 쥔다.
    SharedPtr<ui::PropertyGridCustomFilter> customFilter{};
};

// 창 내용이 보일 대상이다(AssetDetailsContent::retarget). objects는 document가 담은 객체이고 부르는
// 동안만 유효하면 된다. document·commands·defaults는 다음 retarget이나 release까지 산다. defaults는
// 되돌리기 화살표의 기준이다(null이면 객체의 기본값과 견준다). document가 null이면 처음 대상
// (AssetDetailsArgs::object — 비었으면 대상 없음)이다.
struct AssetDetailsTargets {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    Span<const ObjectHandle> objects{};
    InspectorDefaultsProvider* defaults = nullptr;
};

// 공장이 만든 창 내용이다. element는 창 루트로 들어간다(창이 쥐므로 문서보다 오래 살 수 있다).
// release는 셸이 문서를 닫기 전에 한 번 부른다(창 닫기·패키지 닫기·셸 끝) — 내용은 그 뒤
// 문서·명령·객체를 쓰지 않는다(문서 구독을 푼다). 비어 있으면 부르지 않는다. lease는 공장이 아니라
// ShellExtensions::MakeAssetDetails가 채운다(확장의 lease 사본 — 창이 내용을 놓을 때까지 내용
// 코드를 보존한다).
//
// retarget은 같은 창 내용이 다른 대상을 보이게 한다(Docs/Design/MaterialEditor 7.3절 5 — 그래프에서
// 고른 노드). 내용이 대상 바꾸기를 못 하면 비어 있다. release 뒤에는 WrongContext다. 배치·통지
// 안에서는 부르지 않는다(행을 다시 짓는다).
//
// 사용 예:
//   (void)details.retarget.Execute({.document = &nodes.Document(), .commands = &nodes.Commands(),
//                                   .objects = nodes.Targets(), .defaults = &nodes});
//   (void)details.retarget.Execute({});   // 다시 에셋
struct AssetDetailsContent {
    SharedPtr<ui::Element> element{};
    Delegate<void()> release{};
    Delegate<Result<void>(const AssetDetailsTargets&)> retarget{};
    ModuleLease lease{};
};

// 에셋 세부 공장이 빠지기 직전 알림을 받는 쪽이다(셸 에셋 창 — 그 공장이 만든 내용을 놓고 창을
// 닫는다). 소유 스레드에서 부른다.
class AssetDetailsListener {
public:
    virtual void OnAssetDetailsReleasing() noexcept = 0;

protected:
    ~AssetDetailsListener() = default;
};

// 창 내용 공장이다. 오류: 재료가 모자람 InvalidArgument·NotReady, 내용 짓기의 오류.
using AssetDetailsFactory = Delegate<Result<AssetDetailsContent>(const AssetDetailsArgs&)>;

// 에셋 세부 공장 확장이다(33.10절 3 — UE FSimpleAssetEditor가 쓰는 PropertyEditor Details 창).
// Inspector 모듈이 Startup에서 하나 등록한다. lease는 등록한 모듈의 코드 lease다(등록이 남은 동안
// 공장·release 코드를 보존한다).
//
// 사용 예(Inspector 모듈 Startup):
//   auto token = shell->Extensions().RegisterAssetDetails(
//       {.make = AssetDetailsFactory::CreateLambda(
//            [this](const AssetDetailsArgs& args) noexcept { return MakeDetails(args); }),
//        .lease = context.Lease()});
struct AssetDetailsExtension {
    AssetDetailsFactory make{};
    ModuleLease lease{};
};

} // namespace rocks::editor
