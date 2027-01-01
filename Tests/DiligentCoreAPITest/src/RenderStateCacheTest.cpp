/*
 *  Copyright 2019-2027 Diligent Graphics LLC
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

#include <cstring>
#include <functional>

#include "GPUTestingEnvironment.hpp"
#include "TestingSwapChainBase.hpp"
#include "RenderStateCache.h"
#include "RenderStateCache.hpp"
#include "FastRand.hpp"
#include "GraphicsTypesX.hpp"
#include "CallbackWrapper.hpp"
#include "ResourceLayoutTestCommon.hpp"
#include "ShaderSourceFactoryUtils.hpp"

#include "InlineShaders/RayTracingTestHLSL.h"
#include "InlineShaders/DrawCommandTestHLSL.h"
#include "InlineShaders/DrawCommandTestGLSL.h"

#include "gtest/gtest.h"

using namespace Diligent;
using namespace Diligent::Testing;

#ifdef __clang__
#    pragma clang diagnostic ignored "-Wunused-function"
#endif

namespace
{

static constexpr Uint32 ContentVersion = 987;

// Shaders for testing non-separable program binding conflict
// VS references cbPositions + cbColors, PS references only cbColors
// This can cause binding conflicts when separate_shader_objects is disabled
namespace HLSL_NonSeparable
{
const std::string NonSeparableTest_VS{
    R"(
cbuffer cbPositions
{
    float4 g_Positions[6];
}

cbuffer cbColors
{
    float4 g_Colors[3];
}

struct PSInput
{
    float4 Pos   : SV_POSITION;
    float3 Color : COLOR;
};

void main(uint VertexId : SV_VertexId, out PSInput PSIn)
{
    PSIn.Pos   = g_Positions[VertexId];
    PSIn.Color = g_Colors[VertexId % 3u].rgb;
}
)"};

const std::string NonSeparableTest_PS{
    R"(
struct PSInput
{
    float4 Pos   : SV_POSITION;
    float3 Color : COLOR;
};

cbuffer cbColors
{
    float4 g_Colors[3];
}

float4 main(in PSInput PSIn) : SV_Target
{
    return float4(PSIn.Color * g_Colors[0].a, 1.0);
}
)"};
} // namespace HLSL_NonSeparable

PipelineResourceLayoutDesc GetGraphicsPSOLayout()
{
    PipelineResourceLayoutDesc Layout;

    static constexpr ShaderResourceVariableDesc Variables[] =
        {
            {SHADER_TYPE_PIXEL, "g_Tex2D", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
        };
    static constexpr ImmutableSamplerDesc ImmutableSamplers[] =
        {
            {SHADER_TYPE_PIXEL, "g_Tex2D", SamplerDesc{}},
        };
    Layout.Variables            = Variables;
    Layout.NumVariables         = _countof(Variables);
    Layout.ImmutableSamplers    = ImmutableSamplers;
    Layout.NumImmutableSamplers = _countof(ImmutableSamplers);

    return Layout;
}

void TestDraw(IShader*                pVS,
              IShader*                pPS,
              IPipelineState*         pPSO,
              IShaderResourceBinding* pSRB,
              ITextureView*           pTexSRV,
              bool                    UseRenderPass,
              std::function<void()>   PreDraw = nullptr)
{
    VERIFY_EXPR((pVS != nullptr && pPS != nullptr) ^ (pPSO != nullptr));

    auto* pEnv       = GPUTestingEnvironment::GetInstance();
    auto* pDevice    = pEnv->GetDevice();
    auto* pCtx       = pEnv->GetDeviceContext();
    auto* pSwapChain = pEnv->GetSwapChain();

    RefCntAutoPtr<IPipelineState> _pPSO;
    if (pPSO == nullptr)
    {
        GraphicsPipelineStateCreateInfo PSOCreateInfo;

        auto& PSODesc          = PSOCreateInfo.PSODesc;
        auto& GraphicsPipeline = PSOCreateInfo.GraphicsPipeline;

        PSODesc.Name           = "Render State Cache Test";
        PSODesc.ResourceLayout = GetGraphicsPSOLayout();

        GraphicsPipeline.NumRenderTargets             = 1;
        GraphicsPipeline.RTVFormats[0]                = pSwapChain->GetDesc().ColorBufferFormat;
        GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

        PSOCreateInfo.pVS = pVS;
        PSOCreateInfo.pPS = pPS;

        pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &_pPSO);
        ASSERT_NE(_pPSO, nullptr);

        pPSO = _pPSO;
    }

    RefCntAutoPtr<IShaderResourceBinding> _pSRB;
    if (pSRB == nullptr)
    {
        pPSO->CreateShaderResourceBinding(&_pSRB);
        VERIFY_EXPR(pTexSRV != nullptr);
        IDeviceObject* ppSRVs[] = {pTexSRV, pTexSRV};
        _pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D")->SetArray(ppSRVs, 0, 2);
        pCtx->TransitionShaderResources(_pSRB);
        pSRB = _pSRB;
    }

    static FastRandFloat rnd{0, 0, 1};
    const float          ClearColor[] = {rnd(), rnd(), rnd(), rnd()};
    RenderDrawCommandReference(pSwapChain, ClearColor);

    RefCntAutoPtr<IFramebuffer> pFramebuffer;
    if (UseRenderPass)
    {
        ITextureView* pRTAttachments[] = {pSwapChain->GetCurrentBackBufferRTV()};

        FramebufferDesc FBDesc;
        FBDesc.Name            = "Render state cache test";
        FBDesc.pRenderPass     = pPSO->GetGraphicsPipelineDesc().pRenderPass;
        FBDesc.AttachmentCount = _countof(pRTAttachments);
        FBDesc.ppAttachments   = pRTAttachments;
        pDevice->CreateFramebuffer(FBDesc, &pFramebuffer);
        ASSERT_TRUE(pFramebuffer);

        BeginRenderPassAttribs RPBeginInfo;
        RPBeginInfo.pRenderPass  = FBDesc.pRenderPass;
        RPBeginInfo.pFramebuffer = pFramebuffer;

        OptimizedClearValue ClearValues[1];
        ClearValues[0].Color[0] = ClearColor[0];
        ClearValues[0].Color[1] = ClearColor[1];
        ClearValues[0].Color[2] = ClearColor[2];
        ClearValues[0].Color[3] = ClearColor[3];

        RPBeginInfo.pClearValues        = ClearValues;
        RPBeginInfo.ClearValueCount     = _countof(ClearValues);
        RPBeginInfo.StateTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
        pCtx->BeginRenderPass(RPBeginInfo);
    }
    else
    {
        ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
        pCtx->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        pCtx->ClearRenderTarget(pRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }

    pCtx->SetPipelineState(pPSO);
    pCtx->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_VERIFY);

    if (PreDraw != nullptr)
        PreDraw();

    pCtx->Draw({6, DRAW_FLAG_VERIFY_ALL});

    if (UseRenderPass)
    {
        pCtx->EndRenderPass();
    }

    pSwapChain->Present();
}

RefCntAutoPtr<ITextureView> CreateWhiteTexture()
{
    auto* pEnv = GPUTestingEnvironment::GetInstance();

    constexpr Uint32    Width  = 128;
    constexpr Uint32    Height = 128;
    std::vector<Uint32> Data(size_t{Width} * size_t{Height}, 0xFFFFFFFFu);

    auto pTex = pEnv->CreateTexture("White Texture", TEX_FORMAT_RGBA8_UNORM, BIND_SHADER_RESOURCE, 128, 128, Data.data());
    return RefCntAutoPtr<ITextureView>{pTex->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)};
}


void VerifyGraphicsShaders(IShader* pVS, IShader* pPS, ITextureView* pTexSRV)
{
    TestDraw(pVS, pPS, nullptr, nullptr, pTexSRV, false);
}

void VerifyGraphicsPSO(IPipelineState* pPSO, IShaderResourceBinding* pSRB, ITextureView* pTexSRV, bool UseRenderPass)
{
    TestDraw(nullptr, nullptr, pPSO, pSRB, pTexSRV, UseRenderPass);
}

void VerifyComputePSO(IPipelineState* pPSO, bool UseSignature = false)
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice    = pEnv->GetDevice();
    IDeviceContext*        pCtx       = pEnv->GetDeviceContext();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();

    pCtx->Flush();
    pCtx->InvalidateState();
    ComputeShaderReference(pSwapChain);

    RefCntAutoPtr<IShaderResourceBinding> pSRB;
    if (UseSignature)
    {
        auto* pSign = pPSO->GetResourceSignature(0);
        ASSERT_NE(pSign, nullptr);
        pSign->CreateShaderResourceBinding(&pSRB, true);
    }
    else
    {
        pPSO->CreateShaderResourceBinding(&pSRB, true);
    }
    ASSERT_TRUE(pSRB);

    const SwapChainDesc& SCDesc = pSwapChain->GetDesc();

    RefCntAutoPtr<IBuffer> pConstantsCB;
    {
        BufferDesc BuffDesc;
        BuffDesc.Name = "TestComputePipeline - Constants CB";
        uint4 Data{SCDesc.Width, SCDesc.Height, 256u, 256u};
        BuffDesc.Size      = sizeof(Data);
        BuffDesc.BindFlags = BIND_UNIFORM_BUFFER;
        BuffDesc.Usage     = USAGE_IMMUTABLE;
        BufferData InitialData{&Data, sizeof(Data)};
        pDevice->CreateBuffer(BuffDesc, &InitialData, &pConstantsCB);
        ASSERT_NE(pConstantsCB, nullptr);
    }

    RefCntAutoPtr<IBuffer> pCoordinateScaleBuffer;
    {
        BufferDesc BuffDesc;
        BuffDesc.Name = "TestComputePipeline - Coordinate Scale Buffer";
        std::vector<float> Data(std::max(SCDesc.Width, SCDesc.Height), 256.f);
        BuffDesc.Size              = static_cast<Uint32>(Data.size() * sizeof(float));
        BuffDesc.BindFlags         = BIND_SHADER_RESOURCE;
        BuffDesc.Usage             = USAGE_IMMUTABLE;
        BuffDesc.Mode              = BUFFER_MODE_STRUCTURED;
        BuffDesc.ElementByteStride = sizeof(float);
        BufferData InitialData{Data.data(), BuffDesc.Size};
        pDevice->CreateBuffer(BuffDesc, &InitialData, &pCoordinateScaleBuffer);
        ASSERT_NE(pCoordinateScaleBuffer, nullptr);
    }

    RefCntAutoPtr<IBuffer> pOutputBuffer;
    {
        BufferDesc BuffDesc;
        BuffDesc.Name              = "TestComputePipeline - Output Buffer";
        BuffDesc.Size              = SCDesc.Width * sizeof(float);
        BuffDesc.BindFlags         = BIND_UNORDERED_ACCESS;
        BuffDesc.Usage             = USAGE_DEFAULT;
        BuffDesc.Mode              = BUFFER_MODE_STRUCTURED;
        BuffDesc.ElementByteStride = sizeof(float);
        pDevice->CreateBuffer(BuffDesc, nullptr, &pOutputBuffer);
        ASSERT_NE(pOutputBuffer, nullptr);
    }

    RefCntAutoPtr<ITestingSwapChain> pTestingSwapChain{pSwapChain, IID_TestingSwapChain};
    ASSERT_NE(pTestingSwapChain, nullptr);
    pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "g_tex2DUAV")->Set(pTestingSwapChain->GetCurrentBackBufferUAV());
    pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "cbConstants")->Set(pConstantsCB);
    pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "g_CoordinateScaleBuffer")->Set(pCoordinateScaleBuffer->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE));
    pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "g_OutputBuffer")->Set(pOutputBuffer->GetDefaultView(BUFFER_VIEW_UNORDERED_ACCESS));

    pCtx->SetPipelineState(pPSO);
    pCtx->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    DispatchComputeAttribs DispatchAttribs;
    DispatchAttribs.ThreadGroupCountX = (SCDesc.Width + 15) / 16;
    DispatchAttribs.ThreadGroupCountY = (SCDesc.Height + 15) / 16;
    pCtx->DispatchCompute(DispatchAttribs);

    pSwapChain->Present();
}

RefCntAutoPtr<IRenderStateCache> CreateCache(IRenderDevice*                   pDevice,
                                             bool                             HotReload,
                                             bool                             OptimizeGLShaders,
                                             IDataBlob*                       pCacheData           = nullptr,
                                             IShaderSourceInputStreamFactory* pShaderReloadFactory = nullptr)
{
    RenderStateCacheCreateInfo CacheCI{
        pDevice,
        GPUTestingEnvironment::GetInstance()->GetArchiverFactory(),
        RENDER_STATE_CACHE_LOG_LEVEL_VERBOSE,
        RENDER_STATE_CACHE_FILE_HASH_MODE_BY_CONTENT,
        HotReload,
        OptimizeGLShaders,
        pShaderReloadFactory,
    };

    RefCntAutoPtr<IRenderStateCache> pCache;
    CreateRenderStateCache(CacheCI, &pCache);

    if (pCacheData != nullptr)
        pCache->Load(pCacheData, ContentVersion);

    return pCache;
}

RefCntAutoPtr<IRenderStateCache> CreateCache(IRenderDevice*                   pDevice,
                                             bool                             HotReload,
                                             IDataBlob*                       pCacheData           = nullptr,
                                             IShaderSourceInputStreamFactory* pShaderReloadFactory = nullptr)
{
    constexpr bool OptimizeGLShaders = true;
    return CreateCache(pDevice, HotReload, OptimizeGLShaders, pCacheData, pShaderReloadFactory);
}

void CreateShader(IRenderStateCache*      pCache,
                  const ShaderCreateInfo& ShaderCI,
                  bool                    PresentInCache,
                  RefCntAutoPtr<IShader>& pShader)
{
    auto* const pEnv    = GPUTestingEnvironment::GetInstance();
    auto* const pDevice = pEnv->GetDevice();

    if (pCache != nullptr)
    {
        EXPECT_EQ(pCache->CreateShader(ShaderCI, &pShader), PresentInCache);
    }
    else
    {
        pDevice->CreateShader(ShaderCI, &pShader);
        EXPECT_EQ(PresentInCache, false);
    }
    ASSERT_TRUE(pShader);
}

void CreateShader(IRenderStateCache*               pCache,
                  IShaderSourceInputStreamFactory* pShaderSourceFactory,
                  SHADER_TYPE                      Type,
                  SHADER_COMPILE_FLAGS             CompileFlags,
                  const char*                      Name,
                  const char*                      Path,
                  bool                             PresentInCache,
                  RefCntAutoPtr<IShader>&          pShader)
{
    auto* const pEnv = GPUTestingEnvironment::GetInstance();

    ShaderCreateInfo ShaderCI;
    ShaderCI.pShaderSourceStreamFactory     = pShaderSourceFactory;
    ShaderCI.SourceLanguage                 = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler                 = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);
    ShaderCI.CompileFlags                   = CompileFlags;
    ShaderCI.WebGPUEmulatedArrayIndexSuffix = "_";

    constexpr ShaderMacro Macros[] = {{"EXTERNAL_MACROS", "2"}};
    ShaderCI.Macros                = {Macros, _countof(Macros)};
    ShaderCI.Desc                  = {Name, Type, true};
    ShaderCI.FilePath              = Path;

    CreateShader(pCache, ShaderCI, PresentInCache, pShader);
}

void CreateGraphicsShaders(IRenderStateCache*               pCache,
                           IShaderSourceInputStreamFactory* pShaderSourceFactory,
                           SHADER_COMPILE_FLAGS             CompileFlags,
                           RefCntAutoPtr<IShader>&          pVS,
                           RefCntAutoPtr<IShader>&          pPS,
                           bool                             PresentInCache,
                           const char*                      VSPath = nullptr,
                           const char*                      PSPath = nullptr)
{
    CreateShader(pCache, pShaderSourceFactory, SHADER_TYPE_VERTEX, CompileFlags,
                 "RenderStateCache - VS", VSPath != nullptr ? VSPath : "VertexShader.vsh",
                 PresentInCache, pVS);
    ASSERT_TRUE(pVS);

    CreateShader(pCache, pShaderSourceFactory, SHADER_TYPE_PIXEL, CompileFlags,
                 "RenderStateCache - PS", VSPath != nullptr ? PSPath : "PixelShader.psh",
                 PresentInCache, pPS);
    ASSERT_TRUE(pPS);
}


void CreateComputeShader(IRenderStateCache*               pCache,
                         IShaderSourceInputStreamFactory* pShaderSourceFactory,
                         SHADER_COMPILE_FLAGS             CompileFlags,
                         RefCntAutoPtr<IShader>&          pCS,
                         bool                             PresentInCache)
{
    CompileFlags |= SHADER_COMPILE_FLAG_HLSL_TO_SPIRV_VIA_GLSL;
    CreateShader(pCache, pShaderSourceFactory, SHADER_TYPE_COMPUTE, CompileFlags,
                 "RenderStateCache - CS", "ComputeShader.csh",
                 PresentInCache, pCS);
}

void TestArchivingShaders(bool CompileAsync)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    auto pTexSRV = CreateWhiteTexture();

    const SHADER_COMPILE_FLAGS CompileFlags = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;
    for (Uint32 OptimizeGLShaders = pDevice->GetDeviceInfo().IsGLDevice() ? 0 : 1; OptimizeGLShaders < 2; ++OptimizeGLShaders)
    {
        for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
        {
            RefCntAutoPtr<IDataBlob> pData;
            for (Uint32 pass = 0; pass < 3; ++pass)
            {
                // 0: empty cache
                // 1: loaded cache
                // 2: reloaded cache (loaded -> stored -> loaded)

                auto pCache = CreateCache(pDevice, HotReload, OptimizeGLShaders, pData);
                ASSERT_TRUE(pCache);

                {
                    RefCntAutoPtr<IShader> pVS, pPS;
                    CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS, pPS, pData != nullptr);
                    ASSERT_NE(pVS, nullptr);
                    ASSERT_NE(pPS, nullptr);

                    VerifyGraphicsShaders(pVS, pPS, pTexSRV);

                    RefCntAutoPtr<IShader> pVS2, pPS2;
                    CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS2, pPS2, true);
                    EXPECT_EQ(pVS, pVS2);
                    EXPECT_EQ(pPS, pPS);
                }

                {
                    RefCntAutoPtr<IShader> pVS, pPS;
                    CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS, pPS, true);
                    EXPECT_NE(pVS, nullptr);
                    EXPECT_NE(pPS, nullptr);
                }

                {
                    RefCntAutoPtr<IShader> pCS;
                    CreateComputeShader(pCache, pShaderSourceFactory, CompileFlags, pCS, pData != nullptr);
                    EXPECT_NE(pCS, nullptr);
                }

                pData.Release();
                pCache->WriteToBlob(ContentVersion, &pData);

                if (HotReload)
                    EXPECT_EQ(pCache->Reload(), 0u);
            }
        }
    }
}

TEST(RenderStateCacheTest, CreateShaders)
{
    TestArchivingShaders(false);
}

TEST(RenderStateCacheTest, CreateShaders_Async)
{
    TestArchivingShaders(true);
}

TEST(RenderStateCacheTest, IncludeResolutionByContent)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    GPUTestingEnvironment::ScopedReset AutoReset;

    static constexpr Char MainSource[] =
        "#include \"Nested/Types.hlsli\"\n"
        "float4 main() : SV_Target\n"
        "{\n"
        "    return GetColor();\n"
        "}\n";
    static constexpr Char TypesSource[] =
        "#include \"Local.hlsli\"\n"
        "#include <System.hlsli>\n"
        "#include \"Fallback.hlsli\"\n"
        "float4 GetColor()\n"
        "{\n"
        "    return LOCAL_COLOR + SYSTEM_COLOR + FALLBACK_COLOR;\n"
        "}\n";

    auto CreateFactory = [](const Char* LocalSource,
                            const Char* SystemSource,
                            const Char* FallbackSource,
                            const Char* LocalDecoy,
                            const Char* SystemDecoy) {
        const MemoryShaderSourceFileInfo Sources[] = {
            {"Shaders/Main.hlsl", MainSource},
            {"Shaders/Nested/Types.hlsli", TypesSource},
            {"Shaders/Nested/Local.hlsli", LocalSource},
            {"Local.hlsli", LocalDecoy},
            {"Shaders/Nested/System.hlsli", SystemDecoy},
            {"System.hlsli", SystemSource},
            {"Fallback.hlsli", FallbackSource},
        };
        return CreateMemoryShaderSourceFactory({Sources, _countof(Sources), false});
    };

    static constexpr Char LocalSource0[]    = "#define LOCAL_COLOR float4(1.0, 0.0, 0.0, 0.0)\n";
    static constexpr Char LocalSource1[]    = "#define LOCAL_COLOR float4(0.5, 0.0, 0.0, 0.0)\n";
    static constexpr Char SystemSource0[]   = "#define SYSTEM_COLOR float4(0.0, 1.0, 0.0, 0.0)\n";
    static constexpr Char SystemSource1[]   = "#define SYSTEM_COLOR float4(0.0, 0.5, 0.0, 0.0)\n";
    static constexpr Char FallbackSource0[] = "#define FALLBACK_COLOR float4(0.0, 0.0, 1.0, 1.0)\n";
    static constexpr Char FallbackSource1[] = "#define FALLBACK_COLOR float4(0.0, 0.0, 0.5, 1.0)\n";
    static constexpr Char LocalDecoy0[]     = "#error The search path must not be used when the local source exists: 0\n";
    static constexpr Char LocalDecoy1[]     = "#error The search path must not be used when the local source exists: 1\n";
    static constexpr Char SystemDecoy0[]    = "#error A system include must not be resolved relative to its includer: 0\n";
    static constexpr Char SystemDecoy1[]    = "#error A system include must not be resolved relative to its includer: 1\n";

    auto pCache = CreateCache(pDevice, false);
    ASSERT_NE(pCache, nullptr);

    auto CreateCachedShader = [&](IShaderSourceInputStreamFactory* pFactory,
                                  bool                             PresentInCache) {
        ShaderCreateInfo ShaderCI;
        ShaderCI.Desc                           = {"RenderStateCache include resolution test", SHADER_TYPE_PIXEL, true};
        ShaderCI.FilePath                       = "Shaders/Main.hlsl";
        ShaderCI.EntryPoint                     = "main";
        ShaderCI.SourceLanguage                 = SHADER_SOURCE_LANGUAGE_HLSL;
        ShaderCI.ShaderCompiler                 = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);
        ShaderCI.WebGPUEmulatedArrayIndexSuffix = "_";
        ShaderCI.pShaderSourceStreamFactory     = pFactory;

        RefCntAutoPtr<IShader> pShader;
        CreateShader(pCache, ShaderCI, PresentInCache, pShader);
        EXPECT_EQ(pShader->GetStatus(true), SHADER_STATUS_READY);
        return pShader;
    };

    auto pFactory0 = CreateFactory(LocalSource0, SystemSource0, FallbackSource0, LocalDecoy0, SystemDecoy0);
    auto pShader0  = CreateCachedShader(pFactory0, false);

    // Neither decoy is selected, so changing them must not affect the content hash.
    auto pFactory1 = CreateFactory(LocalSource0, SystemSource0, FallbackSource0, LocalDecoy1, SystemDecoy1);
    auto pShader1  = CreateCachedShader(pFactory1, true);
    EXPECT_EQ(pShader1, pShader0);

    // Every selected include contributes to the content hash.
    auto pFactory2 = CreateFactory(LocalSource1, SystemSource0, FallbackSource0, LocalDecoy1, SystemDecoy1);
    auto pShader2  = CreateCachedShader(pFactory2, false);
    EXPECT_NE(pShader2, pShader1);

    auto pFactory3 = CreateFactory(LocalSource1, SystemSource1, FallbackSource0, LocalDecoy1, SystemDecoy1);
    auto pShader3  = CreateCachedShader(pFactory3, false);
    EXPECT_NE(pShader3, pShader2);

    auto pFactory4 = CreateFactory(LocalSource1, SystemSource1, FallbackSource1, LocalDecoy1, SystemDecoy1);
    auto pShader4  = CreateCachedShader(pFactory4, false);
    EXPECT_NE(pShader4, pShader3);
}

void TestBrokenShader(bool CompileAsync)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    GPUTestingEnvironment::ScopedReset AutoReset;

    constexpr char NotASource[] = "Not a shader source";

    for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
    {
        auto pCache = CreateCache(pDevice, HotReload);
        ASSERT_TRUE(pCache);

        ShaderCreateInfo ShaderCI;
        ShaderCI.Source       = NotASource;
        ShaderCI.SourceLength = sizeof(NotASource);
        ShaderCI.CompileFlags = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

        constexpr ShaderMacro Macros[] = {{"EXTERNAL_MACROS", "2"}};
        ShaderCI.Macros                = {Macros, _countof(Macros)};
        ShaderCI.Desc                  = {"Broken shader", SHADER_TYPE_VERTEX, true};
        RefCntAutoPtr<IShader> pShader;
        pEnv->SetErrorAllowance(6, "\n\nNo worries, testing broken shader...\n\n");
        EXPECT_FALSE(pCache->CreateShader(ShaderCI, &pShader));
        if (CompileAsync)
        {
            EXPECT_NE(pShader, nullptr);
            EXPECT_EQ(pShader->GetStatus(true), SHADER_STATUS_FAILED);
        }
        else
        {
            EXPECT_EQ(pShader, nullptr);
        }

        // A lookup miss still counts when compilation fails.
        RenderStateCacheStats Stats;
        pCache->GetStats(Stats);
        EXPECT_EQ(Stats.Shaders.NumMisses, 1u);

        if (HotReload)
            EXPECT_EQ(pCache->Reload(), 0u);
    }
}


TEST(RenderStateCacheTest, BrokenShader)
{
    TestBrokenShader(false);
}

TEST(RenderStateCacheTest, BrokenShader_Async)
{
    TestBrokenShader(true);
}

RefCntAutoPtr<IRenderPass> CreateRenderPass(TEXTURE_FORMAT ColorBufferFormat)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    RenderPassAttachmentDesc Attachments[1];
    Attachments[0].Format       = ColorBufferFormat;
    Attachments[0].InitialState = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].FinalState   = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].LoadOp       = ATTACHMENT_LOAD_OP_CLEAR;
    Attachments[0].StoreOp      = ATTACHMENT_STORE_OP_STORE;

    constexpr AttachmentReference RTAttachmentRefs0[] =
        {
            {0, RESOURCE_STATE_RENDER_TARGET},
        };
    SubpassDesc Subpasses[1];
    Subpasses[0].RenderTargetAttachmentCount = _countof(RTAttachmentRefs0);
    Subpasses[0].pRenderTargetAttachments    = RTAttachmentRefs0;

    RenderPassDesc RPDesc;
    RPDesc.Name            = "Render State Cache Test";
    RPDesc.AttachmentCount = _countof(Attachments);
    RPDesc.pAttachments    = Attachments;
    RPDesc.SubpassCount    = _countof(Subpasses);
    RPDesc.pSubpasses      = Subpasses;

    RefCntAutoPtr<IRenderPass> pRenderPass;
    pDevice->CreateRenderPass(RPDesc, &pRenderPass);
    return pRenderPass;
}

void CreateGraphicsPSO(IRenderStateCache* pCache, bool PresentInCache, IShader* pVS, IShader* pPS, bool UseRenderPass, bool CompileAsync, IPipelineState** ppPSO)
{
    auto* pEnv       = GPUTestingEnvironment::GetInstance();
    auto* pSwapChain = pEnv->GetSwapChain();

    GraphicsPipelineStateCreateInfo PsoCI;
    PsoCI.PSODesc.Name = "Render State Cache Test";

    PsoCI.Flags = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

    PsoCI.pVS = pVS;
    PsoCI.pPS = pPS;

    const auto ColorBufferFormat = pSwapChain->GetDesc().ColorBufferFormat;

    RefCntAutoPtr<IRenderPass> pRenderPass;
    if (UseRenderPass)
    {
        pRenderPass = CreateRenderPass(ColorBufferFormat);
        ASSERT_NE(pRenderPass, nullptr);
        PsoCI.GraphicsPipeline.pRenderPass = pRenderPass;
    }
    else
    {
        PsoCI.GraphicsPipeline.NumRenderTargets = 1;
        PsoCI.GraphicsPipeline.RTVFormats[0]    = ColorBufferFormat;
    }

    PsoCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

    PsoCI.PSODesc.ResourceLayout = GetGraphicsPSOLayout();

    if (pCache != nullptr)
    {
        bool PSOFound = pCache->CreateGraphicsPipelineState(PsoCI, ppPSO);
        if (!CompileAsync)
            EXPECT_EQ(PSOFound, PresentInCache);
    }
    else
    {
        EXPECT_FALSE(PresentInCache);
        pEnv->GetDevice()->CreateGraphicsPipelineState(PsoCI, ppPSO);
        ASSERT_NE(*ppPSO, nullptr);
    }

    if (*ppPSO != nullptr && (*ppPSO)->GetStatus() == PIPELINE_STATE_STATUS_READY)
    {
        const auto& Desc = (*ppPSO)->GetDesc();
        EXPECT_EQ(PsoCI.PSODesc, Desc);

        if (UseRenderPass)
        {
            auto* _pRenderPass = (*ppPSO)->GetGraphicsPipelineDesc().pRenderPass;
            ASSERT_NE(_pRenderPass, nullptr);
            EXPECT_EQ(_pRenderPass->GetDesc(), pRenderPass->GetDesc());
        }
    }
}

// The first request for a pipeline and its shaders must resolve exactly once,
// even if the pipeline lookup is deferred until its shaders are ready.
void VerifyFirstPipelineLookups(IRenderStateCache* pCache, Uint32 NumShaders, bool Loaded)
{
    RenderStateCacheStats Stats;
    pCache->GetStats(Stats);
    EXPECT_EQ(Stats.Shaders.NumMemoryHits, 0u);
    EXPECT_EQ(Stats.Shaders.NumArchiveHits, Loaded ? NumShaders : 0u);
    EXPECT_EQ(Stats.Shaders.NumMisses, Loaded ? 0u : NumShaders);
    EXPECT_EQ(Stats.Pipelines.NumMemoryHits, 0u);
    EXPECT_EQ(Stats.Pipelines.NumArchiveHits, Loaded ? 1u : 0u);
    EXPECT_EQ(Stats.Pipelines.NumMisses, Loaded ? 0u : 1u);
}

void TestGraphicsPSO(bool UseRenderPass, bool CompileAsync = false)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();
    auto* pCtx    = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    SHADER_COMPILE_FLAGS CompileFlags = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    RefCntAutoPtr<IShader> pUncachedVS, pUncachedPS;
    CreateGraphicsShaders(nullptr, pShaderSourceFactory, CompileFlags, pUncachedVS, pUncachedPS, false, "VertexShader2.vsh", "PixelShader2.psh");
    ASSERT_NE(pUncachedVS, nullptr);
    ASSERT_NE(pUncachedPS, nullptr);

    RefCntAutoPtr<IPipelineState> pRefPSO;
    CreateGraphicsPSO(nullptr, false, pUncachedVS, pUncachedPS, UseRenderPass, /*CompileAsync = */ false, &pRefPSO);
    ASSERT_NE(pRefPSO, nullptr);

    auto pTexSRV = CreateWhiteTexture();

    RefCntAutoPtr<IShaderResourceBinding> pRefSRB;
    pRefPSO->CreateShaderResourceBinding(&pRefSRB);
    IDeviceObject* ppSRVs[] = {pTexSRV, pTexSRV};
    pRefSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D")->SetArray(ppSRVs, 0, 2);
    pCtx->TransitionShaderResources(pRefSRB);

    for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
    {
        RefCntAutoPtr<IDataBlob> pData;
        for (Uint32 pass = 0; pass < 3; ++pass)
        {
            // 0: empty cache
            // 1: loaded cache
            // 2: reloaded cache (loaded -> stored -> loaded)

            auto pCache = CreateCache(pDevice, HotReload, pData);
            ASSERT_TRUE(pCache);

            RefCntAutoPtr<IShader> pVS1, pPS1;
            CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS1, pPS1, pData != nullptr);
            ASSERT_NE(pVS1, nullptr);
            ASSERT_NE(pPS1, nullptr);

            RefCntAutoPtr<IPipelineState> pPSO;
            CreateGraphicsPSO(pCache, pData != nullptr, pVS1, pPS1, UseRenderPass, CompileAsync, &pPSO);
            ASSERT_NE(pPSO, nullptr);
            ASSERT_EQ(pPSO->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
            VerifyFirstPipelineLookups(pCache, 2, pData != nullptr);
            EXPECT_TRUE(pRefPSO->IsCompatibleWith(pPSO));
            EXPECT_TRUE(pPSO->IsCompatibleWith(pRefPSO));

            VerifyGraphicsPSO(pPSO, nullptr, pTexSRV, UseRenderPass);
            VerifyGraphicsPSO(pPSO, pRefSRB, nullptr, UseRenderPass);

            // Clearing statistics preserves the live shaders and pipeline.
            pCache->ClearStats();
            {
                RefCntAutoPtr<IShader> pVS2, pPS2;
                CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS2, pPS2, true);
                EXPECT_EQ(pVS1, pVS2);
                EXPECT_EQ(pPS1, pPS2);

                RefCntAutoPtr<IPipelineState> pPSO2;
                CreateGraphicsPSO(pCache, true, pVS1, pPS1, UseRenderPass, CompileAsync, &pPSO2);
                ASSERT_NE(pPSO2, nullptr);
                ASSERT_EQ(pPSO2->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
                if (!CompileAsync)
                {
                    EXPECT_EQ(pPSO, pPSO2);
                }
            }

            RenderStateCacheStats Stats;
            pCache->GetStats(Stats);
            EXPECT_EQ(Stats.Shaders.NumMemoryHits, 2u);
            EXPECT_EQ(Stats.Shaders.NumArchiveHits, 0u);
            EXPECT_EQ(Stats.Shaders.NumMisses, 0u);
            EXPECT_EQ(Stats.Pipelines.NumMemoryHits, 1u);
            EXPECT_EQ(Stats.Pipelines.NumArchiveHits, 0u);
            EXPECT_EQ(Stats.Pipelines.NumMisses, 0u);

            if (!HotReload)
            {
                RefCntAutoPtr<IPipelineState> pPSO2;
                CreateGraphicsPSO(pCache, pData != nullptr, pUncachedVS, pUncachedPS, UseRenderPass, CompileAsync, &pPSO2);
                ASSERT_NE(pPSO2, nullptr);
                ASSERT_EQ(pPSO2->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
                EXPECT_TRUE(pRefPSO->IsCompatibleWith(pPSO2));
                EXPECT_TRUE(pPSO2->IsCompatibleWith(pRefPSO));
                VerifyGraphicsPSO(pPSO2, nullptr, pTexSRV, UseRenderPass);
                VerifyGraphicsPSO(pPSO2, pRefSRB, nullptr, UseRenderPass);
            }

            pData.Release();
            pCache->WriteToBlob(pass == 0 ? ContentVersion : ~0u, &pData);

            if (HotReload)
                EXPECT_EQ(pCache->Reload(), 0u);

            pCache->Reset();
            pCache->GetStats(Stats);
            EXPECT_EQ(Stats.Shaders.NumMemoryHits, 0u);
            EXPECT_EQ(Stats.Shaders.NumArchiveHits, 0u);
            EXPECT_EQ(Stats.Shaders.NumMisses, 0u);
            EXPECT_EQ(Stats.Pipelines.NumMemoryHits, 0u);
            EXPECT_EQ(Stats.Pipelines.NumArchiveHits, 0u);
            EXPECT_EQ(Stats.Pipelines.NumMisses, 0u);
        }
    }
}

