/*
 *  Copyright 2019-2026 Diligent Graphics LLC
 *  Copyright 2015-2019 Egor Yusov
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

#include "GPUTestingEnvironment.hpp"
#include "TestingSwapChainBase.hpp"
#include "GraphicsTypesX.hpp"

#include "gtest/gtest.h"

extern "C"
{
    int TestSwapChainCInterface(void* pSwapChain);
};

namespace Diligent
{

namespace Testing
{

#if D3D11_SUPPORTED
void ClearRenderTargetReferenceD3D11(ISwapChain* pSwapChain, const float ClearColor[]);
#endif

#if D3D12_SUPPORTED
void ClearRenderTargetReferenceD3D12(ISwapChain* pSwapChain, const float ClearColor[]);
#endif

#if GL_SUPPORTED || GLES_SUPPORTED
void ClearRenderTargetReferenceGL(ISwapChain* pSwapChain, const float ClearColor[]);
#endif

#if VULKAN_SUPPORTED
void ClearRenderTargetReferenceVk(ISwapChain* pSwapChain, const float ClearColor[]);
#endif

#if METAL_SUPPORTED
void ClearRenderTargetReferenceMtl(ISwapChain* pSwapChain, const float ClearColor[]);
#endif

#if WEBGPU_SUPPORTED
void ClearRenderTargetReferenceWebGPU(ISwapChain* pSwapChain, const float ClearColor[]);
#endif

} // namespace Testing

} // namespace Diligent

using namespace Diligent;
using namespace Diligent::Testing;

void ClearRenderTargetReference(IRenderDevice* pDevice,
                                ISwapChain*    pSwapChain,
                                const float    ClearColor[])
{
    RENDER_DEVICE_TYPE deviceType = pDevice->GetDeviceInfo().Type;
    switch (deviceType)
    {
#if D3D11_SUPPORTED
        case RENDER_DEVICE_TYPE_D3D11:
            ClearRenderTargetReferenceD3D11(pSwapChain, ClearColor);
            break;
#endif

#if D3D12_SUPPORTED
        case RENDER_DEVICE_TYPE_D3D12:
            ClearRenderTargetReferenceD3D12(pSwapChain, ClearColor);
            break;
#endif

#if GL_SUPPORTED || GLES_SUPPORTED
        case RENDER_DEVICE_TYPE_GL:
        case RENDER_DEVICE_TYPE_GLES:
            ClearRenderTargetReferenceGL(pSwapChain, ClearColor);
            break;

#endif

#if VULKAN_SUPPORTED
        case RENDER_DEVICE_TYPE_VULKAN:
            ClearRenderTargetReferenceVk(pSwapChain, ClearColor);
            break;
#endif

#if METAL_SUPPORTED
        case RENDER_DEVICE_TYPE_METAL:
            ClearRenderTargetReferenceMtl(pSwapChain, ClearColor);
            break;
#endif

#if WEBGPU_SUPPORTED
        case RENDER_DEVICE_TYPE_WEBGPU:
            ClearRenderTargetReferenceWebGPU(pSwapChain, ClearColor);
            break;
#endif

        default:
            LOG_ERROR_AND_THROW("Unsupported device type");
    }
}

namespace
{

void ReferenceClear(const float ClearColor[])
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice    = pEnv->GetDevice();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();
    IDeviceContext*        pContext   = pEnv->GetDeviceContext();

    if (RefCntAutoPtr<ITestingSwapChain> pTestingSwapChain{pSwapChain, IID_TestingSwapChain})
    {
        pContext->Flush();
        pContext->InvalidateState();
        ClearRenderTargetReference(pDevice, pSwapChain, ClearColor);
        pTestingSwapChain->TakeSnapshot();
    }
}

TEST(ClearRenderTargetTest, AsRenderTarget)
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();
    IDeviceContext*        pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    constexpr float ClearColor[] = {0.25f, 0.5f, 0.75f, 1.0f};
    ReferenceClear(ClearColor);

    ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pContext->ClearRenderTarget(pRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pSwapChain->Present();

    TestSwapChainCInterface(pSwapChain);
}


TEST(ClearRenderTargetTest, AsUnboundRenderTarget)
{
    GPUTestingEnvironment*  pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*          pDevice    = pEnv->GetDevice();
    const RenderDeviceInfo& DeviceInfo = pDevice->GetDeviceInfo();
    if (!(DeviceInfo.IsD3DDevice() || DeviceInfo.IsVulkanDevice()))
    {
        GTEST_SKIP() << "Clearing unbound render target is only supported in Direct3D and Vulkan";
    }

    ISwapChain*     pSwapChain = pEnv->GetSwapChain();
    IDeviceContext* pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    constexpr float ClearColor[] = {0.25f, 0.5f, 0.75f, 1.0f};
    ReferenceClear(ClearColor);

    pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pSwapChain->GetCurrentBackBufferRTV(), ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pSwapChain->Present();

    TestSwapChainCInterface(pSwapChain);
}



TEST(ClearRenderTargetTest, ClearAfterClear)
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();
    IDeviceContext*        pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    constexpr float ClearColor0[] = {0.5f, 0.75f, 0.125f, 1.0f};
    constexpr float ClearColor1[] = {0.75f, 0.875f, 0.25f, 1.0f};
    ReferenceClear(ClearColor1);

    ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[0], ClearColor0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[0], ClearColor1, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pSwapChain->Present();
}



TEST(ClearRenderTargetTest, ClearInactiveRenderTarget)
{
    GPUTestingEnvironment*  pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*          pDevice    = pEnv->GetDevice();
    const RenderDeviceInfo& DeviceInfo = pDevice->GetDeviceInfo();
    if (DeviceInfo.IsVulkanDevice() && !DeviceInfo.Features.IndependentBlend)
    {
        GTEST_SKIP() << "Different attachment write masks require independentBlend on Vulkan";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    IDeviceContext*      pContext   = pEnv->GetDeviceContext();
    ISwapChain*          pSwapChain = pEnv->GetSwapChain();
    const SwapChainDesc& SCDesc     = pSwapChain->GetDesc();

    ShaderCreateInfo ShaderCI;
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);
    ShaderCI.Source         = R"(
float4 VSMain(uint VertexID : SV_VertexID) : SV_Position
{
    return float4(VertexID == 1u ? 3.0 : -1.0, VertexID == 2u ? 3.0 : -1.0, 0.0, 1.0);
})";

    RefCntAutoPtr<IShader> pVS, pPS;
    ShaderCI.EntryPoint = "VSMain";
    ShaderCI.Desc       = {"Clear inactive render target VS", SHADER_TYPE_VERTEX, true};
    pDevice->CreateShader(ShaderCI, &pVS);
    ASSERT_NE(pVS, nullptr);

    ShaderCI.EntryPoint = "PSMain";
    ShaderCI.Desc       = {"Clear inactive render target PS", SHADER_TYPE_PIXEL, true};
    ShaderCI.Source     = R"(
cbuffer DrawConstants
{
    float4 DrawColor;
};
void PSMain(out float4 Color0 : SV_Target0, out float4 Color1 : SV_Target1)
{
    Color0 = DrawColor;
    Color1 = float4(1, 0, 0, 1);
})";
    pDevice->CreateShader(ShaderCI, &pPS);
    ASSERT_NE(pPS, nullptr);

    GraphicsPipelineStateCreateInfo PSOCreateInfo;
    PSOCreateInfo.PSODesc.Name = "Clear inactive render target";
    PSOCreateInfo.pVS          = pVS;
    PSOCreateInfo.pPS          = pPS;

    GraphicsPipelineDesc& GraphicsPipeline = PSOCreateInfo.GraphicsPipeline;

    GraphicsPipeline.NumRenderTargets                                 = 2;
    GraphicsPipeline.RTVFormats[0]                                    = SCDesc.ColorBufferFormat;
    GraphicsPipeline.RTVFormats[1]                                    = SCDesc.ColorBufferFormat;
    GraphicsPipeline.RasterizerDesc.CullMode                          = CULL_MODE_NONE;
    GraphicsPipeline.DepthStencilDesc.DepthEnable                     = False;
    GraphicsPipeline.BlendDesc.RenderTargets[1].RenderTargetWriteMask = COLOR_MASK_NONE;
    RefCntAutoPtr<IPipelineState> pPSO;
    pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &pPSO);
    ASSERT_NE(pPSO, nullptr);

    constexpr float              DrawColor[]    = {1, 0, 0, 1};
    const RefCntAutoPtr<IBuffer> pDrawConstants = pEnv->CreateBuffer({"Draw constants", sizeof(DrawColor), BIND_UNIFORM_BUFFER, USAGE_IMMUTABLE}, DrawColor);
    ASSERT_NE(pDrawConstants, nullptr);

    IShaderResourceVariable* pDrawConstantsVar = pPSO->GetStaticVariableByName(SHADER_TYPE_PIXEL, "DrawConstants");
    ASSERT_NE(pDrawConstantsVar, nullptr);
    pDrawConstantsVar->Set(pDrawConstants);

    RefCntAutoPtr<IShaderResourceBinding> pSRB;
    pPSO->CreateShaderResourceBinding(&pSRB, true);
    ASSERT_NE(pSRB, nullptr);

    const RefCntAutoPtr<ITexture> pRT0 = pEnv->CreateTexture("Active render target", SCDesc.ColorBufferFormat, BIND_RENDER_TARGET, SCDesc.Width, SCDesc.Height);
    ASSERT_NE(pRT0, nullptr);

    constexpr float ClearColor[] = {0, 1, 0, 1};
    ReferenceClear(ClearColor);
    ITextureView* pRTVs[] = {pRT0->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET), pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(_countof(pRTVs), pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[1], nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->SetPipelineState(pPSO);
    pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});

    // The clear must reach RT1, and the following draw must still leave it untouched.
    // Reuse the same SRB to verify that the clear preserves the draw's uniform binding.
    pContext->ClearRenderTarget(pRTVs[1], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    pSwapChain->Present();
}

TEST(ClearRenderTargetTest, ClearInactiveRenderTargetAfterFramebufferCreation)
{
    GPUTestingEnvironment*  pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*          pDevice    = pEnv->GetDevice();
    const RenderDeviceInfo& DeviceInfo = pDevice->GetDeviceInfo();
    if (DeviceInfo.IsVulkanDevice() && !DeviceInfo.Features.IndependentBlend)
    {
        GTEST_SKIP() << "Different attachment write masks require independentBlend on Vulkan";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    IDeviceContext*      pContext   = pEnv->GetDeviceContext();
    ISwapChain*          pSwapChain = pEnv->GetSwapChain();
    const SwapChainDesc& SCDesc     = pSwapChain->GetDesc();

    ShaderCreateInfo ShaderCI;
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);
    ShaderCI.Source         = R"(
float4 VSMain(uint VertexID : SV_VertexID) : SV_Position
{
    return float4(VertexID == 1u ? 3.0 : -1.0, VertexID == 2u ? 3.0 : -1.0, 0.0, 1.0);
}
void PSMain(out float4 Color0 : SV_Target0, out float4 Color1 : SV_Target1)
{
    Color0 = float4(0, 0, 1, 1);
    Color1 = float4(1, 0, 0, 1);
})";

    RefCntAutoPtr<IShader> pVS, pPS;
    ShaderCI.EntryPoint = "VSMain";
    ShaderCI.Desc       = {"Clear inactive render target VS", SHADER_TYPE_VERTEX, true};
    pDevice->CreateShader(ShaderCI, &pVS);
    ASSERT_NE(pVS, nullptr);
    ShaderCI.EntryPoint = "PSMain";
    ShaderCI.Desc       = {"Clear inactive render target PS", SHADER_TYPE_PIXEL, true};
    pDevice->CreateShader(ShaderCI, &pPS);
    ASSERT_NE(pPS, nullptr);

    RenderPassDescX          RPDesc{"Render pass for the new framebuffer"};
    RenderPassAttachmentDesc Attachment;
    Attachment.Format       = SCDesc.ColorBufferFormat;
    Attachment.InitialState = RESOURCE_STATE_RENDER_TARGET;
    Attachment.FinalState   = RESOURCE_STATE_RENDER_TARGET;
    SubpassDescX Subpass;
    for (Uint32 rt = 0; rt < 2; ++rt)
    {
        RPDesc.AddAttachment(Attachment);
        Subpass.AddRenderTarget({rt, RESOURCE_STATE_RENDER_TARGET});
    }
    RPDesc.AddSubpass(Subpass);
    RefCntAutoPtr<IRenderPass> pRenderPass;
    pDevice->CreateRenderPass(RPDesc, &pRenderPass);
    ASSERT_NE(pRenderPass, nullptr);

    GraphicsPipelineStateCreateInfo PSOCreateInfo;
    PSOCreateInfo.PSODesc.Name = "Clear inactive render target";
    PSOCreateInfo.pVS          = pVS;
    PSOCreateInfo.pPS          = pPS;

    GraphicsPipelineDesc& GraphicsPipeline = PSOCreateInfo.GraphicsPipeline;

    GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
    GraphicsPipeline.DepthStencilDesc.DepthEnable = False;
    GraphicsPipeline.pRenderPass                  = pRenderPass;
    RefCntAutoPtr<IPipelineState> pBothTargetsPSO;
    pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &pBothTargetsPSO);
    ASSERT_NE(pBothTargetsPSO, nullptr);

    GraphicsPipeline.pRenderPass                                      = nullptr;
    GraphicsPipeline.NumRenderTargets                                 = 2;
    GraphicsPipeline.RTVFormats[0]                                    = SCDesc.ColorBufferFormat;
    GraphicsPipeline.RTVFormats[1]                                    = SCDesc.ColorBufferFormat;
    GraphicsPipeline.BlendDesc.RenderTargets[1].RenderTargetWriteMask = COLOR_MASK_NONE;
    RefCntAutoPtr<IPipelineState> pMaskedPSO;
    pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &pMaskedPSO);
    ASSERT_NE(pMaskedPSO, nullptr);

    const RefCntAutoPtr<ITexture> pRT0 = pEnv->CreateTexture("Active render target", SCDesc.ColorBufferFormat, BIND_RENDER_TARGET, SCDesc.Width, SCDesc.Height);
    ASSERT_NE(pRT0, nullptr);

    constexpr float ClearColor[] = {0, 1, 0, 1};
    ReferenceClear(ClearColor);
    ITextureView* pRTVs[] = {pRT0->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET), pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(_countof(pRTVs), pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[1], nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->SetPipelineState(pMaskedPSO);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});

    // Creating another framebuffer must preserve the binding used by the clear.
    FramebufferDescX FBDesc{"Framebuffer with reversed render targets"};
    FBDesc.SetRenderPass(pRenderPass).AddAttachment(pRTVs[1]).AddAttachment(pRTVs[0]);
    RefCntAutoPtr<IFramebuffer> pFramebuffer;
    pDevice->CreateFramebuffer(FBDesc, &pFramebuffer);
    ASSERT_NE(pFramebuffer, nullptr);

    pContext->ClearRenderTarget(pRTVs[1], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    pSwapChain->Present();

    // The newly created framebuffer must still write RT1, replacing the first draw's blue with red.
    constexpr float Red[] = {1, 0, 0, 1};
    ReferenceClear(Red);
    BeginRenderPassAttribs BeginRPInfo;
    BeginRPInfo.pRenderPass         = pRenderPass;
    BeginRPInfo.pFramebuffer        = pFramebuffer;
    BeginRPInfo.StateTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    pContext->BeginRenderPass(BeginRPInfo);
    pContext->SetPipelineState(pBothTargetsPSO);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    pContext->EndRenderPass();

    RefCntAutoPtr<ITestingSwapChain> pTestingSwapChain{pSwapChain, IID_TestingSwapChain};
    ASSERT_NE(pTestingSwapChain, nullptr);
    pTestingSwapChain->CompareWithSnapshot(pRT0);
}

TEST(ClearRenderTargetTest, UnboundClearAfterClear)
{
    GPUTestingEnvironment*  pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*          pDevice    = pEnv->GetDevice();
    const RenderDeviceInfo& DeviceInfo = pDevice->GetDeviceInfo();
    if (!(DeviceInfo.IsD3DDevice() || DeviceInfo.IsVulkanDevice()))
    {
        GTEST_SKIP() << "Clearing unbound render target is only supported in Direct3D and Vulkan";
    }

    ISwapChain*     pSwapChain = pEnv->GetSwapChain();
    IDeviceContext* pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    constexpr float ClearColor0[] = {0.125f, 0.5f, 0.75f, 1.0f};
    constexpr float ClearColor1[] = {0.25f, 0.75f, 0.875f, 1.0f};
    ReferenceClear(ClearColor0);

    ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[0], ClearColor0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    TextureDesc TexDesc;
    TexDesc.Name      = "ClearRenderTargetTest.UnboundClearAfterClear";
    TexDesc.Type      = RESOURCE_DIM_TEX_2D;
    TexDesc.Width     = 512;
    TexDesc.Height    = 512;
    TexDesc.Format    = TEX_FORMAT_RGBA8_UNORM;
    TexDesc.BindFlags = BIND_RENDER_TARGET;
    RefCntAutoPtr<ITexture> pTex;
    pEnv->GetDevice()->CreateTexture(TexDesc, nullptr, &pTex);
    ASSERT_NE(pTex, nullptr);
    pContext->ClearRenderTarget(pTex->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET), ClearColor1, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pSwapChain->Present();
}


TEST(ClearRenderTargetTest, ResetRTsAfterClear)
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();
    IDeviceContext*        pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    constexpr float ClearColor[] = {0.125f, 0.375f, 0.5f, 1.0f};
    ReferenceClear(ClearColor);

    ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pSwapChain->Present();
}


TEST(ClearRenderTargetTest, SetRTsAfterClear)
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();
    IDeviceContext*        pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    constexpr float ClearColor1[] = {0.125f, 0.375f, 0.5f, 1.0f};
    ReferenceClear(ClearColor1);

    ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(pRTVs[0], ClearColor1, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    TextureDesc TexDesc;
    TexDesc.Name      = "ClearRenderTargetTest.SetRTsAfterClear";
    TexDesc.Type      = RESOURCE_DIM_TEX_2D;
    TexDesc.Width     = 512;
    TexDesc.Height    = 512;
    TexDesc.Format    = TEX_FORMAT_RGBA8_UNORM;
    TexDesc.BindFlags = BIND_RENDER_TARGET;
    RefCntAutoPtr<ITexture> pTex;
    pEnv->GetDevice()->CreateTexture(TexDesc, nullptr, &pTex);
    ASSERT_NE(pTex, nullptr);

    pRTVs[0] = pTex->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    constexpr float ClearColor2[] = {0.75f, 0.125f, 0.25f, 0.0f};
    pContext->ClearRenderTarget(pRTVs[0], ClearColor2, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pSwapChain->Present();
}


TEST(ClearRenderTargetTest, AsAttachment)
{
    GPUTestingEnvironment* pEnv    = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice = pEnv->GetDevice();
    if (pDevice->GetDeviceInfo().Type == RENDER_DEVICE_TYPE_D3D12)
    {
        GTEST_SKIP() << "D3D12 does not allow render target clears within render pass";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    ISwapChain*     pSwapChain = pEnv->GetSwapChain();
    IDeviceContext* pContext   = pEnv->GetDeviceContext();

    constexpr float ClearColor[] = {0.75f, 0.1875f, 0.375f, 1.0f};
    ReferenceClear(ClearColor);

    RenderPassAttachmentDesc Attachments[1];
    ITextureView*            pRTV = pSwapChain->GetCurrentBackBufferRTV();
    ASSERT_NE(pRTV, nullptr);
    const TextureDesc& BackBufferDesc = pRTV->GetTexture()->GetDesc();
    Attachments[0].Format             = BackBufferDesc.Format;
    Attachments[0].SampleCount        = static_cast<Uint8>(BackBufferDesc.SampleCount);
    Attachments[0].InitialState       = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].FinalState         = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].LoadOp             = ATTACHMENT_LOAD_OP_DISCARD;
    Attachments[0].StoreOp            = ATTACHMENT_STORE_OP_STORE;

    SubpassDesc Subpasses[1] = {};

    Subpasses[0].RenderTargetAttachmentCount = 1;
    AttachmentReference RTAttachmentRef{0, RESOURCE_STATE_RENDER_TARGET};
    Subpasses[0].pRenderTargetAttachments = &RTAttachmentRef;

    RenderPassDesc RPDesc;
    RPDesc.Name            = "Clear attachment test render pass";
    RPDesc.AttachmentCount = _countof(Attachments);
    RPDesc.pAttachments    = Attachments;
    RPDesc.SubpassCount    = _countof(Subpasses);
    RPDesc.pSubpasses      = Subpasses;

    RefCntAutoPtr<IRenderPass> pRenderPass;
    pDevice->CreateRenderPass(RPDesc, &pRenderPass);
    ASSERT_NE(pRenderPass, nullptr);

    FramebufferDesc FBDesc;
    FBDesc.Name               = "Clear attachment test framebuffer";
    FBDesc.pRenderPass        = pRenderPass;
    FBDesc.AttachmentCount    = _countof(Attachments);
    ITextureView* pTexViews[] = {pRTV};
    FBDesc.ppAttachments      = pTexViews;
    RefCntAutoPtr<IFramebuffer> pFramebuffer;
    pDevice->CreateFramebuffer(FBDesc, &pFramebuffer);
    ASSERT_TRUE(pFramebuffer);

    BeginRenderPassAttribs BeginRPInfo;
    BeginRPInfo.pRenderPass         = pRenderPass;
    BeginRPInfo.pFramebuffer        = pFramebuffer;
    BeginRPInfo.StateTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;

    pContext->BeginRenderPass(BeginRPInfo);

    pContext->ClearRenderTarget(pRTV, ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pContext->EndRenderPass();

    pSwapChain->Present();
}

void TestClearWithLoadOp(const float4& ClearColor, Uint32 Subpass)
{
    GPUTestingEnvironment* pEnv       = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice    = pEnv->GetDevice();
    ISwapChain*            pSwapChain = pEnv->GetSwapChain();
    IDeviceContext*        pContext   = pEnv->GetDeviceContext();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    ReferenceClear(ClearColor.Data());

    ITextureView* pRTV = pSwapChain->GetCurrentBackBufferRTV();
    ASSERT_NE(pRTV, nullptr);
    const TextureDesc& BackBufferDesc = pRTV->GetTexture()->GetDesc();

    // One attachment per subpass
    const Uint32 NumAttachments = Subpass + 1;
    const Uint32 NumSubpasses   = Subpass + 1;

    std::vector<RenderPassAttachmentDesc>    Attachments(NumAttachments);
    std::vector<RefCntAutoPtr<ITextureView>> pRTVs(NumAttachments);
    for (Uint32 i = 0; i < NumAttachments; ++i)
    {
        if (i == Subpass)
        {
            pRTVs[i] = pSwapChain->GetCurrentBackBufferRTV();
        }
        else
        {
            TextureDesc TexDesc          = BackBufferDesc;
            TexDesc.Name                 = "Load op clear test texture";
            RefCntAutoPtr<ITexture> pTex = pEnv->CreateTexture(TexDesc);
            ASSERT_NE(pTex, nullptr);
            pRTVs[i] = pTex->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
        }

        Attachments[i].Format       = BackBufferDesc.Format;
        Attachments[i].SampleCount  = static_cast<Uint8>(BackBufferDesc.SampleCount);
        Attachments[i].InitialState = RESOURCE_STATE_RENDER_TARGET;
        Attachments[i].FinalState   = RESOURCE_STATE_RENDER_TARGET;
        Attachments[i].LoadOp       = ATTACHMENT_LOAD_OP_CLEAR;
        Attachments[i].StoreOp      = ATTACHMENT_STORE_OP_STORE;
    }

    std::vector<SubpassDesc>         Subpasses(NumSubpasses);
    std::vector<AttachmentReference> RTAttachmentRefs(NumSubpasses);
    for (Uint32 i = 0; i < NumSubpasses; ++i)
    {
        RTAttachmentRefs[i] = {i, RESOURCE_STATE_RENDER_TARGET};

        Subpasses[i].RenderTargetAttachmentCount = 1;
        Subpasses[i].pRenderTargetAttachments    = &RTAttachmentRefs[i];
    }

    RenderPassDesc RPDesc;
    RPDesc.Name            = "Load op clear test render pass";
    RPDesc.AttachmentCount = NumAttachments;
    RPDesc.pAttachments    = Attachments.data();
    RPDesc.SubpassCount    = NumSubpasses;
    RPDesc.pSubpasses      = Subpasses.data();

    RefCntAutoPtr<IRenderPass> pRenderPass;
    pDevice->CreateRenderPass(RPDesc, &pRenderPass);
    ASSERT_NE(pRenderPass, nullptr);

    FramebufferDesc FBDesc;
    FBDesc.Name            = "Load op clear test framebuffer";
    FBDesc.pRenderPass     = pRenderPass;
    FBDesc.AttachmentCount = RPDesc.AttachmentCount;

    std::vector<ITextureView*> pTexViews(pRTVs.size());
    for (Uint32 i = 0; i < pTexViews.size(); ++i)
        pTexViews[i] = pRTVs[i];

    FBDesc.ppAttachments = pTexViews.data();
    RefCntAutoPtr<IFramebuffer> pFramebuffer;
    pDevice->CreateFramebuffer(FBDesc, &pFramebuffer);
    ASSERT_TRUE(pFramebuffer);

    BeginRenderPassAttribs BeginRPInfo;
    BeginRPInfo.pRenderPass         = pRenderPass;
    BeginRPInfo.pFramebuffer        = pFramebuffer;
    BeginRPInfo.StateTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    std::vector<OptimizedClearValue> ClearValue(NumAttachments);
    ClearValue[Subpass].Color[0] = ClearColor[0];
    ClearValue[Subpass].Color[1] = ClearColor[1];
    ClearValue[Subpass].Color[2] = ClearColor[2];
    ClearValue[Subpass].Color[3] = ClearColor[3];

    BeginRPInfo.ClearValueCount = NumAttachments;
    BeginRPInfo.pClearValues    = ClearValue.data();

    pContext->BeginRenderPass(BeginRPInfo);

    for (Uint32 i = 1; i <= Subpass; ++i)
    {
        pContext->NextSubpass();
    }

    pContext->EndRenderPass();

    pSwapChain->Present();
}


TEST(ClearRenderTargetTest, LoadOpClear)
{
    TestClearWithLoadOp({0.875f, 0.3125, 0.4375, 1.0f}, 0);
}

TEST(ClearRenderTargetTest, LoadOpClear2)
{
    TestClearWithLoadOp({0.375f, 0.75, 0.125, 1.0f}, 2);
}

// TEX_FORMAT_RGB10A2_UNORM has the layout of DXGI_FORMAT_R10G10B10A2_UNORM and GL_RGB10_A2: red in the low 10 bits
// and alpha in the high 2 bits. Check the exact red layout and all components of a mixed-color clear.
TEST(ClearRenderTargetTest, RGB10A2BitLayout)
{
    GPUTestingEnvironment* pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice  = pEnv->GetDevice();
    IDeviceContext*        pContext = pEnv->GetDeviceContext();

    if ((pDevice->GetTextureFormatInfoExt(TEX_FORMAT_RGB10A2_UNORM).BindFlags & BIND_RENDER_TARGET) == 0)
    {
        GTEST_SKIP() << "RGB10A2 render targets are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    TextureDesc TexDesc;
    TexDesc.Name      = "ClearRenderTargetTest.RGB10A2BitLayout";
    TexDesc.Type      = RESOURCE_DIM_TEX_2D;
    TexDesc.Width     = 4;
    TexDesc.Height    = 4;
    TexDesc.Format    = TEX_FORMAT_RGB10A2_UNORM;
    TexDesc.BindFlags = BIND_RENDER_TARGET;
    RefCntAutoPtr<ITexture> pTex;
    pDevice->CreateTexture(TexDesc, nullptr, &pTex);
    ASSERT_NE(pTex, nullptr);

    TexDesc.Name           = "ClearRenderTargetTest.RGB10A2BitLayout staging";
    TexDesc.Usage          = USAGE_STAGING;
    TexDesc.BindFlags      = BIND_NONE;
    TexDesc.CPUAccessFlags = CPU_ACCESS_READ;
    RefCntAutoPtr<ITexture> pStagingTex;
    pDevice->CreateTexture(TexDesc, nullptr, &pStagingTex);
    ASSERT_NE(pStagingTex, nullptr);

    // Some Intel D3D11 drivers return null with DO_NOT_WAIT even after WaitForIdle().
    const MAP_FLAGS MapFlags = pDevice->GetDeviceInfo().Type == RENDER_DEVICE_TYPE_D3D11 ? MAP_FLAG_NONE : MAP_FLAG_DO_NOT_WAIT;

    constexpr float ClearColors[][4] =
        {
            {1, 0, 0, 1},
            {0.125f, 0.25f, 1.0f, 0.5f},
        };
    ITextureView* pRTVs[] = {pTex->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET)};
    for (Uint32 ClearIndex = 0; ClearIndex < _countof(ClearColors); ++ClearIndex)
    {
        SCOPED_TRACE(ClearIndex == 0 ? "Red" : "Mixed");

        pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        pContext->ClearRenderTarget(pRTVs[0], ClearColors[ClearIndex], RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);

        pContext->CopyTexture(CopyTextureAttribs{pTex, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, pStagingTex, RESOURCE_STATE_TRANSITION_MODE_TRANSITION});
        pContext->WaitForIdle();

        MappedTextureSubresource MappedData;
        pContext->MapTextureSubresource(pStagingTex, 0, 0, MAP_READ, MapFlags, nullptr, MappedData);
        ASSERT_NE(MappedData.pData, nullptr);

        for (Uint32 Row = 0; Row < TexDesc.Height; ++Row)
        {
            const Uint8* pRow = static_cast<const Uint8*>(MappedData.pData) + Row * MappedData.Stride;
            for (Uint32 Col = 0; Col < TexDesc.Width; ++Col)
            {
                SCOPED_TRACE(testing::Message() << "Texel (" << Col << ", " << Row << ")");
                Uint32 Texel = 0;
                memcpy(&Texel, pRow + Col * sizeof(Texel), sizeof(Texel));
                if (ClearIndex == 0)
                {
                    constexpr Uint32 RedTexel = (3u << 30) | 0x3FFu;
                    EXPECT_EQ(Texel, RedTexel) << "Expected red in bits 0-9 and alpha in bits 30-31";
                }
                else
                {
                    const Uint32 R = Texel & 0x3FFu;
                    const Uint32 G = (Texel >> 10) & 0x3FFu;
                    const Uint32 B = (Texel >> 20) & 0x3FFu;
                    const Uint32 A = (Texel >> 30) & 0x3u;

                    // Vulkan permits either adjacent integer for non-integral UNORM conversions:
                    // R = 127.875, G = 255.75, B = 1023, A = 1.5.
                    EXPECT_GE(R, 127u);
                    EXPECT_LE(R, 128u);
                    EXPECT_GE(G, 255u);
                    EXPECT_LE(G, 256u);
                    EXPECT_EQ(B, 1023u);
                    EXPECT_GE(A, 1u);
                    EXPECT_LE(A, 2u);
                }
            }
        }
        pContext->UnmapTextureSubresource(pStagingTex, 0, 0);
    }
}

} // namespace
