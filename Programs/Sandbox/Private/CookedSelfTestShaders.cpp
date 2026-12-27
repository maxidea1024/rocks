#include "CookedSelfTestShaders.h"

#include <AssetRuntime/ContentSignature.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <RenderBase/EngineShaderTypes.h>
#include <Renderer/RendererSharedSlots.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <UiRender/UiShaderTypes.h>
#include <stdio.h>

// 쿠킹 엔진 셰이더 라이브러리 self-test의 셰이더 호스트(Docs/Design/ShaderSystem 16.1절 SSD48)다.
namespace sandbox {

using namespace rocks;

namespace {

// 경로 버퍼 byte 수다.
constexpr usize CookedPathBytes = 4096;

SystemAllocator& CookedAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 시험 콘텐츠 프로젝트(저장소 루트 기준)와 엔진 디렉터리에서 저장소 루트, 프로젝트 쿠킹 루트
// 폴더다.
constexpr char TestContentProject[] = "Programs/Sandbox/TestContent";
constexpr char ClearCoatNormalProject[] = "Programs/Sandbox/TestContentClearCoatNormal";
constexpr char ForwardSsrProject[] = "Programs/Sandbox/TestContentForwardSsr";
constexpr char SkyCarrierProject[] = "Programs/Sandbox/SkyCarrierContent";
constexpr char LayeredProject[] = "Programs/Sandbox/TestContentLayered";
constexpr char RepositoryFromEngine[] = "/../";
constexpr char ProjectCookedFolder[] = "/Saved/Cooked/";

// root 바로 아래에 name 파일이 있는지다.
bool HasCookFile(const String& root, StringView name) noexcept {
    String path(root.GetAllocator());
    if (!path.TryAppend(root.View()) || !path.TryAppend("/") || !path.TryAppend(name)) {
        return false;
    }

    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(path.CStr(), path.View().ByteCount(),
                                                     exists) &&
           exists;
}

// 프로젝트(저장소 루트 기준)의 실행 프로파일 쿠킹 루트를 root에 둔다. 서명 봉투와
// 매니페스트가 모두 없으면 false다(배포 묶음은 봉투만 있을 수 있다).
bool FindProjectCook(const char* project, String& root) noexcept {
    char engine[CookedPathBytes];
    auto found = FindEngineDirectory(Span<char>(engine));
    if (!found) {
        return false;
    }

    root.Clear();
    if (!root.TryAppend(StringView(engine, found.Value())) ||
        !root.TryAppend(RepositoryFromEngine) || !root.TryAppend(project) ||
        !root.TryAppend(ProjectCookedFolder) ||
        !root.TryAppend(ResolveRuntimeProfile(StringView()))) {
        return false;
    }

    return HasCookFile(root, ContentEnvelopeFileName) || HasCookFile(root, CookedManifestFileName);
}

} // namespace

bool FindTestContentCook(String& root) noexcept {
    return FindProjectCook(TestContentProject, root);
}

bool FindClearCoatNormalCook(String& root) noexcept {
    return FindProjectCook(ClearCoatNormalProject, root);
}

bool FindForwardSsrCook(String& root) noexcept {
    return FindProjectCook(ForwardSsrProject, root);
}

bool FindSkyCarrierCook(String& root) noexcept {
    return FindProjectCook(SkyCarrierProject, root);
}

bool FindLayeredCook(String& root) noexcept {
    return FindProjectCook(LayeredProject, root);
}

CookedSelfTestShaders& CookedSelfTestShaders::Get() noexcept {
    static CookedSelfTestShaders shaders(CookedAllocator());
    static bool prepared = false;
    if (!prepared) {
        prepared = true;
        shaders.Prepare(nullptr);
    }

    return shaders;
}

CookedSelfTestShaders& CookedSelfTestShaders::TestContent() noexcept {
    static CookedSelfTestShaders shaders(CookedAllocator());
    static bool prepared = false;
    if (!prepared) {
        prepared = true;
        shaders.Prepare(TestContentProject);
    }

    return shaders;
}

CookedSelfTestShaders& CookedSelfTestShaders::ClearCoatNormalContent() noexcept {
    static CookedSelfTestShaders shaders(CookedAllocator());
    static bool prepared = false;
    if (!prepared) {
        prepared = true;
        shaders.Prepare(ClearCoatNormalProject);
    }

    return shaders;
}

CookedSelfTestShaders& CookedSelfTestShaders::ForwardSsrContent() noexcept {
    static CookedSelfTestShaders shaders(CookedAllocator());
    static bool prepared = false;
    if (!prepared) {
        prepared = true;
        shaders.Prepare(ForwardSsrProject);
    }

    return shaders;
}

CookedSelfTestShaders& CookedSelfTestShaders::LayeredContent() noexcept {
    static CookedSelfTestShaders shaders(CookedAllocator());
    static bool prepared = false;
    if (!prepared) {
        prepared = true;
        shaders.Prepare(LayeredProject);
    }

    return shaders;
}

CookedSelfTestShaders::CookedSelfTestShaders(Allocator& allocator) noexcept
    : allocator_(allocator), host_(allocator) {
}

bool CookedSelfTestShaders::Cooks(graphics::Backend backend) const noexcept {
    if (!ready_) {
        return false;
    }

    for (const graphics::Backend cooked : source_->Backends()) {
        if (cooked == backend) {
            return true;
        }
    }

    // 미리보기 backend(시험 콘텐츠의 OpenGL ES — Renderer 31.10절 RS8c2)도 쿠킹 형식이 있다.
    for (const graphics::Backend cooked : source_->PreviewBackends()) {
        if (cooked == backend) {
            return true;
        }
    }

    return false;
}

bool CookedSelfTestShaders::SameShippingBackends(
    const CookedSelfTestShaders& other) const noexcept {
    if (!ready_ || !other.ready_) {
        return false;
    }

    const Span<const graphics::Backend> mine = source_->Backends();
    const Span<const graphics::Backend> theirs = other.source_->Backends();
    bool same = mine.Size() == theirs.Size();
    for (usize index = 0; same && index < mine.Size(); ++index) {
        const Span<const StringView> left = source_->Formats(mine[index]);
        const Span<const StringView> right = other.source_->Formats(theirs[index]);
        same = mine[index] == theirs[index] && left.Size() == right.Size();
        for (usize format = 0; same && format < left.Size(); ++format) {
            same = left[format] == right[format];
        }
    }

    return same;
}

void CookedSelfTestShaders::Prepare(const char* project) noexcept {
    char engine[CookedPathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        snprintf(reason_, sizeof(reason_), "the engine folder was not found");
        return;
    }

    char executable[CookedPathBytes] = {};
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        snprintf(reason_, sizeof(reason_), "the executable path is not available");
        return;
    }