void TestWebGPUEntryPoints(bool LoadShadersFromArchive, bool MultipleEntryPoints)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice())
        GTEST_SKIP() << "WGSL entry points require WebGPU";
    if (pEnv->GetArchiverFactory() == nullptr)
        GTEST_SKIP() << "Archiver library is not loaded";

    GPUTestingEnvironment::ScopedReset AutoReset;

    const SHADER_TYPE ShaderTypes[] = {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL, SHADER_TYPE_COMPUTE};
    const char*       EntryPoints[] = {"vertexMain", "fragmentMain", "computeMain"};
    const char*       Sources[]     = {
        "@vertex fn vertexMain() -> @builtin(position) vec4f { return vec4f(0.0, 0.0, 0.0, 1.0); }",
        "@fragment fn fragmentMain() -> @location(0) vec4f { return vec4f(1.0); }",
        "@compute @workgroup_size(1) fn computeMain() {}",
    };
    const char* OtherEntryPoints[] = {
        "@group(0) @binding(0) var<uniform> unusedValue: vec4f;\n"
        "@vertex fn unusedVertex() -> @builtin(position) vec4f { return unusedValue; }\n",
        "@group(0) @binding(0) var<uniform> unusedValue: vec4f;\n"
        "@fragment fn unusedFragment() -> @location(0) vec4f { return unusedValue; }\n",
        "@group(0) @binding(0) var<storage, read_write> unusedValue: array<u32>;\n"
        "@compute @workgroup_size(1) fn unusedCompute() { unusedValue[0] = 1u; }\n",
    };

    std::string      ShaderSources[_countof(ShaderTypes)];
    ShaderCreateInfo ShaderCIs[_countof(ShaderTypes)];
    for (Uint32 i = 0; i < _countof(ShaderTypes); ++i)
    {
        // Put another entry point of the same stage first, so inferring a single
        // entry point or selecting the first one cannot replace the selected name.
        ShaderSources[i] = MultipleEntryPoints ? OtherEntryPoints[i] : "";
        ShaderSources[i] += Sources[i];
        ShaderCIs[i].Desc           = {EntryPoints[i], ShaderTypes[i]};
        ShaderCIs[i].SourceLanguage = SHADER_SOURCE_LANGUAGE_WGSL;
        ShaderCIs[i].Source         = ShaderSources[i].c_str();
        ShaderCIs[i].EntryPoint     = EntryPoints[i];
    }

    RefCntAutoPtr<IDataBlob> pData;
    if (LoadShadersFromArchive)
    {
        // Save shaders without a PSO. Reloading them must exercise device-shader
        // reserialization when the PSO is first added to the new cache.
        auto pCache = CreateCache(pDevice, false);
        ASSERT_NE(nullptr, pCache);
        for (const auto& ShaderCI : ShaderCIs)
        {
            RefCntAutoPtr<IShader> pShader;
            EXPECT_FALSE(pCache->CreateShader(ShaderCI, &pShader));
            ASSERT_NE(nullptr, pShader);
            ASSERT_EQ(SHADER_STATUS_READY, pShader->GetStatus());
        }
        ASSERT_TRUE(pCache->WriteToBlob(ContentVersion, &pData));
        ASSERT_NE(nullptr, pData);
    }

    for (Uint32 Pass = 0; Pass < 2; ++Pass)
    {
        SCOPED_TRACE(Pass);
        auto pCache = CreateCache(pDevice, false, pData);
        ASSERT_NE(nullptr, pCache);

        RefCntAutoPtr<IShader> Shaders[_countof(ShaderTypes)];
        for (Uint32 i = 0; i < _countof(ShaderTypes); ++i)
        {
            if (LoadShadersFromArchive)
                EXPECT_TRUE(pCache->CreateShader(ShaderCIs[i], &Shaders[i]));
            else
                pDevice->CreateShader(ShaderCIs[i], &Shaders[i]);
            ASSERT_NE(nullptr, Shaders[i]);
            ASSERT_EQ(SHADER_STATUS_READY, Shaders[i]->GetStatus());
        }

        GraphicsPipelineStateCreateInfo GraphicsCI;
        GraphicsCI.PSODesc.Name                                  = "RenderStateCache - WGSL Graphics";
        GraphicsCI.GraphicsPipeline.NumRenderTargets             = 1;
        GraphicsCI.GraphicsPipeline.RTVFormats[0]                = pEnv->GetSwapChain()->GetDesc().ColorBufferFormat;
        GraphicsCI.GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        GraphicsCI.GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;
        GraphicsCI.pVS                                           = Shaders[0];
        GraphicsCI.pPS                                           = Shaders[1];

        RefCntAutoPtr<IPipelineState> pGraphicsPSO;
        EXPECT_EQ(Pass != 0, pCache->CreateGraphicsPipelineState(GraphicsCI, &pGraphicsPSO));
        ASSERT_NE(nullptr, pGraphicsPSO);
        ASSERT_EQ(PIPELINE_STATE_STATUS_READY, pGraphicsPSO->GetStatus());

        ComputePipelineStateCreateInfo ComputeCI;
        ComputeCI.PSODesc.Name         = "RenderStateCache - WGSL Compute";
        ComputeCI.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;
        ComputeCI.pCS                  = Shaders[2];

        RefCntAutoPtr<IPipelineState> pComputePSO;
        EXPECT_EQ(Pass != 0, pCache->CreateComputePipelineState(ComputeCI, &pComputePSO));
        ASSERT_NE(nullptr, pComputePSO);
        ASSERT_EQ(PIPELINE_STATE_STATUS_READY, pComputePSO->GetStatus());

        // Only the unused entry points access resources. Selecting one of them
        // while serializing would change the restored pipeline's resource layout.
        for (IPipelineState* pPSO : {pGraphicsPSO.RawPtr(), pComputePSO.RawPtr()})
        {
            for (Uint32 i = 0; i < pPSO->GetResourceSignatureCount(); ++i)
            {
                if (auto* pSignature = pPSO->GetResourceSignature(i))
                    EXPECT_EQ(0u, pSignature->GetDesc().NumResources);
            }
        }

        // A ready device PSO alone is insufficient: serialization failures are
        // caught by the cache. Require archive hits after destroying this cache.
        RefCntAutoPtr<IDataBlob> pNextData;
        ASSERT_TRUE(pCache->WriteToBlob(ContentVersion, &pNextData));
        ASSERT_NE(nullptr, pNextData);
        pData = std::move(pNextData);
    }
}

TEST(RenderStateCacheTest, WebGPUEntryPoints_DeviceShaders)
{
    TestWebGPUEntryPoints(/*LoadShadersFromArchive = */ false, /*MultipleEntryPoints = */ false);
}

TEST(RenderStateCacheTest, WebGPUEntryPoints_ArchivedShaders)
{
    TestWebGPUEntryPoints(/*LoadShadersFromArchive = */ true, /*MultipleEntryPoints = */ false);
}

TEST(RenderStateCacheTest, WebGPUEntryPoints_MultipleDeviceShaders)
{
    TestWebGPUEntryPoints(/*LoadShadersFromArchive = */ false, /*MultipleEntryPoints = */ true);
}

TEST(RenderStateCacheTest, WebGPUEntryPoints_MultipleArchivedShaders)
{
    TestWebGPUEntryPoints(/*LoadShadersFromArchive = */ true, /*MultipleEntryPoints = */ true);
}

void TestWebGPUEntryPointCacheIdentity(bool ReloadableShaders)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice())
        GTEST_SKIP() << "WGSL entry points require WebGPU";
    if (pEnv->GetArchiverFactory() == nullptr)
        GTEST_SKIP() << "Archiver library is not loaded";

    GPUTestingEnvironment::ScopedReset AutoReset;

    const SHADER_TYPE ShaderTypes[] = {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL, SHADER_TYPE_COMPUTE};
    const char*       ShaderNames[] = {"Entry point identity VS", "Entry point identity PS", "Entry point identity CS"};
    // Entry names also cover ambiguous concatenation: a + bc == ab + c.
    const char* EntryPoints[][2] = {
        {"a", "ab"},
        {"bc", "c"},
        {"computeA", "computeB"},
    };
    const char* ResourceNames[][2] = {
        {"vertexValueA", "vertexValueB"},
        {"fragmentValueA", "fragmentValueB"},
        {"computeValueA", "computeValueB"},
    };
    const char* Sources[] = {
        "@group(0) @binding(0) var<uniform> vertexValueA: vec4f;\n"
        "@group(0) @binding(1) var<uniform> vertexValueB: vec4f;\n"
        "@vertex fn a() -> @builtin(position) vec4f { return vertexValueA; }\n"
        "@vertex fn ab() -> @builtin(position) vec4f { return vertexValueB; }\n",
        "@group(0) @binding(0) var<uniform> fragmentValueA: vec4f;\n"
        "@group(0) @binding(1) var<uniform> fragmentValueB: vec4f;\n"
        "@fragment fn bc() -> @location(0) vec4f { return fragmentValueA; }\n"
        "@fragment fn c() -> @location(0) vec4f { return fragmentValueB; }\n",
        "@group(0) @binding(0) var<storage, read_write> computeValueA: array<u32>;\n"
        "@group(0) @binding(1) var<storage, read_write> computeValueB: array<u32>;\n"
        "@compute @workgroup_size(1) fn computeA() { computeValueA[0] = 1u; }\n"
        "@compute @workgroup_size(1) fn computeB() { computeValueB[0] = 2u; }\n",
    };

    auto VerifyResources = [](IPipelineState* pPSO, const char* FirstResource, const char* SecondResource = nullptr) {
        ASSERT_EQ(1u, pPSO->GetResourceSignatureCount());
        auto* pSignature = pPSO->GetResourceSignature(0);
        ASSERT_NE(nullptr, pSignature);
        const auto& Desc = pSignature->GetDesc();
        ASSERT_EQ(SecondResource != nullptr ? 2u : 1u, Desc.NumResources);
        bool FoundFirst  = false;
        bool FoundSecond = false;
        for (Uint32 i = 0; i < Desc.NumResources; ++i)
        {
            FoundFirst |= std::strcmp(Desc.Resources[i].Name, FirstResource) == 0;
            FoundSecond |= SecondResource != nullptr && std::strcmp(Desc.Resources[i].Name, SecondResource) == 0;
        }
        EXPECT_TRUE(FoundFirst);
        EXPECT_EQ(SecondResource != nullptr, FoundSecond);
    };

    RefCntAutoPtr<IDataBlob> pData;
    for (Uint32 Pass = 0; Pass < 2; ++Pass)
    {
        SCOPED_TRACE(Pass);
        auto pCache = CreateCache(pDevice, ReloadableShaders, pData);
        ASSERT_NE(nullptr, pCache);

        RefCntAutoPtr<IShader> Shaders[_countof(ShaderTypes)][2];
        for (Uint32 Stage = 0; Stage < _countof(ShaderTypes); ++Stage)
        {
            for (Uint32 Entry = 0; Entry < 2; ++Entry)
            {
                ShaderCreateInfo ShaderCI;
                ShaderCI.Desc           = {ShaderNames[Stage], ShaderTypes[Stage]};
                ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_WGSL;
                ShaderCI.Source         = Sources[Stage];
                ShaderCI.EntryPoint     = EntryPoints[Stage][Entry];
                if (ReloadableShaders)
                    EXPECT_EQ(Pass != 0, pCache->CreateShader(ShaderCI, &Shaders[Stage][Entry]));
                else
                    pDevice->CreateShader(ShaderCI, &Shaders[Stage][Entry]);
                ASSERT_NE(nullptr, Shaders[Stage][Entry]);
                ASSERT_EQ(SHADER_STATUS_READY, Shaders[Stage][Entry]->GetStatus());
            }

            // The entry point is the only executable distinction: hashing the
            // complete WGSL module alone must not identify these as one shader.
            const void* Bytecode[2] = {};
            Uint64      Sizes[2]    = {};
            for (Uint32 Entry = 0; Entry < 2; ++Entry)
                Shaders[Stage][Entry]->GetBytecode(&Bytecode[Entry], Sizes[Entry]);
            ASSERT_NE(nullptr, Bytecode[0]);
            ASSERT_NE(nullptr, Bytecode[1]);
            ASSERT_EQ(Sizes[0], Sizes[1]);
            EXPECT_EQ(0, std::memcmp(Bytecode[0], Bytecode[1], static_cast<size_t>(Sizes[0])));
        }

        GraphicsPipelineStateCreateInfo GraphicsCI;
        GraphicsCI.PSODesc.Name                                  = "RenderStateCache - entry point identity graphics";
        GraphicsCI.GraphicsPipeline.NumRenderTargets             = 1;
        GraphicsCI.GraphicsPipeline.RTVFormats[0]                = pEnv->GetSwapChain()->GetDesc().ColorBufferFormat;
        GraphicsCI.GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

        RefCntAutoPtr<IPipelineState> GraphicsPSOs[4];
        for (Uint32 Iteration = 0; Iteration < _countof(GraphicsPSOs); ++Iteration)
        {
            // Reverse the lookup order after reloading the archive.
            const Uint32 Variant     = Pass == 0 ? Iteration : 3u - Iteration;
            const Uint32 VertexEntry = Variant & 1u;
            const Uint32 PixelEntry  = Variant >> 1u;
            SCOPED_TRACE(Variant);
            GraphicsCI.pVS = Shaders[0][VertexEntry];
            GraphicsCI.pPS = Shaders[1][PixelEntry];

            EXPECT_EQ(Pass != 0, pCache->CreateGraphicsPipelineState(GraphicsCI, &GraphicsPSOs[Variant]));
            ASSERT_NE(nullptr, GraphicsPSOs[Variant]);
            ASSERT_EQ(PIPELINE_STATE_STATUS_READY, GraphicsPSOs[Variant]->GetStatus());
            VerifyResources(GraphicsPSOs[Variant], ResourceNames[0][VertexEntry], ResourceNames[1][PixelEntry]);
            for (Uint32 Other = 0; Other < _countof(GraphicsPSOs); ++Other)
            {
                if (Other != Variant && GraphicsPSOs[Other])
                    EXPECT_NE(GraphicsPSOs[Other], GraphicsPSOs[Variant]);
            }

            RefCntAutoPtr<IPipelineState> pRepeatedPSO;
            EXPECT_TRUE(pCache->CreateGraphicsPipelineState(GraphicsCI, &pRepeatedPSO));
            EXPECT_EQ(GraphicsPSOs[Variant], pRepeatedPSO);
        }

        ComputePipelineStateCreateInfo ComputeCI;
        ComputeCI.PSODesc.Name         = "RenderStateCache - entry point identity compute";
        ComputeCI.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;

        RefCntAutoPtr<IPipelineState> ComputePSOs[2];
        for (Uint32 Iteration = 0; Iteration < _countof(ComputePSOs); ++Iteration)
        {
            const Uint32 Entry = Pass == 0 ? Iteration : 1u - Iteration;
            SCOPED_TRACE(Entry);
            ComputeCI.pCS = Shaders[2][Entry];
            EXPECT_EQ(Pass != 0, pCache->CreateComputePipelineState(ComputeCI, &ComputePSOs[Entry]));
            ASSERT_NE(nullptr, ComputePSOs[Entry]);
            ASSERT_EQ(PIPELINE_STATE_STATUS_READY, ComputePSOs[Entry]->GetStatus());
            VerifyResources(ComputePSOs[Entry], ResourceNames[2][Entry]);
            if (ComputePSOs[1u - Entry])
                EXPECT_NE(ComputePSOs[0], ComputePSOs[1]);

            RefCntAutoPtr<IPipelineState> pRepeatedPSO;
            EXPECT_TRUE(pCache->CreateComputePipelineState(ComputeCI, &pRepeatedPSO));
            EXPECT_EQ(ComputePSOs[Entry], pRepeatedPSO);
        }

        RefCntAutoPtr<IDataBlob> pNextData;
        ASSERT_TRUE(pCache->WriteToBlob(ContentVersion, &pNextData));
        ASSERT_NE(nullptr, pNextData);
        pData = std::move(pNextData);
    }
}