    const StringView profile = ResolveRuntimeProfile(StringView());
    String root(allocator_);
    if (project != nullptr) {
        if (!FindProjectCook(project, root)) {
            snprintf(reason_, sizeof(reason_),
                     "no test content cook (run asset-cook --profile=%.*s --project=%s)",
                     static_cast<int>(profile.ByteCount()), profile.Data(), project);
            return;
        }
    } else if (!ResolveCookedRoot(StringView(), StringView(engine, found.Value()), profile,
                                  ExecutableDirectoryOf(StringView(executable, executableBytes)),
                                  root)) {
        snprintf(reason_, sizeof(reason_), "the engine cooked root could not be resolved");
        return;
    }

    String path(allocator_);
    if (!path.TryAssign(root.View()) || !path.TryAppend("/") ||
        !path.TryAppend(CookedManifestFileName)) {
        snprintf(reason_, sizeof(reason_), "out of memory");
        return;
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), path.View(), CookedManifestMaxFileBytes,
                       bytes, existed) ||
        !existed) {
        snprintf(reason_, sizeof(reason_),
                 "no engine cook at %.*s (run asset-cook --engine --profile=%.*s)",
                 static_cast<int>(root.View().ByteCount()), root.View().Data(),
                 static_cast<int>(profile.ByteCount()), profile.Data());
        return;
    }

    AssetDiagnostic failure;
    auto manifest = ReadCookedManifest(allocator_, bytes.View(), &failure);
    if (!manifest) {
        snprintf(reason_, sizeof(reason_), "the cooked manifest is invalid (%s), cook again: %.*s",
                 AssetDiagnosticName(failure.code), static_cast<int>(path.View().ByteCount()),
                 path.View().Data());
        return;
    }

    // 쿠커와 같은 엔진 모듈 타입이다(타입 집합 SHA가 쿠킹 라이브러리와 같아야 한다 — RenderBase·
    // UiRender·RendererShaders 모듈이 등록하는 타입, Docs/Design/RenderBase 18.5절 9항·Renderer
    // 21.2절).
    if (!host_.Registry().Register(render::EngineShaderTypes()) ||
        !host_.Registry().Register(ui::UiShaderTypes()) ||
        !host_.Registry().Register(render::RendererShaderTypes()) ||
        !host_.Registry().RegisterVertexInputTypes(render::EngineVertexInputTypes()) ||
        !host_.Registry().RegisterVertexInputTypes(render::RendererVertexInputTypes()) ||
        // 렌더러 공유 상수 slot(View·Scene)이다 — 엔진 호스트에서는 Renderer 모듈 Startup이 서비스
        // 호스트에 등록하지만 이 호스트는 서비스가 아니다(RendererGpu가 쿠킹 셰이더로 그릴 때
        // 필요하다).
        !render::RegisterRendererSharedConstantSlots(host_.SharedConstantSlots()) ||
        !host_.Freeze()) {
        snprintf(reason_, sizeof(reason_), "the engine shader types could not be registered");
        return;
    }

    auto source = render::CookedManifestShaderLibraries::TryCreate(
        allocator_, platform::PhysicalFileSystem(), manifest.Value(), root.View());
    if (!source || !host_.AttachCookedLibraries(*source.Value())) {
        snprintf(reason_, sizeof(reason_), "the cooked shader library source could not be made");
        return;
    }

    source_ = Move(source.Value());
    ready_ = true;
}

} // namespace sandbox