TEST(RenderStateCacheTest, WebGPUEntryPointCacheIdentity_DeviceShaders)
{
    TestWebGPUEntryPointCacheIdentity(/*ReloadableShaders = */ false);
}

TEST(RenderStateCacheTest, WebGPUEntryPointCacheIdentity_ReloadableShaders)
{
    TestWebGPUEntryPointCacheIdentity(/*ReloadableShaders = */ true);
}

TEST(RenderStateCacheTest, CreateGraphicsPSO)
{
    TestGraphicsPSO(/*UseRenderPass = */ false);
}

TEST(RenderStateCacheTest, CreateGraphicsPSO_RenderPass)
{
    TestGraphicsPSO(/*UseRenderPass = */ true);
}

TEST(RenderStateCacheTest, CreateGraphicsPSO_Async)
{
    TestGraphicsPSO(/*UseRenderPass = */ false, /*CompileAsync = */ true);
}

TEST(RenderStateCacheTest, CreateGraphicsPSO_RenderPass_Async)
{
    TestGraphicsPSO(/*UseRenderPass = */ true, /*CompileAsync = */ true);
}

void CreateComputePSO(IRenderStateCache* pCache, bool PresentInCache, IShader* pCS, bool UseSignature, bool CompileAsync, IPipelineState** ppPSO)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    ComputePipelineStateCreateInfo PsoCI;
    PsoCI.PSODesc.Name = "Render State Cache Test";
    PsoCI.pCS          = pCS;
    PsoCI.Flags        = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

    constexpr ShaderResourceVariableDesc Variables[] //
        {
            {SHADER_TYPE_COMPUTE, "g_tex2DUAV", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_COMPUTE, "cbConstants", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_COMPUTE, "g_CoordinateScaleBuffer", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
            {SHADER_TYPE_COMPUTE, "g_OutputBuffer", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
        };

    constexpr PipelineResourceDesc Resources[] //
        {
            {
                SHADER_TYPE_COMPUTE,
                "g_tex2DUAV",
                1,
                SHADER_RESOURCE_TYPE_TEXTURE_UAV,
                SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE,
                PIPELINE_RESOURCE_FLAG_NONE,
                {WEB_GPU_BINDING_TYPE_WRITE_ONLY_TEXTURE_UAV, RESOURCE_DIM_TEX_2D, TEX_FORMAT_RGBA8_UNORM},
            },
            {SHADER_TYPE_COMPUTE, "cbConstants", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
            {SHADER_TYPE_COMPUTE, "g_CoordinateScaleBuffer", 1, SHADER_RESOURCE_TYPE_BUFFER_SRV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
            {SHADER_TYPE_COMPUTE, "g_OutputBuffer", 1, SHADER_RESOURCE_TYPE_BUFFER_UAV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        };

    RefCntAutoPtr<IPipelineResourceSignature> pSign;
    IPipelineResourceSignature*               ppSignatures[1] = {};

    if (UseSignature)
    {
        PipelineResourceSignatureDesc SignDesc;

        SignDesc.Name         = "Render State Cache Test";
        SignDesc.Resources    = Resources;
        SignDesc.NumResources = _countof(Resources);
        pDevice->CreatePipelineResourceSignature(SignDesc, &pSign);
        ASSERT_NE(pSign, nullptr);
        ppSignatures[0]               = pSign;
        PsoCI.ppResourceSignatures    = ppSignatures;
        PsoCI.ResourceSignaturesCount = _countof(ppSignatures);
    }
    else
    {
        PsoCI.PSODesc.ResourceLayout.Variables    = Variables;
        PsoCI.PSODesc.ResourceLayout.NumVariables = _countof(Variables);
    }

    if (pCache != nullptr)
    {
        bool PSOFound = pCache->CreateComputePipelineState(PsoCI, ppPSO);
        if (!CompileAsync)
            EXPECT_EQ(PSOFound, PresentInCache);
    }
    else
    {
        EXPECT_FALSE(PresentInCache);
        pEnv->GetDevice()->CreateComputePipelineState(PsoCI, ppPSO);
        ASSERT_NE(*ppPSO, nullptr);
    }

    if (*ppPSO != nullptr && (*ppPSO)->GetStatus() == PIPELINE_STATE_STATUS_READY)
    {
        const auto& Desc = (*ppPSO)->GetDesc();
        EXPECT_EQ(PsoCI.PSODesc, Desc);
        if (UseSignature)
        {
            EXPECT_EQ((*ppPSO)->GetResourceSignatureCount(), 1u);
            auto* _pSign = (*ppPSO)->GetResourceSignature(0);
            ASSERT_NE(_pSign, nullptr);
            EXPECT_EQ(_pSign->GetDesc(), pSign->GetDesc());
        }
    }
}

void TestComputePSO(bool UseSignature, bool CompileAsync = false)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();
    if (!pDevice->GetDeviceInfo().Features.ComputeShaders)
    {
        GTEST_SKIP() << "Compute shaders are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    const SHADER_COMPILE_FLAGS CompileFlags = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    RefCntAutoPtr<IPipelineState> pRefPSO;
    {
        RefCntAutoPtr<IShader> pUncachedCS;
        CreateComputeShader(nullptr, pShaderSourceFactory, CompileFlags, pUncachedCS, false);
        ASSERT_NE(pUncachedCS, nullptr);

        CreateComputePSO(nullptr, false, pUncachedCS, UseSignature, /*CompileAsync = */ false, &pRefPSO);
        ASSERT_NE(pRefPSO, nullptr);
    }

    for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
    {
        RefCntAutoPtr<IDataBlob> pData;
        for (Uint32 pass = 0; pass < 3; ++pass)
        {
            // 0: empty cache
            // 1: loaded cache
            // 2: reloaded cache (loaded -> stored -> loaded)

            auto pCache = CreateCache(pDevice, HotReload, pData);
            ASSERT_TRUE(pCache);

            RefCntAutoPtr<IShader> pCS;
            CreateComputeShader(pCache, pShaderSourceFactory, CompileFlags, pCS, pData != nullptr);
            ASSERT_NE(pCS, nullptr);

            RefCntAutoPtr<IPipelineState> pPSO;
            CreateComputePSO(pCache, pData != nullptr, pCS, UseSignature, CompileAsync, &pPSO);
            ASSERT_NE(pPSO, nullptr);
            ASSERT_EQ(pPSO->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
            VerifyFirstPipelineLookups(pCache, 1, pData != nullptr);
            EXPECT_TRUE(pRefPSO->IsCompatibleWith(pPSO));
            EXPECT_TRUE(pPSO->IsCompatibleWith(pRefPSO));

            VerifyComputePSO(pPSO, /* UseSignature = */ true);

            {
                RefCntAutoPtr<IPipelineState> pPSO2;
                CreateComputePSO(pCache, true, pCS, UseSignature, CompileAsync, &pPSO2);
                if (!CompileAsync)
                    EXPECT_EQ(pPSO, pPSO2);
            }

            pData.Release();
            pCache->WriteToBlob(pass == 0 ? ContentVersion : ~0u, &pData);

            if (HotReload)
                EXPECT_EQ(pCache->Reload(), 0u);
        }
    }
}

TEST(RenderStateCacheTest, CreateComputePSO)
{
    TestComputePSO(/*UseSignature = */ false);
}

TEST(RenderStateCacheTest, CreateComputePSO_Sign)
{
    TestComputePSO(/*UseSignature = */ true);
}

TEST(RenderStateCacheTest, CreateComputePSO_Async)
{
    TestComputePSO(/*UseSignature = */ false, /*CompileAsync = */ true);
}

TEST(RenderStateCacheTest, CreateComputePSO_Sign_Async)
{
    TestComputePSO(/*UseSignature = */ true, /*CompileAsync = */ true);
}


TEST(RenderStateCacheTest, CacheByFileName)
{
    GPUTestingEnvironment* pEnv    = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice = pEnv->GetDevice();

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    RefCntAutoPtr<ITextureView> pTexSRV = CreateWhiteTexture();
    ASSERT_TRUE(pTexSRV);

    RenderStateCacheCreateInfo CacheCI{
        pDevice,
        GPUTestingEnvironment::GetInstance()->GetArchiverFactory(),
        RENDER_STATE_CACHE_LOG_LEVEL_VERBOSE,
        RENDER_STATE_CACHE_FILE_HASH_MODE_BY_NAME,
    };

    RefCntAutoPtr<IDataBlob> pData;
    for (Uint32 pass = 0; pass < 2; ++pass)
    {
        RefCntAutoPtr<IRenderStateCache> pCache;
        CreateRenderStateCache(CacheCI, &pCache);
        ASSERT_TRUE(pCache);

        if (pData != nullptr)
            pCache->Load(pData, ContentVersion);

        RefCntAutoPtr<IShader> pVS, pPS;
        CreateGraphicsShaders(pCache, pass == 0 ? pShaderSourceFactory.RawPtr() : nullptr, SHADER_COMPILE_FLAG_NONE, pVS, pPS, /*PresentInCache = */ pData != nullptr);
        ASSERT_NE(pVS, nullptr);
        ASSERT_NE(pPS, nullptr);

        VerifyGraphicsShaders(pVS, pPS, pTexSRV);

        RefCntAutoPtr<IShader> pVS2, pPS2;
        CreateGraphicsShaders(pCache, nullptr, SHADER_COMPILE_FLAG_NONE, pVS2, pPS2, /*PresentInCache = */ true);
        EXPECT_EQ(pVS, pVS2);
        EXPECT_EQ(pPS, pPS);

        if (pass == 0)
        {
            pCache->WriteToBlob(ContentVersion, &pData);
            ASSERT_NE(pData, nullptr);
        }
    }
}

void CreateRayTracingShaders(IRenderStateCache*               pCache,
                             IShaderSourceInputStreamFactory* pShaderSourceFactory,
                             RefCntAutoPtr<IShader>&          pRayGen,
                             RefCntAutoPtr<IShader>&          pRayMiss,
                             RefCntAutoPtr<IShader>&          pClosestHit,
                             RefCntAutoPtr<IShader>&          pIntersection,
                             bool                             PresentInCache,
                             bool                             CompileAsync)
{
    ShaderCreateInfo ShaderCI;
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler = SHADER_COMPILER_DXC;
    ShaderCI.HLSLVersion    = {6, 3};
    ShaderCI.EntryPoint     = "main";
    ShaderCI.CompileFlags   = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    // Create ray generation shader.
    {
        ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_GEN;
        ShaderCI.Desc.Name       = "Render State Cache - RayGen";
        ShaderCI.Source          = HLSL::RayTracingTest1_RG.c_str();
        pCache->CreateShader(ShaderCI, &pRayGen);
        ASSERT_NE(pRayGen, nullptr);
    }

    // Create ray miss shader.
    RefCntAutoPtr<IShader> pRMiss;
    {
        ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_MISS;
        ShaderCI.Desc.Name       = "Render State Cache - Miss Shader";
        ShaderCI.Source          = HLSL::RayTracingTest1_RM.c_str();
        pCache->CreateShader(ShaderCI, &pRayMiss);
        ASSERT_NE(pRayMiss, nullptr);
    }

    // Create ray closest hit shader.
    {
        ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_CLOSEST_HIT;
        ShaderCI.Desc.Name       = "Render State Cache - Closest Hit";
        ShaderCI.Source          = HLSL::RayTracingTest1_RCH.c_str();
        pCache->CreateShader(ShaderCI, &pClosestHit);
        ASSERT_NE(pClosestHit, nullptr);
    }

    // Create ray intersection shader.
    {
        ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_INTERSECTION;
        ShaderCI.Desc.Name       = "Ray intersection shader";
        ShaderCI.Source          = HLSL::RayTracingTest3_RI.c_str();
        pCache->CreateShader(ShaderCI, &pIntersection);
        ASSERT_NE(pIntersection, nullptr);
    }
}


void CreateRayTracingPSO(IRenderStateCache* pCache,
                         bool               PresentInCache,
                         bool               CompileAsync,
                         IShader*           pRayGen,
                         IShader*           pRayMiss,
                         IShader*           pClosestHit,
                         IShader*           pIntersection,
                         IPipelineState**   ppPSO)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    RayTracingPipelineStateCreateInfo PSOCreateInfo;

    PSOCreateInfo.PSODesc.Name         = "Render State Cache - Ray Tracing PSO";
    PSOCreateInfo.PSODesc.PipelineType = PIPELINE_TYPE_RAY_TRACING;
    PSOCreateInfo.Flags                = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

    const RayTracingGeneralShaderGroup       GeneralShaders[]       = {{"Main", pRayGen}, {"Miss", pRayMiss}};
    const RayTracingTriangleHitShaderGroup   TriangleHitShaders[]   = {{"TriHitGroup", pClosestHit}};
    const RayTracingProceduralHitShaderGroup ProceduralHitShaders[] = {{"ProcHitGroup", pIntersection, pClosestHit}};

    PSOCreateInfo.pGeneralShaders          = GeneralShaders;
    PSOCreateInfo.GeneralShaderCount       = _countof(GeneralShaders);
    PSOCreateInfo.pTriangleHitShaders      = TriangleHitShaders;
    PSOCreateInfo.TriangleHitShaderCount   = _countof(TriangleHitShaders);
    PSOCreateInfo.pProceduralHitShaders    = ProceduralHitShaders;
    PSOCreateInfo.ProceduralHitShaderCount = _countof(ProceduralHitShaders);

    PSOCreateInfo.RayTracingPipeline.MaxRecursionDepth       = 1;
    PSOCreateInfo.PSODesc.ResourceLayout.DefaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;

    pDevice->CreateRayTracingPipelineState(PSOCreateInfo, ppPSO);
    ASSERT_NE(*ppPSO, nullptr);
}

void TestRayTracingPSO(bool CompileAsync)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    if (!pEnv->SupportsRayTracing())
    {
        GTEST_SKIP() << "Ray tracing is not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
    {
        RefCntAutoPtr<IDataBlob> pData;
        for (Uint32 pass = 0; pass < 3; ++pass)
        {
            // 0: empty cache
            // 1: loaded cache
            // 2: reloaded cache (loaded -> stored -> loaded)

            auto pCache = CreateCache(pDevice, HotReload, pData);
            ASSERT_TRUE(pCache);

            RefCntAutoPtr<IShader> pRayGen;
            RefCntAutoPtr<IShader> pRayMiss;
            RefCntAutoPtr<IShader> pClosestHit;
            RefCntAutoPtr<IShader> pIntersection;
            CreateRayTracingShaders(pCache, pShaderSourceFactory, pRayGen, pRayMiss, pClosestHit, pIntersection, pData != nullptr, CompileAsync);

            RefCntAutoPtr<IPipelineState> pPSO;
            CreateRayTracingPSO(pCache, pData != nullptr, CompileAsync, pRayGen, pRayMiss, pClosestHit, pIntersection, &pPSO);
            ASSERT_NE(pPSO, nullptr);

            {
                RefCntAutoPtr<IPipelineState> pPSO2;
                CreateRayTracingPSO(pCache, true, CompileAsync, pRayGen, pRayMiss, pClosestHit, pIntersection, &pPSO2);
                ASSERT_NE(pPSO2, nullptr);
            }

            pData.Release();
            pCache->WriteToBlob(pass == 0 ? ContentVersion : ~0u, &pData);

            if (HotReload)
                EXPECT_EQ(pCache->Reload(), 0u);
        }
    }
}

TEST(RenderStateCacheTest, CreateRayTracingPSO)
{
    TestRayTracingPSO(/*CompileAsync = */ false);
}

TEST(RenderStateCacheTest, CreateRayTracingPSO_Async)
{
    TestRayTracingPSO(/*CompileAsync = */ true);
}

TEST(RenderStateCacheTest, CreateTilePSO)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    if (!pDevice->GetDeviceInfo().Features.TileShaders)
    {
        GTEST_SKIP() << "Tile shader is not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset AutoReset;

    auto pCache = CreateCache(pDevice, false);
    ASSERT_TRUE(pCache);
}


TEST(RenderStateCacheTest, BrokenPSO)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    GPUTestingEnvironment::ScopedReset AutoReset;

    for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
    {
        auto pCache = CreateCache(pDevice, HotReload);
        ASSERT_TRUE(pCache);

        GraphicsPipelineStateCreateInfo PipelineCI;
        PipelineCI.PSODesc.Name = "Invalid PSO";
        PipelineCI.pVS          = nullptr; // Must not be null
        pEnv->SetErrorAllowance(2, "\n\nNo worries, testing broken PSO...\n\n");
        RefCntAutoPtr<IPipelineState> pPSO;
        EXPECT_FALSE(pCache->CreateGraphicsPipelineState(PipelineCI, &pPSO));
        EXPECT_EQ(pPSO, nullptr);

        if (HotReload)
            EXPECT_EQ(pCache->Reload(), 0u);
    }
}


// Verify that an empty cache preserves its version across exports and defaults to version zero after Reset().
TEST(RenderStateCacheTest, ExportEmptyCache)
{
    GPUTestingEnvironment* pEnv = GPUTestingEnvironment::GetInstance();
    if (pEnv->GetArchiverFactory() == nullptr)
    {
        GTEST_SKIP() << "Archiver library is not loaded";
    }

    RefCntAutoPtr<IRenderStateCache> pCache = CreateCache(pEnv->GetDevice(), false);
    ASSERT_NE(pCache, nullptr);

    const auto CheckExport = [&](Uint32 Version, Uint32 ExpectedVersion) {
        RefCntAutoPtr<IDataBlob> pData;
        ASSERT_TRUE(pCache->WriteToBlob(Version, &pData));
        EXPECT_EQ(pCache->GetContentVersion(), ExpectedVersion);

        ArchiveStats Stats;
        ASSERT_TRUE(pEnv->GetArchiverFactory()->GetArchiveStats(pData, Stats));
        EXPECT_EQ(Stats.ArchiveSize, pData->GetSize());
        EXPECT_EQ(Stats.NumStandaloneShaders, 0u);
        EXPECT_EQ(Stats.UncompressedShaders.NumShaders, 0u);
        EXPECT_EQ(Stats.CompressedShaders.NumShaders, 0u);
        EXPECT_EQ(Stats.OriginalShaderDataSize, 0u);

        RefCntAutoPtr<IRenderStateCache> pLoadedCache = CreateCache(pEnv->GetDevice(), false);
        ASSERT_NE(pLoadedCache, nullptr);
        ASSERT_TRUE(pLoadedCache->Load(pData, ExpectedVersion));
    };

    CheckExport(ContentVersion, ContentVersion);
    CheckExport(~0u, ContentVersion);

    pCache->Reset();
    EXPECT_EQ(pCache->GetContentVersion(), ~0u);
    CheckExport(~0u, 0);
}

// Export standalone shaders, append an asynchronous pipeline, then load both
// into a fresh cache with compression disabled and render with the cached PSO.
TEST(RenderStateCacheTest, CompressedShaders_Async)
{
    GPUTestingEnvironment* pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice  = pEnv->GetDevice();
    IArchiverFactory*      pFactory = pEnv->GetArchiverFactory();
    if (pFactory == nullptr)
    {
        GTEST_SKIP() << "Archiver library is not loaded";
    }

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_NE(pShaderSourceFactory, nullptr);
    auto pWhiteTexture = CreateWhiteTexture();

    for (ARCHIVE_COMPRESSION_MODE Mode : {ARCHIVE_COMPRESSION_MODE_NONE, ARCHIVE_COMPRESSION_MODE_FAST, ARCHIVE_COMPRESSION_MODE_HIGH})
    {
        SCOPED_TRACE(Mode);
        RefCntAutoPtr<IDataBlob> pData;
        for (bool Load : {false, true})
        {
            RenderStateCacheCreateInfo CacheCI{pDevice, pFactory};
            if (!Load)
            {
                CacheCI.CompressionMode = Mode;
            }

            RefCntAutoPtr<IRenderStateCache> pCache;
            CreateRenderStateCache(CacheCI, &pCache);
            ASSERT_NE(pCache, nullptr);
            if (Load)
            {
                ASSERT_TRUE(pCache->Load(pData, ContentVersion));
            }

            RefCntAutoPtr<IShader> pVS, pPS;
            CreateGraphicsShaders(pCache, pShaderSourceFactory, SHADER_COMPILE_FLAG_NONE, pVS, pPS, Load);
            ASSERT_NE(pVS, nullptr);
            ASSERT_NE(pPS, nullptr);

            ArchiveStats ShaderStats;
            if (!Load)
            {
                RefCntAutoPtr<IDataBlob> pShaders;
                ASSERT_TRUE(pCache->WriteToBlob(ContentVersion, &pShaders));
                ASSERT_TRUE(pFactory->GetArchiveStats(pShaders, ShaderStats));
                EXPECT_EQ(ShaderStats.NumStandaloneShaders, 2u);
                EXPECT_EQ(ShaderStats.NumGraphicsPipelines, 0u);
                EXPECT_EQ(ShaderStats.UncompressedShaders.NumShaders + ShaderStats.CompressedShaders.NumShaders, 2u);
                EXPECT_EQ(ShaderStats.CompressedShaders.NumShaders != 0, Mode != ARCHIVE_COMPRESSION_MODE_NONE);
            }

            GraphicsPipelineStateCreateInfo PSOCI;
            PSOCI.PSODesc.Name                                  = "Compressed cache PSO";
            PSOCI.PSODesc.ResourceLayout                        = GetGraphicsPSOLayout();
            PSOCI.GraphicsPipeline.NumRenderTargets             = 1;
            PSOCI.GraphicsPipeline.RTVFormats[0]                = pEnv->GetSwapChain()->GetDesc().ColorBufferFormat;
            PSOCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;
            PSOCI.pVS                                           = pVS;
            PSOCI.pPS                                           = pPS;
            PSOCI.Flags                                         = PSO_CREATE_FLAG_ASYNCHRONOUS;

            RefCntAutoPtr<IPipelineState> pPSO;
            EXPECT_EQ(pCache->CreateGraphicsPipelineState(PSOCI, &pPSO), Load);
            ASSERT_NE(pPSO, nullptr);
            ASSERT_EQ(pPSO->GetStatus(true), PIPELINE_STATE_STATUS_READY);
            VerifyFirstPipelineLookups(pCache, 2, Load);
            if (Load)
            {
                VerifyGraphicsPSO(pPSO, nullptr, pWhiteTexture, /*UseRenderPass = */ false);
                continue;
            }

            ASSERT_TRUE(pCache->WriteToBlob(~0u, &pData));
            ArchiveStats Stats;
            ASSERT_TRUE(pFactory->GetArchiveStats(pData, Stats));
            EXPECT_EQ(Stats.NumStandaloneShaders, ShaderStats.NumStandaloneShaders);
            EXPECT_EQ(Stats.NumGraphicsPipelines, 1u);
            EXPECT_GT(Stats.OriginalShaderDataSize, ShaderStats.OriginalShaderDataSize);
            if (Mode == ARCHIVE_COMPRESSION_MODE_NONE)
            {
                EXPECT_GT(Stats.UncompressedShaders.NumShaders, ShaderStats.UncompressedShaders.NumShaders);
                EXPECT_EQ(Stats.CompressedShaders.NumShaders, 0u);
                EXPECT_EQ(Stats.UncompressedShaders.DataSize, Stats.OriginalShaderDataSize);
            }
            else
            {
                EXPECT_GT(Stats.CompressedShaders.NumShaders, ShaderStats.CompressedShaders.NumShaders);
                EXPECT_LT(Stats.UncompressedShaders.DataSize + Stats.CompressedShaders.DataSize, Stats.OriginalShaderDataSize);
            }
        }
    }
}

TEST(RenderStateCacheTest, AppendData)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();
    if (!pDevice->GetDeviceInfo().Features.ComputeShaders)
    {
        GTEST_SKIP() << "Compute shaders are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    auto pWhiteTexture = CreateWhiteTexture();

    constexpr bool             UseSignature  = false;
    constexpr bool             UseRenderPass = false;
    constexpr bool             CompileAsync  = false;
    const SHADER_COMPILE_FLAGS CompileFlags  = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
    {
        RefCntAutoPtr<IDataBlob> pData;
        {
            auto pCache = CreateCache(pDevice, HotReload);

            RefCntAutoPtr<IShader> pCS;
            CreateComputeShader(pCache, pShaderSourceFactory, CompileFlags, pCS, false);
            ASSERT_NE(pCS, nullptr);

            RefCntAutoPtr<IPipelineState> pPSO;
            CreateComputePSO(pCache, /*PresentInCache = */ false, pCS, UseSignature, /*CompileAsync = */ false, &pPSO);
            ASSERT_NE(pPSO, nullptr);

            pCache->WriteToBlob(ContentVersion, &pData);
            ASSERT_NE(pData, nullptr);
        }

        for (Uint32 pass = 0; pass < 3; ++pass)
        {
            auto pCache = CreateCache(pDevice, HotReload, pData);

            RefCntAutoPtr<IShader> pVS1, pPS1;
            CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS1, pPS1, pass > 0);
            ASSERT_NE(pVS1, nullptr);
            ASSERT_NE(pPS1, nullptr);

            RefCntAutoPtr<IPipelineState> pPSO;
            CreateGraphicsPSO(pCache, pass > 0, pVS1, pPS1, UseRenderPass, CompileAsync, &pPSO);
            ASSERT_NE(pPSO, nullptr);

            VerifyGraphicsPSO(pPSO, nullptr, pWhiteTexture, UseRenderPass);

            pData.Release();
            pCache->WriteToBlob(~0u, &pData);
            ASSERT_NE(pData, nullptr);

            if (HotReload)
                EXPECT_EQ(pCache->Reload(), 0u);
        }
    }
}

TEST(RenderStateCacheTest, RenderDeviceWithCache)
{
    constexpr bool Execute = false;
    if (Execute)
    {
        RenderDeviceWithCache<> Device{nullptr, nullptr};
        {
            auto pShader = Device.CreateShader(ShaderCreateInfo{});
            pShader.Release();
        }
        {
            auto pPSO = Device.CreateGraphicsPipelineState(GraphicsPipelineStateCreateInfo{});
            pPSO.Release();
            pPSO = Device.CreatePipelineState(GraphicsPipelineStateCreateInfo{});
            pPSO.Release();
        }
        {
            auto pPSO = Device.CreateComputePipelineState(ComputePipelineStateCreateInfo{});
            pPSO.Release();
            pPSO = Device.CreatePipelineState(ComputePipelineStateCreateInfo{});
            pPSO.Release();
        }
        {
            auto pPSO = Device.CreateRayTracingPipelineState(RayTracingPipelineStateCreateInfo{});
            pPSO.Release();
            pPSO = Device.CreatePipelineState(RayTracingPipelineStateCreateInfo{});
            pPSO.Release();
        }
        {
            auto pPSO = Device.CreateTilePipelineState(TilePipelineStateCreateInfo{});
            pPSO.Release();
            pPSO = Device.CreatePipelineState(TilePipelineStateCreateInfo{});
            pPSO.Release();
        }
    }
}

// clang-format off
constexpr float4 TriangleVerts[] =
{
    float4{-1.0, -0.5, 0.0, 1.0},
    float4{-0.5, +0.5, 0.0, 1.0},
    float4{+0.0, -0.5, 0.0, 1.0},

    float4{+0.0, -0.5, 0.0, 1.0},
    float4{+0.5, +0.5, 0.0, 1.0},
    float4{+1.0, -0.5, 0.0, 1.0},
};
// clang-format on

enum TEST_PIPELINE_RELOAD_FLAGS : Uint32
{
    TEST_PIPELINE_RELOAD_FLAG_NONE                     = 0u,
    TEST_PIPELINE_RELOAD_FLAG_USE_RENDER_PASS          = 1u << 0u,
    TEST_PIPELINE_RELOAD_FLAG_CREATE_SRB_BEFORE_RELOAD = 1u << 1u,
    TEST_PIPELINE_RELOAD_FLAG_USE_SIGNATURES           = 1u << 2u,
    TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE            = 1u << 3u,
};
DEFINE_FLAG_ENUM_OPERATORS(TEST_PIPELINE_RELOAD_FLAGS);

void TestPipelineReload(TEST_PIPELINE_RELOAD_FLAGS Flags)
{
    const bool UseRenderPass         = Flags & TEST_PIPELINE_RELOAD_FLAG_USE_RENDER_PASS;
    const bool CreateSrbBeforeReload = Flags & TEST_PIPELINE_RELOAD_FLAG_CREATE_SRB_BEFORE_RELOAD;
    const bool UseSignatures         = Flags & TEST_PIPELINE_RELOAD_FLAG_USE_SIGNATURES;
    const bool AsyncCompile          = Flags & TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE;

    auto* pEnv       = GPUTestingEnvironment::GetInstance();
    auto* pDevice    = pEnv->GetDevice();
    auto* pCtx       = pEnv->GetDeviceContext();
    auto* pSwapChain = pEnv->GetSwapChain();

    GPUTestingEnvironment::ScopedReset AutoReset;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderReloadFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache/Reload;shaders/RenderStateCache", &pShaderReloadFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    constexpr auto HotReload = true;

    ReferenceTextures RefTextures{
        4,
        128, 128,
        USAGE_DEFAULT,
        BIND_SHADER_RESOURCE,
        TEXTURE_VIEW_SHADER_RESOURCE //
    };

    {
        RefCntAutoPtr<ISampler> pSampler;
        pDevice->CreateSampler(SamplerDesc{}, &pSampler);
        RefTextures.GetView(1)->SetSampler(pSampler);
        RefTextures.GetView(3)->SetSampler(pSampler);
    }

    RefCntAutoPtr<IBuffer> pVertBuff;
    RefCntAutoPtr<IBuffer> pConstBuff;
    {
        const float4 Color[] =
            {
                float4{1.0, 0.0, 0.0, 1.0},
                float4{0.0, 1.0, 0.0, 1.0},
                float4{0.0, 0.0, 1.0, 1.0},
                RefTextures.GetColor(0),
                RefTextures.GetColor(1),
                RefTextures.GetColor(2),
                RefTextures.GetColor(3),
            };

        RenderDeviceX<> Device{pDevice};
        pVertBuff = Device.CreateBuffer("Pos buffer", sizeof(TriangleVerts), USAGE_DEFAULT, BIND_VERTEX_BUFFER, CPU_ACCESS_NONE, TriangleVerts);
        ASSERT_NE(pVertBuff, nullptr);

        pConstBuff = Device.CreateBuffer("Color buffer", sizeof(Color), USAGE_DEFAULT, BIND_UNIFORM_BUFFER, CPU_ACCESS_NONE, Color);
        ASSERT_NE(pVertBuff, nullptr);

        StateTransitionDesc Barriers[] = {
            {pVertBuff, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_VERTEX_BUFFER, STATE_TRANSITION_FLAG_UPDATE_STATE},
            {pConstBuff, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_CONSTANT_BUFFER, STATE_TRANSITION_FLAG_UPDATE_STATE},
            {RefTextures.GetView(0)->GetTexture(), RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE},
            {RefTextures.GetView(1)->GetTexture(), RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE},
            {RefTextures.GetView(2)->GetTexture(), RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE},
            {RefTextures.GetView(3)->GetTexture(), RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE},
        };
        pCtx->TransitionResourceStates(_countof(Barriers), Barriers);
    }

    SHADER_COMPILE_FLAGS CompileFlags = AsyncCompile ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    RefCntAutoPtr<IDataBlob> pData;
    for (Uint32 pass = 0; pass < 3; ++pass)
    {
        // 0: empty cache
        // 1: loaded cache
        // 2: reloaded cache (loaded -> stored -> loaded)

        auto pCache = CreateCache(pDevice, HotReload, pData, pShaderReloadFactory);
        ASSERT_TRUE(pCache);

        RefCntAutoPtr<IShader> pVS, pPS;
        CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS, pPS, pData != nullptr, "VertexShaderRld.vsh", "PixelShaderRld.psh");
        ASSERT_NE(pVS, nullptr);
        ASSERT_NE(pPS, nullptr);

        constexpr char PSOName[] = "Render State Cache Reload Test";

        RefCntAutoPtr<IPipelineState>             pPSO;
        RefCntAutoPtr<IPipelineResourceSignature> pSign0, pSign1;
        {
            GraphicsPipelineStateCreateInfo PsoCI;
            PsoCI.PSODesc.Name = PSOName;
            PsoCI.Flags        = AsyncCompile ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

            auto& GraphicsPipeline{PsoCI.GraphicsPipeline};
            GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
            GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
            GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

            InputLayoutDescX InputLayout{
                LayoutElement{0, 0, 4, VT_FLOAT32},
            };
            GraphicsPipeline.InputLayout = InputLayout;

            PipelineResourceLayoutDescX ResLayout;
            IPipelineResourceSignature* ppSignatures[2] = {};
            if (UseSignatures)
            {
                {
                    PipelineResourceSignatureDescX Sign0Desc{
                        {
                            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "Colors", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, SHADER_RESOURCE_VARIABLE_TYPE_STATIC},
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Static0", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_STATIC},
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Dyn", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Dyn_sampler", 1, SHADER_RESOURCE_TYPE_SAMPLER, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
                        },
                        {
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Static0", SamplerDesc{}},
                        },
                    };
                    Sign0Desc.Name                       = "Pipeline reload test sign 0";
                    Sign0Desc.BindingIndex               = 0;
                    Sign0Desc.UseCombinedTextureSamplers = true;
                    pDevice->CreatePipelineResourceSignature(Sign0Desc, &pSign0);
                    ASSERT_TRUE(pSign0);
                }

                {
                    PipelineResourceSignatureDescX Sign1Desc{
                        {
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Static1", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_STATIC},
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Mut", 2, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Mut_sampler", 1, SHADER_RESOURCE_TYPE_SAMPLER, SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Static1_sampler", 1, SHADER_RESOURCE_TYPE_SAMPLER, SHADER_RESOURCE_VARIABLE_TYPE_STATIC},
                        },
                        {
                            {SHADER_TYPE_PIXEL, "g_Tex2D_Mut", SamplerDesc{}},
                        },
                    };
                    Sign1Desc.Name                       = "Pipeline reload test sign 1";
                    Sign1Desc.BindingIndex               = 1;
                    Sign1Desc.UseCombinedTextureSamplers = true;
                    pDevice->CreatePipelineResourceSignature(Sign1Desc, &pSign1);
                    ASSERT_TRUE(pSign1);
                }

                ppSignatures[0]               = pSign0;
                ppSignatures[1]               = pSign1;
                PsoCI.ppResourceSignatures    = ppSignatures;
                PsoCI.ResourceSignaturesCount = _countof(ppSignatures);
            }
            else
            {
                ResLayout.AddVariable(SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "Colors", SHADER_RESOURCE_VARIABLE_TYPE_STATIC);
                ResLayout.AddVariable(SHADER_TYPE_PIXEL, "g_Tex2D_Static1", SHADER_RESOURCE_VARIABLE_TYPE_STATIC);
                ResLayout.AddVariable(SHADER_TYPE_PIXEL, "g_Tex2D_Mut", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE);
                ResLayout.AddVariable(SHADER_TYPE_PIXEL, "g_Tex2D_Dyn", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC);

                ResLayout.AddImmutableSampler(SHADER_TYPE_PIXEL, "g_Tex2D_Static0", SamplerDesc{});
                ResLayout.AddImmutableSampler(SHADER_TYPE_PIXEL, "g_Tex2D_Mut", SamplerDesc{});

                PsoCI.PSODesc.ResourceLayout = ResLayout;
            }

            const auto ColorBufferFormat = pSwapChain->GetDesc().ColorBufferFormat;

            RefCntAutoPtr<IRenderPass> pRenderPass;
            if (UseRenderPass)
            {
                pRenderPass = CreateRenderPass(ColorBufferFormat);
                ASSERT_NE(pRenderPass, nullptr);
                PsoCI.GraphicsPipeline.pRenderPass = pRenderPass;
            }
            else
            {
                PsoCI.GraphicsPipeline.NumRenderTargets = 1;
                PsoCI.GraphicsPipeline.RTVFormats[0]    = ColorBufferFormat;
            }
            PsoCI.pVS = pVS;
            PsoCI.pPS = pPS;

            bool FoundInCache = pCache->CreateGraphicsPipelineState(PsoCI, &pPSO);
            if (!AsyncCompile)
                EXPECT_EQ(FoundInCache, pData != nullptr);
        }
        ASSERT_NE(pPSO, nullptr);
        ASSERT_EQ(pPSO->GetStatus(AsyncCompile), PIPELINE_STATE_STATUS_READY);

        if (UseSignatures)
        {
            pSign0->GetStaticVariableByName(SHADER_TYPE_VERTEX, "Colors")->Set(pConstBuff);
            pSign0->GetStaticVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Static0")->Set(RefTextures.GetView(0));
        }
        else
        {
            pPSO->GetStaticVariableByName(SHADER_TYPE_VERTEX, "Colors")->Set(pConstBuff);
            pPSO->GetStaticVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Static0")->Set(RefTextures.GetView(0));
        }

        auto CreateSRB = [&](RefCntAutoPtr<IShaderResourceBinding>& pSRB0, RefCntAutoPtr<IShaderResourceBinding>& pSRB1) {
            if (UseSignatures)
            {
                pSign0->CreateShaderResourceBinding(&pSRB0, true);
                pSign1->GetStaticVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Static1")->Set(RefTextures.GetView(1));
                pSign1->CreateShaderResourceBinding(&pSRB1, true);
            }
            else
            {
                pPSO->GetStaticVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Static1")->Set(RefTextures.GetView(1));
                pPSO->CreateShaderResourceBinding(&pSRB0, true);

                IDeviceObject* ppTexSRVs[] = {RefTextures.GetView(2), RefTextures.GetView(2)};
                pSRB0->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Mut")->SetArray(ppTexSRVs, 0, 2);
                pSRB0->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Dyn")->Set(RefTextures.GetView(3));
            }

            IDeviceObject* ppTexSRVs[] = {RefTextures.GetView(2), RefTextures.GetView(2)};
            (UseSignatures ? pSRB1 : pSRB0)->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Mut")->SetArray(ppTexSRVs, 0, 2);
            pSRB0->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D_Dyn")->Set(RefTextures.GetView(3));

            pCtx->TransitionShaderResources(pSRB0);
            if (pSRB1)
                pCtx->TransitionShaderResources(pSRB1);
        };

        RefCntAutoPtr<IShaderResourceBinding> pSRB0, pSRB1;
        if (CreateSrbBeforeReload)
        {
            // Init SRB before reloading the PSO
            CreateSRB(pSRB0, pSRB1);
        }

        auto ModifyPSO = MakeCallback(
            [&](const char* PipelineName, GraphicsPipelineDesc& GraphicsPipeline) {
                ASSERT_STREQ(PipelineName, PSOName);
                GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            });

        Uint32 NumStatesReloaded = pCache->Reload(ModifyPSO, ModifyPSO);
        if (!AsyncCompile)
            EXPECT_EQ(NumStatesReloaded, pass == 0 ? 3u : 0u);
        ASSERT_EQ(pPSO->GetStatus(AsyncCompile), PIPELINE_STATE_STATUS_READY);

        if (!pSRB0)
        {
            // Init SRB after reloading the PSO
            EXPECT_FALSE(CreateSrbBeforeReload);
            CreateSRB(pSRB0, pSRB1);
        }

        TestDraw(nullptr, nullptr, pPSO, pSRB0, nullptr, UseRenderPass,
                 [&]() {
                     IBuffer* pVBs[] = {pVertBuff};
                     pCtx->SetVertexBuffers(0, _countof(pVBs), pVBs, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
                     if (pSRB1)
                         pCtx->CommitShaderResources(pSRB1, RESOURCE_STATE_TRANSITION_MODE_VERIFY);
                 });

        pData.Release();
        pCache->WriteToBlob(pass == 0 ? ContentVersion : ~0u, &pData);
    }
}

TEST(RenderStateCacheTest, Reload)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_NONE);
}

TEST(RenderStateCacheTest, Reload_RenderPass)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_USE_RENDER_PASS);
}

TEST(RenderStateCacheTest, Reload_SrbBeforeReload)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_CREATE_SRB_BEFORE_RELOAD);
}

TEST(RenderStateCacheTest, Reload_Signatures)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_USE_SIGNATURES);
}

TEST(RenderStateCacheTest, Reload_Signatures_SrbBeforeReload)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_CREATE_SRB_BEFORE_RELOAD | TEST_PIPELINE_RELOAD_FLAG_USE_SIGNATURES);
}


TEST(RenderStateCacheTest, Reload_Async)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_NONE | TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE);
}

TEST(RenderStateCacheTest, Reload_RenderPass_Async)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_USE_RENDER_PASS | TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE);
}

TEST(RenderStateCacheTest, Reload_SrbBeforeReload_Async)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_CREATE_SRB_BEFORE_RELOAD | TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE);
}

TEST(RenderStateCacheTest, Reload_Signatures_Async)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_USE_SIGNATURES | TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE);
}

TEST(RenderStateCacheTest, Reload_Signatures_SrbBeforeReload_Async)
{
    TestPipelineReload(TEST_PIPELINE_RELOAD_FLAG_CREATE_SRB_BEFORE_RELOAD | TEST_PIPELINE_RELOAD_FLAG_USE_SIGNATURES | TEST_PIPELINE_RELOAD_FLAG_ASYNC_COMPILE);
}


TEST(RenderStateCacheTest, Reload_Signatures2)
{
    // Create PSO with signature -> store to archive -> load from archive -> reload

    auto* pEnv       = GPUTestingEnvironment::GetInstance();
    auto* pDevice    = pEnv->GetDevice();
    auto* pCtx       = pEnv->GetDeviceContext();
    auto* pSwapChain = pEnv->GetSwapChain();

    GPUTestingEnvironment::ScopedReset AutoReset;

    std::vector<Uint32> Data(128 * 128, 0xFF00FF00);
    auto                pTex = pEnv->CreateTexture("RenderStateCacheTest.Reload_Signatures2", TEX_FORMAT_RGBA8_UNORM, BIND_SHADER_RESOURCE, 128, 128, Data.data());
    ASSERT_TRUE(pTex);

    RenderDeviceX<> Device{pDevice};

    auto pVertBuff = RenderDeviceX<>{pDevice}.CreateBuffer("Pos buffer", sizeof(TriangleVerts), USAGE_DEFAULT, BIND_VERTEX_BUFFER, CPU_ACCESS_NONE, TriangleVerts);
    ASSERT_NE(pVertBuff, nullptr);

    constexpr float4 Colors[] =
        {
            float4{1.0, 0.0, 0.0, 1.0},
            float4{0.0, 1.0, 0.0, 1.0},
            float4{0.0, 0.0, 1.0, 1.0},
        };

    auto pConstBuff = Device.CreateBuffer("Color buffer", sizeof(Colors), USAGE_DEFAULT, BIND_UNIFORM_BUFFER, CPU_ACCESS_NONE, Colors);
    ASSERT_NE(pConstBuff, nullptr);

    StateTransitionDesc Barriers[] = {
        {pTex, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE},
        {pVertBuff, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_VERTEX_BUFFER, STATE_TRANSITION_FLAG_UPDATE_STATE},
        {pConstBuff, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_CONSTANT_BUFFER, STATE_TRANSITION_FLAG_UPDATE_STATE},
    };
    pCtx->TransitionResourceStates(_countof(Barriers), Barriers);

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache", &pShaderSourceFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderReloadFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/RenderStateCache/Reload2;shaders/RenderStateCache", &pShaderReloadFactory);
    ASSERT_TRUE(pShaderSourceFactory);

    constexpr bool       HotReload    = true;
    SHADER_COMPILE_FLAGS CompileFlags = SHADER_COMPILE_FLAG_NONE;

    for (Uint32 use_different_signatures = 0; use_different_signatures < 2; ++use_different_signatures)
    {
        RefCntAutoPtr<IDataBlob> pData;
        for (Uint32 pass = 0; pass < 3; ++pass)
        {
            // 0: store cache
            // 1: load cache, reload shaders, store
            // 2: load cache, reload shaders

            auto pCache = CreateCache(pDevice, HotReload, pData, pShaderReloadFactory);
            ASSERT_TRUE(pCache);

            RefCntAutoPtr<IShader> pVS, pPS;
            CreateGraphicsShaders(pCache, pShaderSourceFactory, CompileFlags, pVS, pPS, pData != nullptr, "VertexShader3.vsh", "PixelShader.psh");
            ASSERT_NE(pVS, nullptr);
            ASSERT_NE(pPS, nullptr);

            auto VarType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
            if (use_different_signatures)
            {
                switch (pass)
                {
                    case 0: VarType = SHADER_RESOURCE_VARIABLE_TYPE_STATIC; break;
                    case 1: VarType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE; break;
                    case 2: VarType = SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC; break;
                }
            }
            PipelineResourceSignatureDescX SignDesc{
                {
                    {SHADER_TYPE_PIXEL, "g_Tex2D", 2, SHADER_RESOURCE_TYPE_TEXTURE_SRV, VarType},
                    {SHADER_TYPE_VERTEX, "Colors", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, VarType},
                },
                {{SHADER_TYPE_PIXEL, "g_Tex2D", SamplerDesc{}}},
            };

            SignDesc.Name                       = "RenderStateCacheTest.Reload_Signatures2";
            SignDesc.UseCombinedTextureSamplers = true;
            RefCntAutoPtr<IPipelineResourceSignature> pSign;
            pDevice->CreatePipelineResourceSignature(SignDesc, &pSign);
            ASSERT_TRUE(pSign);

            GraphicsPipelineStateCreateInfo PsoCI;
            PsoCI.PSODesc.Name = "RenderStateCacheTest.Reload_Signatures2";

            auto& GraphicsPipeline{PsoCI.GraphicsPipeline};
            GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
            GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

            InputLayoutDescX InputLayout{
                LayoutElement{0, 0, 4, VT_FLOAT32},
            };
            GraphicsPipeline.InputLayout = InputLayout;

            IPipelineResourceSignature* ppSignatures[] = {pSign};
            PsoCI.ppResourceSignatures                 = ppSignatures;
            PsoCI.ResourceSignaturesCount              = _countof(ppSignatures);
            PsoCI.GraphicsPipeline.NumRenderTargets    = 1;
            PsoCI.GraphicsPipeline.RTVFormats[0]       = pSwapChain->GetDesc().ColorBufferFormat;
            PsoCI.pVS                                  = pVS;
            PsoCI.pPS                                  = pPS;

            RefCntAutoPtr<IPipelineState> pPSO;
            EXPECT_EQ(pCache->CreateGraphicsPipelineState(PsoCI, &pPSO), pData != nullptr && !use_different_signatures);
            ASSERT_NE(pPSO, nullptr);

            if (pass > 0)
            {
                RefCntAutoPtr<IShaderResourceBinding> pSRB;
                pSign->CreateShaderResourceBinding(&pSRB, true);
                IDeviceObject* ppTexSRVs[] = {pTex->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE), pTex->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE)};
                pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_Tex2D")->SetArray(ppTexSRVs, 0, 2);
                pSRB->GetVariableByName(SHADER_TYPE_VERTEX, "Colors")->Set(pConstBuff);

                EXPECT_EQ(pCache->Reload(), pass == 1 ? 2u : (use_different_signatures ? 1 : 0));

                TestDraw(nullptr, nullptr, pPSO, pSRB, nullptr, false,
                         [&]() {
                             IBuffer* pVBs[] = {pVertBuff};
                             pCtx->SetVertexBuffers(0, _countof(pVBs), pVBs, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
                         });
            }

            pData.Release();
            pCache->WriteToBlob(pass == 0 ? ContentVersion : ~0u, &pData);
        }
    }
}

TEST(RenderStateCacheTest, GLExtensions)
{
    auto*       pEnv       = GPUTestingEnvironment::GetInstance();
    auto*       pDevice    = pEnv->GetDevice();
    auto*       pCtx       = pEnv->GetDeviceContext();
    auto*       pSwapChain = pEnv->GetSwapChain();
    const auto& DeviceInfo = pDevice->GetDeviceInfo();

    if (!(DeviceInfo.IsVulkanDevice() || DeviceInfo.IsGLDevice()))
        GTEST_SKIP() << "This test is only applicable to Vulkan and OpenGL backends";

    if (!DeviceInfo.Features.NativeMultiDraw)
        GTEST_SKIP() << "Native multi-draw is not supported";

    GPUTestingEnvironment::ScopedReset AutoReset;

    auto CreateShaders = [&DeviceInfo](IRenderStateCache*      pCache,
                                       RefCntAutoPtr<IShader>& pVS,
                                       RefCntAutoPtr<IShader>& pPS,
                                       bool                    PresentInCache) {
        {
            ShaderCreateInfo ShaderCI;
            ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_GLSL;
            ShaderCI.Desc           = {"Render State Cache - Multi Draw VS", SHADER_TYPE_VERTEX, true};
            ShaderCI.Source         = GLSL::DrawTest_VS_DrawId.c_str();
            ShaderCI.SourceLength   = GLSL::DrawTest_VS_DrawId.length();
            if (DeviceInfo.IsGLDevice())
            {
                ShaderCI.GLSLExtensions = "#extension GL_ARB_shader_draw_parameters : enable";
            }
            CreateShader(pCache, ShaderCI, PresentInCache, pVS);
            ASSERT_TRUE(pVS);
        }

        {
            ShaderCreateInfo ShaderCI;
            ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
            ShaderCI.Desc           = {"Render State Cache - Multi Draw PS", SHADER_TYPE_PIXEL, true};
            ShaderCI.Source         = HLSL::DrawTest_PS.c_str();
            ShaderCI.SourceLength   = HLSL::DrawTest_PS.length();
            CreateShader(pCache, ShaderCI, PresentInCache, pPS);
            ASSERT_TRUE(pPS);
        }
    };

    static FastRandFloat rnd{1, 0, 1};
    for (Uint32 OptimizeGLShaders = DeviceInfo.IsGLDevice() ? 0 : 1; OptimizeGLShaders < 2; ++OptimizeGLShaders)
    {
        for (Uint32 HotReload = 0; HotReload < 2; ++HotReload)
        {
            RefCntAutoPtr<IDataBlob> pData;
            for (Uint32 pass = 0; pass < 3; ++pass)
            {
                // 0: empty cache
                // 1: loaded cache
                // 2: reloaded cache (loaded -> stored -> loaded)

                auto pCache = CreateCache(pDevice, HotReload, OptimizeGLShaders, pData);
                ASSERT_TRUE(pCache);

                {
                    RefCntAutoPtr<IShader> pVS, pPS;
                    CreateShaders(pCache, pVS, pPS, pData != nullptr);

                    const float ClearColor[] = {rnd(), rnd(), rnd(), rnd()};
                    RenderDrawCommandReference(pSwapChain, ClearColor);

                    {
                        GraphicsPipelineStateCreateInfo PSOCreateInfo;

                        auto& PSODesc          = PSOCreateInfo.PSODesc;
                        auto& GraphicsPipeline = PSOCreateInfo.GraphicsPipeline;

                        PSODesc.Name = "Render State Cache Test - GLExtensions";

                        GraphicsPipeline.NumRenderTargets             = 1;
                        GraphicsPipeline.RTVFormats[0]                = pSwapChain->GetDesc().ColorBufferFormat;
                        GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
                        GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
                        GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

                        PSOCreateInfo.pVS = pVS;
                        PSOCreateInfo.pPS = pPS;

                        RefCntAutoPtr<IPipelineState> pPSO;
                        pCache->CreateGraphicsPipelineState(PSOCreateInfo, &pPSO);
                        ASSERT_NE(pPSO, nullptr);

                        ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
                        pCtx->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                        pCtx->ClearRenderTarget(pRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                        pCtx->SetPipelineState(pPSO);
                        MultiDrawItem DrawItems[] =
                            {
                                {3, 0},
                                {3, 0},
                            };
                        MultiDrawAttribs drawAttrs{_countof(DrawItems), DrawItems, DRAW_FLAG_VERIFY_ALL};
                        pCtx->MultiDraw(drawAttrs);

                        pSwapChain->Present();
                    }

                    RefCntAutoPtr<IShader> pVS2, pPS2;
                    CreateShaders(pCache, pVS2, pPS2, true);
                    EXPECT_EQ(pVS, pVS2);
                    EXPECT_EQ(pPS, pPS);
                }

                {
                    RefCntAutoPtr<IShader> pVS, pPS;
                    CreateShaders(pCache, pVS, pPS, true);
                }

                pData.Release();
                pCache->WriteToBlob(ContentVersion, &pData);

                if (HotReload)
                    EXPECT_EQ(pCache->Reload(), 0u);
            }
        }
    }
}

TEST(RenderStateCacheTest, NonSeparableProgramBindingConflict)
{
    // This test reproduces the issue where VS and PS assign different
    // binding indices to shared uniform blocks when separate_shader_objects
    // is disabled, causing GL link errors.
    //
    // VS: cbPositions + cbColors
    // PS: cbColors only
    //
    // Without the fix in Archiver_GL.cpp, SPIRV-Cross emits:
    //   VS: cbPositions->binding 0, cbColors->binding 1
    //   PS: cbColors->binding 0
    // causing "buffer block with binding 0 has mismatching definitions"

    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    if (!pDevice->GetDeviceInfo().IsGLDevice())
    {
        GTEST_SKIP() << "This test is only applicable to OpenGL backend";
    }

    GPUTestingEnvironment::ScopedReset AutoReset;

    auto pCache = CreateCache(pDevice, /*HotReload=*/false);
    ASSERT_TRUE(pCache);

    ShaderCreateInfo ShaderCI;
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);

    RefCntAutoPtr<IShader> pVS, pPS;

    // Create VS with cbPositions + cbColors
    {
        ShaderCI.Desc       = {"NonSeparable Test VS", SHADER_TYPE_VERTEX, true};
        ShaderCI.EntryPoint = "main";
        ShaderCI.Source     = HLSL_NonSeparable::NonSeparableTest_VS.c_str();
        pCache->CreateShader(ShaderCI, &pVS);
        ASSERT_NE(pVS, nullptr);
    }

    // Create PS with only cbColors
    {
        ShaderCI.Desc       = {"NonSeparable Test PS", SHADER_TYPE_PIXEL, true};
        ShaderCI.EntryPoint = "main";
        ShaderCI.Source     = HLSL_NonSeparable::NonSeparableTest_PS.c_str();
        pCache->CreateShader(ShaderCI, &pPS);
        ASSERT_NE(pPS, nullptr);
    }

    // Create PSO - this will fail if binding conflict occurs
    auto* pSwapChain = pEnv->GetSwapChain();

    GraphicsPipelineStateCreateInfo PsoCI;
    PsoCI.PSODesc.Name = "NonSeparable Binding Conflict Test";

    PsoCI.pVS = pVS;
    PsoCI.pPS = pPS;

    PsoCI.GraphicsPipeline.NumRenderTargets             = 1;
    PsoCI.GraphicsPipeline.RTVFormats[0]                = pSwapChain->GetDesc().ColorBufferFormat;
    PsoCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;
    PsoCI.GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    RefCntAutoPtr<IPipelineState> pPSO;
    pCache->CreateGraphicsPipelineState(PsoCI, &pPSO);
    ASSERT_NE(pPSO, nullptr) << "PSO creation failed - likely due to binding conflict in non-separable program";
    ASSERT_EQ(pPSO->GetStatus(), PIPELINE_STATE_STATUS_READY);
}

} // namespace
