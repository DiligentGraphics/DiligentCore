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

#include <array>
#include <cstring>
#include <unordered_set>

#include "GPUTestingEnvironment.hpp"
#include "TestingSwapChainBase.hpp"

#include "DataBlobImpl.hpp"
#include "MemoryFileStream.hpp"
#include "GraphicsAccessories.hpp"
#include "Dearchiver.h"
#include "SerializedPipelineState.h"
#include "SerializedShader.h"
#include "ShaderMacroHelper.hpp"
#include "ShaderSourceFactoryUtils.hpp"

#include "ResourceLayoutTestCommon.hpp"
#include "gtest/gtest.h"

#include "InlineShaders/RayTracingTestHLSL.h"
#include "RayTracingTestConstants.hpp"

#include "Timer.hpp"

using namespace Diligent;
using namespace Diligent::Testing;

namespace
{

static constexpr Uint32 ContentVersion = 1234;

constexpr ARCHIVE_DEVICE_DATA_FLAGS GetDeviceBits()
{
    ARCHIVE_DEVICE_DATA_FLAGS DeviceBits = ARCHIVE_DEVICE_DATA_FLAG_NONE;
#if D3D11_SUPPORTED
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_D3D11;
#endif
#if D3D12_SUPPORTED
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_D3D12;
#endif
#if GL_SUPPORTED
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_GL;
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_GLES;
#endif
#if VULKAN_SUPPORTED
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_VULKAN;
#endif
#if METAL_SUPPORTED
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_METAL_MACOS;
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_METAL_IOS;
#endif
#if WEBGPU_SUPPORTED
    DeviceBits = DeviceBits | ARCHIVE_DEVICE_DATA_FLAG_WEBGPU;
#endif
    return DeviceBits;
}

void ArchivePRS(RefCntAutoPtr<IDataBlob>&                  pArchive,
                const char*                                PRS1Name,
                const char*                                PRS2Name,
                RefCntAutoPtr<IPipelineResourceSignature>& pRefPRS_1,
                RefCntAutoPtr<IPipelineResourceSignature>& pRefPRS_2,
                ARCHIVE_DEVICE_DATA_FLAGS                  DeviceBits)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    SerializationDeviceCreateInfo       DeviceCI;
    pArchiverFactory->CreateSerializationDevice(DeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    RefCntAutoPtr<IArchiver> pArchiver;
    pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
    ASSERT_NE(pArchiver, nullptr);

    // PRS 1
    if (PRS1Name != nullptr)
    {
        constexpr SHADER_RESOURCE_VARIABLE_TYPE VarType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;

        constexpr PipelineResourceDesc Resources[] = //
            {
                {SHADER_TYPE_ALL_GRAPHICS, "g_Tex2D_1", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, VarType},
                {SHADER_TYPE_ALL_GRAPHICS, "g_Tex2D_2", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, VarType},
                {SHADER_TYPE_ALL_GRAPHICS, "ConstBuff_1", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, VarType},
                {SHADER_TYPE_ALL_GRAPHICS, "ConstBuff_2", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, VarType}, //
            };

        PipelineResourceSignatureDesc PRSDesc;
        PRSDesc.Name         = PRS1Name;
        PRSDesc.BindingIndex = 0;
        PRSDesc.Resources    = Resources;
        PRSDesc.NumResources = _countof(Resources);

        constexpr ImmutableSamplerDesc ImmutableSamplers[] = //
            {
                {SHADER_TYPE_ALL_GRAPHICS, "g_Tex2D_1_sampler", SamplerDesc{}},
                {SHADER_TYPE_ALL_GRAPHICS, "g_Sampler", SamplerDesc{}} //
            };
        PRSDesc.ImmutableSamplers    = ImmutableSamplers;
        PRSDesc.NumImmutableSamplers = _countof(ImmutableSamplers);

        RefCntAutoPtr<IPipelineResourceSignature> pSerializedPRS[3];
        for (Uint32 i = 0; i < _countof(pSerializedPRS); ++i)
        {
            ResourceSignatureArchiveInfo ArchiveInfo;
            ArchiveInfo.DeviceFlags = DeviceBits;
            pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ArchiveInfo, &pSerializedPRS[i]);
            ASSERT_NE(pSerializedPRS[i], nullptr);
            ASSERT_TRUE(pArchiver->AddPipelineResourceSignature(pSerializedPRS[i]));
            EXPECT_EQ(pArchiver->GetPipelineResourceSignature(PRSDesc.Name), pSerializedPRS[0]);
        }
        EXPECT_EQ(pArchiver->GetPipelineResourceSignature("Non-existing PRS name"), nullptr);

        pDevice->CreatePipelineResourceSignature(PRSDesc, &pRefPRS_1);
        ASSERT_NE(pRefPRS_1, nullptr);
    }

    // PRS 2
    if (PRS2Name != nullptr)
    {
        constexpr SHADER_RESOURCE_VARIABLE_TYPE VarType = SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;

        constexpr PipelineResourceDesc Resources[] = //
            {
                {SHADER_TYPE_COMPUTE, "g_RWTex2D", 2, SHADER_RESOURCE_TYPE_TEXTURE_UAV, VarType},
                {SHADER_TYPE_COMPUTE, "ConstBuff", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, VarType}, //
            };

        PipelineResourceSignatureDesc PRSDesc;
        PRSDesc.Name         = PRS2Name;
        PRSDesc.BindingIndex = 2;
        PRSDesc.Resources    = Resources;
        PRSDesc.NumResources = _countof(Resources);

        RefCntAutoPtr<IPipelineResourceSignature> pSerializedPRS[3];
        for (Uint32 i = 0; i < _countof(pSerializedPRS); ++i)
        {
            ResourceSignatureArchiveInfo ArchiveInfo;
            ArchiveInfo.DeviceFlags = DeviceBits;
            pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ArchiveInfo, &pSerializedPRS[i]);
            ASSERT_NE(pSerializedPRS[i], nullptr);
            ASSERT_TRUE(pArchiver->AddPipelineResourceSignature(pSerializedPRS[i]));
            EXPECT_EQ(pArchiver->GetPipelineResourceSignature(PRSDesc.Name), pSerializedPRS[0]);
        }

        pDevice->CreatePipelineResourceSignature(PRSDesc, &pRefPRS_2);
        ASSERT_NE(pRefPRS_2, nullptr);
    }

    pArchiver->SerializeToBlob(ContentVersion, &pArchive);
    ASSERT_NE(pArchive, nullptr);
}

void UnpackPRS(IDataBlob*                  pArchive,
               const char*                 PRS1Name,
               const char*                 PRS2Name,
               IPipelineResourceSignature* pRefPRS_1,
               IPipelineResourceSignature* pRefPRS_2)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);

    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pArchive));
    pDearchiver->LoadArchive(pArchive, ContentVersion);

    // Unpack PRS 1
    {
        ResourceSignatureUnpackInfo UnpackInfo;
        UnpackInfo.Name                     = PRS1Name;
        UnpackInfo.pDevice                  = pDevice;
        UnpackInfo.SRBAllocationGranularity = 10;

        if (pRefPRS_1 == nullptr)
            GPUTestingEnvironment::SetErrorAllowance(1);

        RefCntAutoPtr<IPipelineResourceSignature> pUnpackedPRS;
        pDearchiver->UnpackResourceSignature(UnpackInfo, &pUnpackedPRS);

        if (pRefPRS_1 != nullptr)
        {
            ASSERT_NE(pUnpackedPRS, nullptr);
            EXPECT_TRUE(pUnpackedPRS->IsCompatibleWith(pRefPRS_1));
        }
        else
        {
            EXPECT_EQ(pUnpackedPRS, nullptr);
        }
    }

    // Unpack PRS 2
    {
        ResourceSignatureUnpackInfo UnpackInfo;
        UnpackInfo.Name                     = PRS2Name;
        UnpackInfo.pDevice                  = pDevice;
        UnpackInfo.SRBAllocationGranularity = 10;

        if (pRefPRS_2 == nullptr)
            TestingEnvironment::SetErrorAllowance(1);

        RefCntAutoPtr<IPipelineResourceSignature> pUnpackedPRS;
        pDearchiver->UnpackResourceSignature(UnpackInfo, &pUnpackedPRS);

        if (pRefPRS_2 != nullptr)
        {
            ASSERT_NE(pUnpackedPRS, nullptr);
            EXPECT_TRUE(pUnpackedPRS->IsCompatibleWith(pRefPRS_2));
        }
        else
        {
            EXPECT_EQ(pUnpackedPRS, nullptr);
        }
    }
}


TEST(ArchiveTest, ResourceSignature)
{
    constexpr char PRS1Name[] = "ArchiveTest.ResourceSignature - PRS 1";
    constexpr char PRS2Name[] = "ArchiveTest.ResourceSignature - PRS 2";

    RefCntAutoPtr<IDataBlob>                  pArchive;
    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_1;
    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_2;
    ArchivePRS(pArchive, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2, GetDeviceBits());
    UnpackPRS(pArchive, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2);
}


TEST(ArchiveTest, RemoveDeviceData)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    const ARCHIVE_DEVICE_DATA_FLAGS CurrentDeviceFlag = RenderDeviceTypeToArchiveDataFlag(pDevice->GetDeviceInfo().Type);
    const ARCHIVE_DEVICE_DATA_FLAGS AllDeviceFlags    = GetDeviceBits();

    if ((AllDeviceFlags & ~CurrentDeviceFlag) == 0)
        GTEST_SKIP() << "Test requires support for at least 2 backends";

    constexpr char PRS1Name[] = "ArchiveTest.RemoveDeviceData - PRS 1";
    constexpr char PRS2Name[] = "ArchiveTest.RemoveDeviceData - PRS 2";

    RefCntAutoPtr<IDataBlob> pArchive1;
    {
        RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_1;
        RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_2;
        ArchivePRS(pArchive1, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2, AllDeviceFlags);
        UnpackPRS(pArchive1, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2);
    }

    {
        RefCntAutoPtr<IDataBlob> pResArhive;
        ASSERT_TRUE(pArchiverFactory->RemoveDeviceData(pArchive1, CurrentDeviceFlag, &pResArhive));

        // Removing a backend leaves the named signatures in the archive.
        ArchiveStats Stats;
        ASSERT_TRUE(pArchiverFactory->GetArchiveStats(pResArhive, Stats, CurrentDeviceFlag));
        EXPECT_EQ(Stats.NumResourceSignatures, 2u);

        // PRS creation must fail
        UnpackPRS(pResArhive, PRS1Name, PRS2Name, nullptr, nullptr);
    }
}


TEST(ArchiveTest, AppendDeviceData)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    const ARCHIVE_DEVICE_DATA_FLAGS CurrentDeviceFlag = RenderDeviceTypeToArchiveDataFlag(pDevice->GetDeviceInfo().Type);
    ARCHIVE_DEVICE_DATA_FLAGS       AllDeviceFlags    = GetDeviceBits() & ~CurrentDeviceFlag;
    // OpenGL and GLES use the same device-specific data.
    // When one is removed, the other is removed too.
    if (CurrentDeviceFlag == ARCHIVE_DEVICE_DATA_FLAG_GLES)
        AllDeviceFlags &= ~ARCHIVE_DEVICE_DATA_FLAG_GL;
    else if (CurrentDeviceFlag == ARCHIVE_DEVICE_DATA_FLAG_GL)
        AllDeviceFlags &= ~ARCHIVE_DEVICE_DATA_FLAG_GLES;

    if (AllDeviceFlags == 0)
        GTEST_SKIP() << "Test requires support for at least 2 backends";

    constexpr char PRS1Name[] = "ArchiveTest.AppendDeviceData - PRS 1";
    constexpr char PRS2Name[] = "ArchiveTest.AppendDeviceData - PRS 2";

    RefCntAutoPtr<IDataBlob> pArchive;
    for (; AllDeviceFlags != 0;)
    {
        const ARCHIVE_DEVICE_DATA_FLAGS DeviceFlag = ExtractLSB(AllDeviceFlags);

        RefCntAutoPtr<IDataBlob>                  pArchive2;
        RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_1;
        RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_2;
        ArchivePRS(pArchive2, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2, DeviceFlag);
        // PRS creation must fail
        UnpackPRS(pArchive2, PRS1Name, PRS2Name, nullptr, nullptr);

        if (pArchive != nullptr)
        {
            RefCntAutoPtr<IDataBlob> pTmpArchive;
            // pArchive  - without DeviceFlag
            // pArchive2 - with DeviceFlag
            ASSERT_TRUE(pArchiverFactory->AppendDeviceData(pArchive, DeviceFlag, pArchive2, &pTmpArchive));
            pArchive = pTmpArchive;
        }
        else
        {
            pArchive = pArchive2;
        }
    }

    RefCntAutoPtr<IDataBlob>                  pArchive3;
    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_1;
    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_2;
    ArchivePRS(pArchive3, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2, CurrentDeviceFlag);

    // Append device data
    {
        RefCntAutoPtr<IDataBlob> pTmpArchive;
        // pArchive  - without CurrentDeviceFlag
        // pArchive3 - with CurrentDeviceFlag
        ASSERT_TRUE(pArchiverFactory->AppendDeviceData(pArchive, CurrentDeviceFlag, pArchive3, &pTmpArchive));
        UnpackPRS(pTmpArchive, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2);
    }
}


class TestBrokenShader : public testing::TestWithParam<std::tuple<ARCHIVE_DEVICE_DATA_FLAGS, bool>>
{};

TEST_P(TestBrokenShader, CompileFailure)
{
    ARCHIVE_DEVICE_DATA_FLAGS DataFlag     = std::get<ARCHIVE_DEVICE_DATA_FLAGS>(GetParam());
    bool                      CompileAsync = std::get<bool>(GetParam());

    ARCHIVE_DEVICE_DATA_FLAGS AllowedBits = GetDeviceBits();
    if ((DataFlag & AllowedBits) == 0)
        GTEST_SKIP() << GetArchiveDeviceDataFlagString(DataFlag) << " is not supported by archiver";

    if ((DataFlag & (ARCHIVE_DEVICE_DATA_FLAG_METAL_MACOS | ARCHIVE_DEVICE_DATA_FLAG_METAL_IOS)) != 0)
        GTEST_SKIP() << "In Metal shaders are compiled when PSO is created";

    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    SerializationDeviceCreateInfo       SerializationDeviceCI;
    SerializationDeviceCI.NumAsyncShaderCompilationThreads = CompileAsync ? 1 : 0;
    pArchiverFactory->CreateSerializationDevice(SerializationDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pArchiverFactory->CreateDefaultShaderSourceStreamFactory("shaders/Archiver", &pShaderSourceFactory);

    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc         = {"Archive test broken shader", SHADER_TYPE_VERTEX, true};
    ShaderCI.EntryPoint   = "main";
    ShaderCI.Source       = "Not even a shader source";
    ShaderCI.CompileFlags = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    const bool IsD3D = DataFlag == ARCHIVE_DEVICE_DATA_FLAG_D3D11 || DataFlag == ARCHIVE_DEVICE_DATA_FLAG_D3D12;
    pEnv->SetErrorAllowance(IsD3D ? 2 : 3, "No worries, errors are expected: testing broken shader\n");
    pEnv->PushExpectedErrorSubstring("Failed to create Shader 'Archive test broken shader'");
    if (DataFlag != ARCHIVE_DEVICE_DATA_FLAG_WEBGPU)
        pEnv->PushExpectedErrorSubstring("Failed to compile shader 'Archive test broken shader'", false);
    if (!IsD3D)
        pEnv->PushExpectedErrorSubstring("Failed to parse shader source", false);

    RefCntAutoPtr<IShader>   pSerializedShader;
    RefCntAutoPtr<IDataBlob> pCompilerOutput;
    pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{DataFlag}, &pSerializedShader, pCompilerOutput.RawDblPtr());
    if (CompileAsync)
    {
        ASSERT_NE(pSerializedShader, nullptr);
        EXPECT_EQ(pSerializedShader->GetStatus(true), SHADER_STATUS_FAILED);
    }
    else
    {
        EXPECT_EQ(pSerializedShader, nullptr);
    }
    EXPECT_NE(pCompilerOutput, nullptr);
}

TEST_P(TestBrokenShader, MissingSourceFile)
{
    ARCHIVE_DEVICE_DATA_FLAGS DataFlag     = std::get<ARCHIVE_DEVICE_DATA_FLAGS>(GetParam());
    bool                      CompileAsync = std::get<bool>(GetParam());

    ARCHIVE_DEVICE_DATA_FLAGS AllowedBits = GetDeviceBits();
    if ((DataFlag & AllowedBits) == 0)
        GTEST_SKIP() << GetArchiveDeviceDataFlagString(DataFlag) << " is not supported by archiver";

    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    SerializationDeviceCreateInfo       SerializationDeviceCI;
    SerializationDeviceCI.NumAsyncShaderCompilationThreads = CompileAsync ? 1 : 0;
    pArchiverFactory->CreateSerializationDevice(SerializationDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pArchiverFactory->CreateDefaultShaderSourceStreamFactory("shaders/Archiver", &pShaderSourceFactory);

    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc                       = {"Archive test broken shader", SHADER_TYPE_VERTEX, true};
    ShaderCI.EntryPoint                 = "main";
    ShaderCI.FilePath                   = "non_existing.shader";
    ShaderCI.pShaderSourceStreamFactory = pShaderSourceFactory;
    ShaderCI.CompileFlags               = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

    pEnv->SetErrorAllowance(3, "No worries, errors are expected: testing broken shader\n");
    pEnv->PushExpectedErrorSubstring("Failed to create Shader 'Archive test broken shader'");
    pEnv->PushExpectedErrorSubstring("Failed to load shader source file 'non_existing.shader'", false);
    pEnv->PushExpectedErrorSubstring("Failed to create input stream for source file non_existing.shader", false);

    RefCntAutoPtr<IShader> pSerializedShader;
    pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{DataFlag}, pSerializedShader.RawDblPtr());
    if (CompileAsync)
    {
        ASSERT_NE(pSerializedShader, nullptr);
        EXPECT_EQ(pSerializedShader->GetStatus(true), SHADER_STATUS_FAILED);
    }
    else
    {
        EXPECT_EQ(pSerializedShader, nullptr);
    }
}

static_assert(ARCHIVE_DEVICE_DATA_FLAG_LAST == 1 << 7, "Please add new device flag to the map");
INSTANTIATE_TEST_SUITE_P(ArchiveTest,
                         TestBrokenShader,
                         testing::Combine(
                             testing::Values<ARCHIVE_DEVICE_DATA_FLAGS>(
                                 ARCHIVE_DEVICE_DATA_FLAG_D3D11,
                                 ARCHIVE_DEVICE_DATA_FLAG_D3D12,
                                 ARCHIVE_DEVICE_DATA_FLAG_GL,
                                 ARCHIVE_DEVICE_DATA_FLAG_GLES,
                                 ARCHIVE_DEVICE_DATA_FLAG_VULKAN,
                                 ARCHIVE_DEVICE_DATA_FLAG_METAL_MACOS,
                                 ARCHIVE_DEVICE_DATA_FLAG_METAL_IOS,
                                 ARCHIVE_DEVICE_DATA_FLAG_WEBGPU),
                             testing::Values<bool>(true, false)),
                         [](const testing::TestParamInfo<std::tuple<ARCHIVE_DEVICE_DATA_FLAGS, bool>>& info) //
                         {
                             std::string Name = GetArchiveDeviceDataFlagString(std::get<ARCHIVE_DEVICE_DATA_FLAGS>(info.param));
                             if (std::get<bool>(info.param))
                                 Name += "_Async";
                             return Name;
                         });

void CreateTestRenderPass1(IRenderDevice*        pDevice,
                           ISerializationDevice* pSerializationDevice,
                           ISwapChain*           pSwapChain,
                           const char*           RPName,
                           IRenderPass**         ppRenderPass,
                           IRenderPass**         ppSerializedRP)
{
    ITextureView* pRTV = pSwapChain->GetCurrentBackBufferRTV();
    ASSERT_NE(pRTV, nullptr);
    const TextureDesc& RTVDesc = pRTV->GetTexture()->GetDesc();

    RenderPassAttachmentDesc Attachments[1];
    Attachments[0].Format       = RTVDesc.Format;
    Attachments[0].SampleCount  = static_cast<Uint8>(RTVDesc.SampleCount);
    Attachments[0].InitialState = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].FinalState   = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].LoadOp       = ATTACHMENT_LOAD_OP_CLEAR;
    Attachments[0].StoreOp      = ATTACHMENT_STORE_OP_STORE;

    SubpassDesc Subpasses[1] = {};

    Subpasses[0].RenderTargetAttachmentCount = 1;
    AttachmentReference RTAttachmentRef{0, RESOURCE_STATE_RENDER_TARGET};
    Subpasses[0].pRenderTargetAttachments = &RTAttachmentRef;

    RenderPassDesc RPDesc;
    RPDesc.Name            = RPName;
    RPDesc.AttachmentCount = _countof(Attachments);
    RPDesc.pAttachments    = Attachments;
    RPDesc.SubpassCount    = _countof(Subpasses);
    RPDesc.pSubpasses      = Subpasses;

    if (ppRenderPass != nullptr)
    {
        pDevice->CreateRenderPass(RPDesc, ppRenderPass);
        ASSERT_NE(*ppRenderPass, nullptr);
    }

    if (ppSerializedRP != nullptr)
    {
        pSerializationDevice->CreateRenderPass(RPDesc, ppSerializedRP);
        ASSERT_NE(*ppSerializedRP, nullptr);
    }
}

void CreateTestRenderPass2(IRenderDevice*        pDevice,
                           ISerializationDevice* pSerializationDevice,
                           ISwapChain*           pSwapChain,
                           const char*           RPName,
                           IRenderPass**         ppRenderPass,
                           IRenderPass**         ppSerializedRP)
{
    ITextureView* pRTV = pSwapChain->GetCurrentBackBufferRTV();
    ITextureView* pDSV = pSwapChain->GetDepthBufferDSV();
    ASSERT_NE(pRTV, nullptr);
    ASSERT_NE(pDSV, nullptr);
    const TextureDesc& RTVDesc = pRTV->GetTexture()->GetDesc();
    const TextureDesc& DSVDesc = pDSV->GetTexture()->GetDesc();

    RenderPassAttachmentDesc Attachments[2];
    Attachments[0].Format       = RTVDesc.Format;
    Attachments[0].SampleCount  = static_cast<Uint8>(RTVDesc.SampleCount);
    Attachments[0].InitialState = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].FinalState   = RESOURCE_STATE_RENDER_TARGET;
    Attachments[0].LoadOp       = ATTACHMENT_LOAD_OP_DISCARD;
    Attachments[0].StoreOp      = ATTACHMENT_STORE_OP_STORE;

    Attachments[1].Format       = DSVDesc.Format;
    Attachments[1].SampleCount  = static_cast<Uint8>(DSVDesc.SampleCount);
    Attachments[1].InitialState = RESOURCE_STATE_DEPTH_WRITE;
    Attachments[1].FinalState   = RESOURCE_STATE_DEPTH_WRITE;
    Attachments[1].LoadOp       = ATTACHMENT_LOAD_OP_CLEAR;
    Attachments[1].StoreOp      = ATTACHMENT_STORE_OP_STORE;

    SubpassDesc Subpasses[1] = {};

    Subpasses[0].RenderTargetAttachmentCount = 1;
    AttachmentReference RTAttachmentRef{0, RESOURCE_STATE_RENDER_TARGET};
    Subpasses[0].pRenderTargetAttachments = &RTAttachmentRef;

    AttachmentReference DSAttachmentRef{1, RESOURCE_STATE_DEPTH_WRITE};
    Subpasses[0].pDepthStencilAttachment = &DSAttachmentRef;

    RenderPassDesc RPDesc;
    RPDesc.Name            = RPName;
    RPDesc.AttachmentCount = _countof(Attachments);
    RPDesc.pAttachments    = Attachments;
    RPDesc.SubpassCount    = _countof(Subpasses);
    RPDesc.pSubpasses      = Subpasses;

    pDevice->CreateRenderPass(RPDesc, ppRenderPass);
    ASSERT_NE(*ppRenderPass, nullptr);

    pSerializationDevice->CreateRenderPass(RPDesc, ppSerializedRP);
    ASSERT_NE(*ppSerializedRP, nullptr);
}

RefCntAutoPtr<IBuffer> CreateTestVertexBuffer(IRenderDevice* pDevice, IDeviceContext* pContext)
{
    struct Vertex
    {
        float4 Pos;
        float3 Color;
        float2 UV;
    };
    constexpr Vertex Vert[] =
        {
            {float4{-1.0f, -0.5f, 0.f, 1.f}, float3{1.f, 0.f, 0.f}, float2{0.0f, 0.0f}},
            {float4{-0.5f, +0.5f, 0.f, 1.f}, float3{0.f, 1.f, 0.f}, float2{0.5f, 1.0f}},
            {float4{+0.0f, -0.5f, 0.f, 1.f}, float3{0.f, 0.f, 1.f}, float2{1.0f, 0.0f}},

            {float4{+0.0f, -0.5f, 0.f, 1.f}, float3{1.f, 0.f, 0.f}, float2{0.0f, 0.0f}},
            {float4{+0.5f, +0.5f, 0.f, 1.f}, float3{0.f, 1.f, 0.f}, float2{0.5f, 1.0f}},
            {float4{+1.0f, -0.5f, 0.f, 1.f}, float3{0.f, 0.f, 1.f}, float2{1.0f, 0.0f}} //
        };
    constexpr Vertex Triangles[] =
        {
            Vert[0], Vert[1], Vert[2],
            Vert[3], Vert[4], Vert[5] //
        };

    RefCntAutoPtr<IBuffer> pVB;
    BufferDesc             BuffDesc;
    BuffDesc.Name      = "Vertex buffer";
    BuffDesc.BindFlags = BIND_VERTEX_BUFFER;
    BuffDesc.Usage     = USAGE_IMMUTABLE;
    BuffDesc.Size      = sizeof(Triangles);

    BufferData InitialData{Triangles, sizeof(Triangles)};
    pDevice->CreateBuffer(BuffDesc, &InitialData, &pVB);
    if (!pVB)
        return pVB;

    pContext->TransitionResourceState({pVB, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_VERTEX_BUFFER, STATE_TRANSITION_FLAG_UPDATE_STATE});

    return pVB;
}

std::array<RefCntAutoPtr<ITexture>, 3> CreateTestGBuffer(GPUTestingEnvironment* pEnv, IDeviceContext* pContext)
{
    constexpr Uint32 Width  = 64;
    constexpr Uint32 Height = 64;

    std::array<RefCntAutoPtr<ITexture>, 3> GBuffer;
    {
        Uint32 InitData[Width * Height] = {};

        for (Uint32 y = 0; y < Height; ++y)
            for (Uint32 x = 0; x < Width; ++x)
                InitData[x + y * Width] = (x & 1 ? 0xFF000000 : 0) | (y & 1 ? 0x00FF0000 : 0) | 0x000000FF;

        for (size_t i = 0; i < GBuffer.size(); ++i)
        {
            GBuffer[i] = pEnv->CreateTexture("", TEX_FORMAT_RGBA8_UNORM, BIND_SHADER_RESOURCE, Width, Height, InitData);

            pContext->TransitionResourceState({GBuffer[i], RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_SHADER_RESOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE});
        }
    }

    return GBuffer;
}

void CreateGraphicsShaders(IRenderDevice*        pDevice,
                           ISerializationDevice* pSerializationDevice,
                           ShaderCreateInfo&     VertexShaderCI,
                           IShader**             ppVS,
                           IShader**             ppSerializedVS,
                           ShaderCreateInfo&     PixelShaderCI,
                           IShader**             ppPS,
                           IShader**             ppSerializedPS)
{
    const GPUTestingEnvironment* pEnv = GPUTestingEnvironment::GetInstance();

    ShaderMacroHelper Macros;
    Macros.AddShaderMacro("TEST_MACRO", 1);

    VertexShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    VertexShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(VertexShaderCI.SourceLanguage);
    VertexShaderCI.Macros         = Macros;

    RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
    pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/Archiver", &pShaderSourceFactory);
    VertexShaderCI.pShaderSourceStreamFactory = pShaderSourceFactory;

    {
        VertexShaderCI.Desc       = {"Archive test vertex shader", SHADER_TYPE_VERTEX, true};
        VertexShaderCI.EntryPoint = "main";
        VertexShaderCI.FilePath   = "VertexShader.vsh";

        if (ppVS != nullptr)
        {
            pDevice->CreateShader(VertexShaderCI, ppVS);
            ASSERT_NE(*ppVS, nullptr);
        }

        pSerializationDevice->CreateShader(VertexShaderCI, ShaderArchiveInfo{GetDeviceBits()}, ppSerializedVS);
        ASSERT_NE(*ppSerializedVS, nullptr);

        RefCntAutoPtr<ISerializedShader> pSerializedVS{*ppSerializedVS, IID_SerializedShader};
        ASSERT_NE(pSerializedVS, nullptr);
        const ARCHIVE_DEVICE_DATA_FLAGS Bits = GetDeviceBits();
        for (const RENDER_DEVICE_TYPE Type : {RENDER_DEVICE_TYPE_D3D11, RENDER_DEVICE_TYPE_D3D12, RENDER_DEVICE_TYPE_VULKAN})
        {
            if (Bits & RenderDeviceTypeToArchiveDataFlag(Type))
                EXPECT_NE(pSerializedVS->GetDeviceShader(Type), nullptr);
        }
    }

    PixelShaderCI = VertexShaderCI;
    {
        PixelShaderCI.Desc.ShaderType = SHADER_TYPE_PIXEL;
        PixelShaderCI.EntryPoint      = "main";
        PixelShaderCI.Desc.Name       = "Archive test pixel shader";
        PixelShaderCI.FilePath        = "PixelShader.psh";

        if (ppPS != nullptr)
        {
            pDevice->CreateShader(PixelShaderCI, ppPS);
            ASSERT_NE(*ppPS, nullptr);
        }

        pSerializationDevice->CreateShader(PixelShaderCI, ShaderArchiveInfo{GetDeviceBits()}, ppSerializedPS);
        ASSERT_NE(*ppSerializedPS, nullptr);

        RefCntAutoPtr<ISerializedShader> pSerializedPS{*ppSerializedPS, IID_SerializedShader};
        ASSERT_NE(pSerializedPS, nullptr);
        const ARCHIVE_DEVICE_DATA_FLAGS Bits = GetDeviceBits();
        for (const RENDER_DEVICE_TYPE Type : {RENDER_DEVICE_TYPE_D3D11, RENDER_DEVICE_TYPE_D3D12, RENDER_DEVICE_TYPE_VULKAN})
        {
            if (Bits & RenderDeviceTypeToArchiveDataFlag(Type))
                EXPECT_NE(pSerializedPS->GetDeviceShader(Type), nullptr);
        }
    }
}

void RenderGraphicsPSOTestImage(IDeviceContext*         pContext,
                                IPipelineState*         pPSO,
                                IRenderPass*            pRenderPass,
                                IShaderResourceBinding* pSRB,
                                IFramebuffer*           pFramebuffer,
                                IBuffer*                pVB)
{
    OptimizedClearValue ClearColor;
    ClearColor.SetColor(TEX_FORMAT_RGBA8_UNORM, 0.25f, 0.5f, 0.75f, 1.0f);

    BeginRenderPassAttribs BeginRPInfo;
    BeginRPInfo.pRenderPass         = pRenderPass;
    BeginRPInfo.pFramebuffer        = pFramebuffer;
    BeginRPInfo.ClearValueCount     = 1;
    BeginRPInfo.pClearValues        = &ClearColor;
    BeginRPInfo.StateTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
    pContext->BeginRenderPass(BeginRPInfo);

    pContext->SetPipelineState(pPSO);
    pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_VERIFY);
    pContext->SetVertexBuffers(0, 1, &pVB, nullptr, RESOURCE_STATE_TRANSITION_MODE_VERIFY, SET_VERTEX_BUFFERS_FLAG_RESET);
    pContext->Draw(DrawAttribs{6, DRAW_FLAG_VERIFY_ALL});

    pContext->EndRenderPass();
}

void SerializeShaderArchive(IArchiver*                pArchiver,
                            ARCHIVE_COMPRESSION_MODE  CompressionMode,
                            RefCntAutoPtr<IDataBlob>& pArchive)
{
    RefCntAutoPtr<IDataBlob> pUncompressed;
    if (CompressionMode != ARCHIVE_COMPRESSION_MODE_NONE)
    {
        ASSERT_TRUE(pArchiver->SerializeToBlob(ContentVersion, &pUncompressed));
        ASSERT_NE(pUncompressed, nullptr);
    }

    ASSERT_TRUE(pArchiver->SerializeToBlob(ContentVersion, &pArchive, CompressionMode));
    ASSERT_NE(pArchive, nullptr);

    if (pUncompressed)
    {
        EXPECT_LT(pArchive->GetSize(), pUncompressed->GetSize());

        IArchiverFactory* pFactory = GPUTestingEnvironment::GetInstance()->GetArchiverFactory();
        ArchiveStats      Original, Packed;
        ASSERT_TRUE(pFactory->GetArchiveStats(pUncompressed, Original));
        ASSERT_TRUE(pFactory->GetArchiveStats(pArchive, Packed));
        EXPECT_EQ(Original.CompressedShaders.NumShaders, 0u);
        EXPECT_EQ(Original.CompressedShaders.DataSize, 0u);
        EXPECT_EQ(Original.UncompressedShaders.DataSize, Original.OriginalShaderDataSize);
        EXPECT_EQ(Packed.UncompressedShaders.NumShaders + Packed.CompressedShaders.NumShaders, Original.UncompressedShaders.NumShaders);
        EXPECT_GT(Packed.CompressedShaders.NumShaders, 0u);
        EXPECT_EQ(Packed.OriginalShaderDataSize, Original.OriginalShaderDataSize);
        EXPECT_LT(Packed.UncompressedShaders.DataSize + Packed.CompressedShaders.DataSize, Packed.OriginalShaderDataSize);

        RefCntAutoPtr<DataBlobImpl>     pStreamData = DataBlobImpl::Create();
        RefCntAutoPtr<MemoryFileStream> pStream     = MemoryFileStream::Create(pStreamData);
        ASSERT_TRUE(pArchiver->SerializeToStream(ContentVersion, pStream, CompressionMode));
        ASSERT_EQ(pStreamData->GetSize(), pArchive->GetSize());
        EXPECT_EQ(std::memcmp(pStreamData->GetConstDataPtr(), pArchive->GetConstDataPtr(), pArchive->GetSize()), 0);

        // Compressing an archive must leave the original shader records intact.
        RefCntAutoPtr<IDataBlob> pUncompressedAgain;
        ASSERT_TRUE(pArchiver->SerializeToBlob(ContentVersion, &pUncompressedAgain));
        ASSERT_NE(pUncompressedAgain, nullptr);
        ASSERT_EQ(pUncompressedAgain->GetSize(), pUncompressed->GetSize());
        EXPECT_EQ(std::memcmp(pUncompressedAgain->GetConstDataPtr(), pUncompressed->GetConstDataPtr(), pUncompressed->GetSize()), 0);
    }
}

void TestGraphicsPipeline(PSO_ARCHIVE_FLAGS        ArchiveFlags,
                          bool                     CompileAsync    = false,
                          ARCHIVE_COMPRESSION_MODE CompressionMode = ARCHIVE_COMPRESSION_MODE_NONE)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();
    ISwapChain*            pSwapChain       = pEnv->GetSwapChain();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    RefCntAutoPtr<IPipelineStateCache> pPSOCache;
    {
        PipelineStateCacheCreateInfo PSOCacheCI;
        PSOCacheCI.Desc.Mode = /*PSO_CACHE_MODE_LOAD |*/ PSO_CACHE_MODE_STORE;
        pDevice->CreatePipelineStateCache(PSOCacheCI, &pPSOCache);
    }

    constexpr char PSOWithResLayoutName[]  = "ArchiveTest.GraphicsPipeline - PSO with Layout";
    constexpr char PSOWithResLayoutName2[] = "ArchiveTest.GraphicsPipeline - PSO with Layout and Render Pass";
    constexpr char PSOWithSignName[]       = "ArchiveTest.GraphicsPipeline - PSO with Signatures";
    constexpr char PRSName[]               = "ArchiveTest.GraphicsPipeline - PRS";
    constexpr char RPName[]                = "ArchiveTest.GraphicsPipeline - RP";
    constexpr char RP2Name[]               = "ArchiveTest.GraphicsPipeline - RP 2";

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    {
        SerializationDeviceCreateInfo DeviceCI;
        DeviceCI.NumAsyncShaderCompilationThreads      = CompileAsync ? 2 : 0;
        DeviceCI.DeviceInfo.Features.SeparablePrograms = pDevice->GetDeviceInfo().Features.SeparablePrograms;

        DeviceCI.Metal.CompileOptionsMacOS = "-sdk macosx metal -std=macos-metal2.0 -mmacos-version-min=10.0";
        DeviceCI.Metal.CompileOptionsiOS   = "-sdk iphoneos metal -std=ios-metal2.0 -mios-version-min=10.0";
        DeviceCI.Metal.MslPreprocessorCmd  = "ls";

        pArchiverFactory->CreateSerializationDevice(DeviceCI, &pSerializationDevice);
        ASSERT_NE(pSerializationDevice, nullptr);
    }

    RefCntAutoPtr<IRenderPass> pRenderPass;
    RefCntAutoPtr<IRenderPass> pSerializedRenderPass, pSerializedRenderPassClone;
    CreateTestRenderPass1(pDevice, pSerializationDevice, pSwapChain, RPName, &pRenderPass, &pSerializedRenderPass);
    CreateTestRenderPass1(pDevice, pSerializationDevice, pSwapChain, RPName, nullptr, &pSerializedRenderPassClone);

    {
        RefCntAutoPtr<IRenderPass> pRenderPass2;
        RefCntAutoPtr<IRenderPass> pSerializedRenderPass2;
        CreateTestRenderPass2(pDevice, pSerializationDevice, pSwapChain, RP2Name, &pRenderPass2, &pSerializedRenderPass2);
    }

    constexpr SHADER_RESOURCE_VARIABLE_TYPE VarType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;

    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS;
    RefCntAutoPtr<IPipelineResourceSignature> pSerializedPRS;
    {
        constexpr PipelineResourceDesc Resources[] = //
            {
                {SHADER_TYPE_PIXEL, "g_GBuffer_Color", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, VarType},
                {SHADER_TYPE_PIXEL, "g_GBuffer_Normal", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, VarType},
                {SHADER_TYPE_PIXEL, "g_GBuffer_Depth", 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, VarType},
                {SHADER_TYPE_ALL_GRAPHICS, "cbConstants", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, VarType} //
            };
        constexpr ImmutableSamplerDesc ImmutableSamplers[] = //
            {
                {SHADER_TYPE_PIXEL, "g_GBuffer_Color_sampler", SamplerDesc{}},
                {SHADER_TYPE_PIXEL, "g_GBuffer_Normal_sampler", SamplerDesc{}},
                {SHADER_TYPE_PIXEL, "g_GBuffer_Depth_sampler", SamplerDesc{}} //
            };
        PipelineResourceSignatureDesc PRSDesc;
        PRSDesc.Name                 = PRSName;
        PRSDesc.Resources            = Resources;
        PRSDesc.NumResources         = _countof(Resources);
        PRSDesc.ImmutableSamplers    = ImmutableSamplers;
        PRSDesc.NumImmutableSamplers = _countof(ImmutableSamplers);

        pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ResourceSignatureArchiveInfo{GetDeviceBits()}, &pSerializedPRS);
        ASSERT_NE(pSerializedPRS, nullptr);

        pDevice->CreatePipelineResourceSignature(PRSDesc, &pRefPRS);
        ASSERT_NE(pRefPRS, nullptr);
    }

    RefCntAutoPtr<IPipelineState> pRefPSOWithLayout;
    RefCntAutoPtr<IPipelineState> pRefPSOWithSign;
    {
        RefCntAutoPtr<IArchiver> pArchiver;
        pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
        ASSERT_NE(pArchiver, nullptr);

        ShaderCreateInfo VertexShaderCI;
        ShaderCreateInfo PixelShaderCI;
        if (CompileAsync)
        {
            VertexShaderCI.CompileFlags |= SHADER_COMPILE_FLAG_ASYNCHRONOUS;
            PixelShaderCI.CompileFlags |= SHADER_COMPILE_FLAG_ASYNCHRONOUS;
        }
        RefCntAutoPtr<IShader> pVS;
        RefCntAutoPtr<IShader> pSerializedVS;
        RefCntAutoPtr<IShader> pPS;
        RefCntAutoPtr<IShader> pSerializedPS;
        CreateGraphicsShaders(pDevice, pSerializationDevice, VertexShaderCI, &pVS, &pSerializedVS, PixelShaderCI, &pPS, &pSerializedPS);

        GraphicsPipelineStateCreateInfo PSOCreateInfo;
        PSOCreateInfo.Flags = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

        GraphicsPipelineDesc& GraphicsPipeline{PSOCreateInfo.GraphicsPipeline};
        GraphicsPipeline.NumRenderTargets             = 1;
        GraphicsPipeline.RTVFormats[0]                = pSwapChain->GetDesc().ColorBufferFormat;
        GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

        constexpr LayoutElement InstancedElems[] =
            {
                LayoutElement{0, 0, 4, VT_FLOAT32},
                LayoutElement{1, 0, 3, VT_FLOAT32},
                LayoutElement{2, 0, 2, VT_FLOAT32} //
            };
        GraphicsPipeline.InputLayout.LayoutElements = InstancedElems;
        GraphicsPipeline.InputLayout.NumElements    = _countof(InstancedElems);

        PSOCreateInfo.pPSOCache = pPSOCache;

        PipelineStateArchiveInfo ArchiveInfo;
        ArchiveInfo.DeviceFlags = GetDeviceBits();
        ArchiveInfo.PSOFlags    = ArchiveFlags;

        // PSO 1 - with resource layout
        {
            PSOCreateInfo.PSODesc.Name = PSOWithResLayoutName;

            constexpr ImmutableSamplerDesc ImmutableSamplers[] = //
                {
                    {SHADER_TYPE_PIXEL, "g_GBuffer_Color", SamplerDesc{}},
                    {SHADER_TYPE_PIXEL, "g_GBuffer_Normal", SamplerDesc{}},
                    {SHADER_TYPE_PIXEL, "g_GBuffer_Depth", SamplerDesc{}} //
                };
            constexpr ShaderResourceVariableDesc Variables[] = //
                {
                    {SHADER_TYPE_ALL_GRAPHICS, "cbConstants", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
                    {SHADER_TYPE_PIXEL, "g_GBuffer_Color", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
                    {SHADER_TYPE_PIXEL, "g_GBuffer_Normal", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
                    {SHADER_TYPE_PIXEL, "g_GBuffer_Depth", SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE},
                    {SHADER_TYPE_PIXEL, "g_Dummy", SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC} //
                };
            PipelineResourceLayoutDesc& LayoutDesc{PSOCreateInfo.PSODesc.ResourceLayout};
            LayoutDesc.ImmutableSamplers    = ImmutableSamplers;
            LayoutDesc.NumImmutableSamplers = _countof(ImmutableSamplers);
            LayoutDesc.Variables            = Variables;
            LayoutDesc.NumVariables         = _countof(Variables);
            LayoutDesc.DefaultVariableType  = VarType;

            PSOCreateInfo.pVS = pVS;
            PSOCreateInfo.pPS = pPS;
            pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &pRefPSOWithLayout);
            ASSERT_NE(pRefPSOWithLayout, nullptr);

            PSOCreateInfo.pVS = pSerializedVS;
            PSOCreateInfo.pPS = pSerializedPS;
            {
                RefCntAutoPtr<IPipelineState> pSerializedPSO;
                pSerializationDevice->CreateGraphicsPipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
                ASSERT_NE(pSerializedPSO, nullptr);
                ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
                EXPECT_EQ(pArchiver->GetPipelineState(PSOCreateInfo.PSODesc.PipelineType, PSOCreateInfo.PSODesc.Name), pSerializedPSO);
                EXPECT_EQ(pArchiver->GetPipelineState(PIPELINE_TYPE_GRAPHICS, "Non-existing PSO name"), nullptr);

                if (!CompileAsync)
                {
                    for (ARCHIVE_DEVICE_DATA_FLAGS Flags = ArchiveInfo.DeviceFlags; Flags != ARCHIVE_DEVICE_DATA_FLAG_NONE;)
                    {
                        const ARCHIVE_DEVICE_DATA_FLAGS Flag        = ExtractLSB(Flags);
                        const Uint32                    ShaderCount = pSerializedPSO.Cast<ISerializedPipelineState>(IID_SerializedPipelineState)->GetPatchedShaderCount(Flag);
                        EXPECT_EQ(ShaderCount, 2u);
                        for (Uint32 ShaderId = 0; ShaderId < ShaderCount; ++ShaderId)
                        {
                            ShaderCreateInfo ShaderCI = pSerializedPSO.Cast<ISerializedPipelineState>(IID_SerializedPipelineState)->GetPatchedShaderCreateInfo(Flag, ShaderId);

                            EXPECT_TRUE(ShaderCI.Desc.ShaderType == SHADER_TYPE_VERTEX || ShaderCI.Desc.ShaderType == SHADER_TYPE_PIXEL);
                            const ShaderCreateInfo& RefCI = ShaderCI.Desc.ShaderType == SHADER_TYPE_VERTEX ? VertexShaderCI : PixelShaderCI;
                            EXPECT_STREQ(ShaderCI.Desc.Name, RefCI.Desc.Name);
                            EXPECT_EQ(ShaderCI.Desc, RefCI.Desc);
                            EXPECT_STREQ(ShaderCI.EntryPoint, RefCI.EntryPoint);
                            EXPECT_TRUE(ShaderCI.ByteCodeSize > 0 || ShaderCI.SourceLength > 0);
                        }
                    }
                }
            }

            {
                PSOCreateInfo.PSODesc.Name        = PSOWithResLayoutName2;
                GraphicsPipeline.NumRenderTargets = 0;
                GraphicsPipeline.RTVFormats[0]    = TEX_FORMAT_UNKNOWN;
                // Use render pass clone to test render pass deduplication later
                GraphicsPipeline.pRenderPass = pSerializedRenderPassClone;
                RefCntAutoPtr<IPipelineState> pSerializedPSO;
                pSerializationDevice->CreateGraphicsPipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
                ASSERT_NE(pSerializedPSO, nullptr);
                ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
                EXPECT_EQ(pArchiver->GetPipelineState(PSOCreateInfo.PSODesc.PipelineType, PSOCreateInfo.PSODesc.Name), pSerializedPSO);
            }

            PSOCreateInfo.PSODesc.ResourceLayout = {};
        }

        // PSO 2 - with explicit resource signatures and render pass
        {
            PSOCreateInfo.PSODesc.Name        = PSOWithSignName;
            GraphicsPipeline.NumRenderTargets = 0;
            GraphicsPipeline.RTVFormats[0]    = TEX_FORMAT_UNKNOWN;

            {
                PSOCreateInfo.pVS = pSerializedVS;
                PSOCreateInfo.pPS = pSerializedPS;

                GraphicsPipeline.pRenderPass = pSerializedRenderPass;

                IPipelineResourceSignature* SerializedSignatures[]{pSerializedPRS};
                PSOCreateInfo.ResourceSignaturesCount = _countof(SerializedSignatures);
                PSOCreateInfo.ppResourceSignatures    = SerializedSignatures;

                RefCntAutoPtr<IPipelineState> pSerializedPSO;
                // Note that render should be deduplicated by the archiver
                pSerializationDevice->CreateGraphicsPipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
                ASSERT_NE(pSerializedPSO, nullptr);
                ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
                EXPECT_EQ(pArchiver->GetPipelineState(PSOCreateInfo.PSODesc.PipelineType, PSOCreateInfo.PSODesc.Name), pSerializedPSO);
            }

            {
                PSOCreateInfo.pVS = pVS;
                PSOCreateInfo.pPS = pPS;

                GraphicsPipeline.pRenderPass = pRenderPass;

                IPipelineResourceSignature* Signatures[] = {pRefPRS};
                PSOCreateInfo.ResourceSignaturesCount    = _countof(Signatures);
                PSOCreateInfo.ppResourceSignatures       = Signatures;

                pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &pRefPSOWithSign);
                ASSERT_NE(pRefPSOWithSign, nullptr);
            }
        }

        RefCntAutoPtr<IDataBlob> pArchive;
        ASSERT_NO_FATAL_FAILURE(SerializeShaderArchive(pArchiver, CompressionMode, pArchive));

        EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pArchive));
        ASSERT_TRUE(pDearchiver->LoadArchive(pArchive, ContentVersion));
    }

    // Unpack Render pass
    RefCntAutoPtr<IRenderPass> pUnpackedRenderPass;
    {
        RenderPassUnpackInfo UnpackInfo;
        UnpackInfo.Name    = RPName;
        UnpackInfo.pDevice = pDevice;

        pDearchiver->UnpackRenderPass(UnpackInfo, &pUnpackedRenderPass);
        ASSERT_NE(pUnpackedRenderPass, nullptr);
        EXPECT_EQ(pUnpackedRenderPass->GetDesc(), pRenderPass->GetDesc());
    }

    // Unpack PSO 1
    {
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.Name         = PSOWithResLayoutName;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.PipelineType = PIPELINE_TYPE_GRAPHICS;
        UnpackInfo.pCache       = pPSOCache;

        RefCntAutoPtr<IPipelineState> pUnpackedPSOWithLayout;
        pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSOWithLayout);
        ASSERT_NE(pUnpackedPSOWithLayout, nullptr);
        ASSERT_EQ(pUnpackedPSOWithLayout->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
        ASSERT_EQ(pRefPSOWithLayout->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);

        EXPECT_EQ(pUnpackedPSOWithLayout->GetGraphicsPipelineDesc(), pRefPSOWithLayout->GetGraphicsPipelineDesc());
        EXPECT_EQ(pUnpackedPSOWithLayout->GetResourceSignatureCount(), pRefPSOWithLayout->GetResourceSignatureCount());

        // OpenGL PRS has immutable samplers as resources, which is not supported in comparator.
        // Metal PRS in the Archiver is generated from SPIRV, in the Engine - from the reflection, and they thus may have different resource order.
        if (!pDevice->GetDeviceInfo().IsGLDevice() && !pDevice->GetDeviceInfo().IsMetalDevice())
        {
            for (Uint32 s = 0, SCnt = std::min(pUnpackedPSOWithLayout->GetResourceSignatureCount(), pRefPSOWithLayout->GetResourceSignatureCount()); s < SCnt; ++s)
            {
                IPipelineResourceSignature* pLhsSign = pUnpackedPSOWithLayout->GetResourceSignature(s);
                IPipelineResourceSignature* pRhsSign = pRefPSOWithLayout->GetResourceSignature(s);
                EXPECT_EQ((pLhsSign != nullptr), (pRhsSign != nullptr));
                if ((pLhsSign != nullptr) != (pRhsSign != nullptr))
                    continue;

                EXPECT_EQ(pLhsSign->GetDesc(), pRhsSign->GetDesc());
                EXPECT_TRUE(pLhsSign->IsCompatibleWith(pRhsSign));
            }
        }

        // Check default PRS cache
        RefCntAutoPtr<IPipelineState> pUnpackedPSOWithLayout2;
        UnpackInfo.Name = PSOWithResLayoutName2;
        pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSOWithLayout2);
        ASSERT_NE(pUnpackedPSOWithLayout2, nullptr);
        ASSERT_EQ(pUnpackedPSOWithLayout2->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);

        EXPECT_EQ(pUnpackedPSOWithLayout2->GetResourceSignatureCount(), 1u);
        EXPECT_TRUE(pUnpackedPSOWithLayout2->GetResourceSignature(0)->IsCompatibleWith(pUnpackedPSOWithLayout->GetResourceSignature(0)));
    }

    // Unpack PSO 2
    RefCntAutoPtr<IPipelineState> pUnpackedPSOWithSign;
    {
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.Name         = PSOWithSignName;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.PipelineType = PIPELINE_TYPE_GRAPHICS;
        UnpackInfo.pCache       = pPSOCache;

        pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSOWithSign);
        ASSERT_NE(pUnpackedPSOWithSign, nullptr);
        ASSERT_EQ(pUnpackedPSOWithSign->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
        ASSERT_EQ(pRefPSOWithSign->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);

        EXPECT_EQ(pUnpackedPSOWithSign->GetGraphicsPipelineDesc(), pRefPSOWithSign->GetGraphicsPipelineDesc());
        EXPECT_EQ(pUnpackedPSOWithSign->GetGraphicsPipelineDesc().pRenderPass, pUnpackedRenderPass);
        EXPECT_EQ(pUnpackedPSOWithSign->GetResourceSignatureCount(), pRefPSOWithSign->GetResourceSignatureCount());

        for (Uint32 s = 0, SCnt = std::min(pUnpackedPSOWithSign->GetResourceSignatureCount(), pRefPSOWithSign->GetResourceSignatureCount()); s < SCnt; ++s)
        {
            IPipelineResourceSignature* pLhsSign = pUnpackedPSOWithSign->GetResourceSignature(s);
            IPipelineResourceSignature* pRhsSign = pRefPSOWithSign->GetResourceSignature(s);
            EXPECT_EQ((pLhsSign != nullptr), (pRhsSign != nullptr));
            if ((pLhsSign != nullptr) != (pRhsSign != nullptr))
                continue;

            EXPECT_EQ(pLhsSign->GetDesc(), pRhsSign->GetDesc());
            EXPECT_TRUE(pLhsSign->IsCompatibleWith(pRhsSign));
        }
    }

    IDeviceContext* pContext = pEnv->GetDeviceContext();

    RefCntAutoPtr<IBuffer> pVB = CreateTestVertexBuffer(pDevice, pContext);
    ASSERT_NE(pVB, nullptr);

    auto GBuffer = CreateTestGBuffer(pEnv, pContext);
    for (const auto& Buff : GBuffer)
        ASSERT_NE(Buff, nullptr);

    RefCntAutoPtr<IBuffer> pConstants;
    {
        struct Constants
        {
            float4 UVScale;
            float4 ColorScale;
            float4 NormalScale;
            float4 DepthScale;
        } Const;
        Const.UVScale     = float4{0.9f, 0.8f, 0.0f, 0.0f};
        Const.ColorScale  = float4{0.15f};
        Const.NormalScale = float4{0.2f};
        Const.DepthScale  = float4{0.1f};

        BufferDesc BuffDesc;
        BuffDesc.Name      = "Constant buffer";
        BuffDesc.BindFlags = BIND_UNIFORM_BUFFER;
        BuffDesc.Usage     = USAGE_IMMUTABLE;
        BuffDesc.Size      = sizeof(Const);

        BufferData InitialData{&Const, sizeof(Const)};
        pDevice->CreateBuffer(BuffDesc, &InitialData, &pConstants);
        ASSERT_NE(pConstants, nullptr);

        pContext->TransitionResourceState({pConstants, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_CONSTANT_BUFFER, STATE_TRANSITION_FLAG_UPDATE_STATE});
    }

    RefCntAutoPtr<IShaderResourceBinding> pSRB;
    {
        pRefPRS->CreateShaderResourceBinding(&pSRB);
        ASSERT_NE(pSRB, nullptr);

        pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_GBuffer_Color")->Set(GBuffer[0]->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_GBuffer_Normal")->Set(GBuffer[1]->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "g_GBuffer_Depth")->Set(GBuffer[2]->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "cbConstants")->Set(pConstants);
    }

    RefCntAutoPtr<IFramebuffer> pFramebuffer;
    {
        ITextureView* pTexViews[] = {pSwapChain->GetCurrentBackBufferRTV()};

        FramebufferDesc FBDesc;
        FBDesc.Name            = "Framebuffer 1";
        FBDesc.pRenderPass     = pRenderPass;
        FBDesc.AttachmentCount = _countof(pTexViews);
        FBDesc.ppAttachments   = pTexViews;
        pDevice->CreateFramebuffer(FBDesc, &pFramebuffer);
        ASSERT_NE(pFramebuffer, nullptr);
    }

    // Draw reference
    if (RefCntAutoPtr<ITestingSwapChain> pTestingSwapChain{pSwapChain, IID_TestingSwapChain})
    {
        RenderGraphicsPSOTestImage(pContext, pRefPSOWithSign, pRenderPass, pSRB, pFramebuffer, pVB);

        // Transition to CopySrc state to use in TakeSnapshot()
        ITexture* pRT = pSwapChain->GetCurrentBackBufferRTV()->GetTexture();
        pContext->TransitionResourceState({pRT, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_COPY_SOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE});

        pContext->Flush();
        pContext->InvalidateState(); // because TakeSnapshot() will clear state in D3D11

        pTestingSwapChain->TakeSnapshot(pRT);
    }

    // Draw
    RenderGraphicsPSOTestImage(pContext, pUnpackedPSOWithSign, pUnpackedRenderPass, pSRB, pFramebuffer, pVB);
    pSwapChain->Present();

    if (pPSOCache)
    {
        RefCntAutoPtr<IDataBlob> pCacheData;
        pPSOCache->GetData(&pCacheData);
        //ASSERT_NE(pCacheData, nullptr); // not implemented for all backends
        //ASSERT_NE(pCacheData->GetSize(), 0u);
    }
}

TEST(ArchiveTest, GraphicsPipeline)
{
    TestGraphicsPipeline(PSO_ARCHIVE_FLAG_NONE);
}

TEST(ArchiveTest, GraphicsPipeline_NoReflection)
{
    TestGraphicsPipeline(PSO_ARCHIVE_FLAG_STRIP_REFLECTION);
}

TEST(ArchiveTest, GraphicsPipeline_Async)
{
    TestGraphicsPipeline(PSO_ARCHIVE_FLAG_NONE, /*CompileAsync = */ true);
}

// Render with an asynchronously compiled pipeline unpacked from a compressed archive.
TEST(ArchiveTest, GraphicsPipeline_CompressedShaders_Async)
{
    TestGraphicsPipeline(PSO_ARCHIVE_FLAG_NONE, /*CompileAsync = */ true, ARCHIVE_COMPRESSION_MODE_HIGH);
}

// Each backend stores one vertex and one pixel shader. The named shader count is archive-wide.
void VerifyShaderArchiveStats(IArchiverFactory* pFactory, const IDataBlob* pArchive)
{
    ArchiveStats Stats;
    ASSERT_TRUE(pFactory->GetArchiveStats(pArchive, Stats));
    EXPECT_EQ(Stats.NumStandaloneShaders, 2u);
    EXPECT_EQ(Stats.ArchiveSize, pArchive->GetSize());

    Uint64 StoredSize   = 0;
    Uint64 OriginalSize = 0;
    for (ARCHIVE_DEVICE_DATA_FLAGS Flags = GetDeviceBits(); Flags != 0;)
    {
        const ARCHIVE_DEVICE_DATA_FLAGS Flag = ExtractLSB(Flags);
        ArchiveStats                    DeviceStats;
        ASSERT_TRUE(pFactory->GetArchiveStats(pArchive, DeviceStats, Flag));
        EXPECT_EQ(DeviceStats.UncompressedShaders.NumShaders + DeviceStats.CompressedShaders.NumShaders, 2u);
        EXPECT_GT(DeviceStats.OriginalShaderDataSize, 0u);

        // OpenGL and GLES share one set of shaders.
        if (Flag != ARCHIVE_DEVICE_DATA_FLAG_GLES)
        {
            StoredSize += DeviceStats.UncompressedShaders.DataSize + DeviceStats.CompressedShaders.DataSize;
            OriginalSize += DeviceStats.OriginalShaderDataSize;
        }
    }
    EXPECT_EQ(Stats.UncompressedShaders.DataSize + Stats.CompressedShaders.DataSize, StoredSize);
    EXPECT_EQ(Stats.OriginalShaderDataSize, OriginalSize);

    ASSERT_TRUE(pFactory->GetArchiveStats(pArchive, Stats, ARCHIVE_DEVICE_DATA_FLAG_NONE));
    EXPECT_EQ(Stats.NumStandaloneShaders, 2u);
    EXPECT_EQ(Stats.ArchiveSize, pArchive->GetSize());
    EXPECT_EQ(Stats.UncompressedShaders.NumShaders, 0u);
    EXPECT_EQ(Stats.CompressedShaders.NumShaders, 0u);
    EXPECT_EQ(Stats.UncompressedShaders.DataSize, 0u);
    EXPECT_EQ(Stats.CompressedShaders.DataSize, 0u);
    EXPECT_EQ(Stats.OriginalShaderDataSize, 0u);
}

void ArchiveGraphicsShaders(bool CompileAsync, ARCHIVE_COMPRESSION_MODE CompressionMode = ARCHIVE_COMPRESSION_MODE_NONE)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    SerializationDeviceCreateInfo SerDeviceCI;
    SerDeviceCI.DeviceInfo.Features.SeparablePrograms = pDevice->GetDeviceInfo().Features.SeparablePrograms;
    SerDeviceCI.NumAsyncShaderCompilationThreads      = CompileAsync ? 4 : 0;
    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    RefCntAutoPtr<IArchiver> pArchiver;
    pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
    ASSERT_NE(pArchiver, nullptr);
    EXPECT_TRUE(pArchiver->IsEmpty());

    ShaderCreateInfo VertexShaderCI;
    ShaderCreateInfo PixelShaderCI;
    if (CompileAsync)
    {
        VertexShaderCI.CompileFlags = SHADER_COMPILE_FLAG_ASYNCHRONOUS;
        PixelShaderCI.CompileFlags  = SHADER_COMPILE_FLAG_ASYNCHRONOUS;
    }
    RefCntAutoPtr<IShader> pSerializedVS, pSerializedVS2;
    RefCntAutoPtr<IShader> pSerializedPS, pSerializedPS2;
    CreateGraphicsShaders(pDevice, pSerializationDevice, VertexShaderCI, nullptr, &pSerializedVS, PixelShaderCI, nullptr, &pSerializedPS);
    CreateGraphicsShaders(pDevice, pSerializationDevice, VertexShaderCI, nullptr, &pSerializedVS2, PixelShaderCI, nullptr, &pSerializedPS2);

    EXPECT_TRUE(pArchiver->AddShader(pSerializedVS));
    EXPECT_TRUE(pArchiver->AddShader(pSerializedPS));
    EXPECT_TRUE(pArchiver->AddShader(pSerializedVS));
    EXPECT_TRUE(pArchiver->AddShader(pSerializedPS));
    EXPECT_TRUE(pArchiver->AddShader(pSerializedVS2));
    EXPECT_TRUE(pArchiver->AddShader(pSerializedPS2));
    EXPECT_FALSE(pArchiver->IsEmpty());

    EXPECT_EQ(pArchiver->GetShader(VertexShaderCI.Desc.Name), pSerializedVS);
    EXPECT_EQ(pArchiver->GetShader(PixelShaderCI.Desc.Name), pSerializedPS);
    EXPECT_EQ(pArchiver->GetShader("Non-existing shader name"), nullptr);

    RefCntAutoPtr<IDataBlob> pArchive;
    ASSERT_NO_FATAL_FAILURE(SerializeShaderArchive(pArchiver, CompressionMode, pArchive));
    EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pArchive));

    ASSERT_NO_FATAL_FAILURE(VerifyShaderArchiveStats(pArchiverFactory, pArchive));

    EXPECT_FALSE(pArchiver->IsEmpty());
    pArchiver->Reset();
    EXPECT_TRUE(pArchiver->IsEmpty());

    ASSERT_TRUE(pDearchiver->LoadArchive(pArchive, ContentVersion, /*MakeCopy = */ true));
    // Clear the archive data to ensure that it is properly copied
    memset(pArchive->GetDataPtr(), 0, pArchive->GetSize());

    auto UnpackShader = [&](const ShaderCreateInfo& CI, RefCntAutoPtr<IShader>& pUnpackedShader) {
        ShaderUnpackInfo UnpackInfo;
        UnpackInfo.Name    = CI.Desc.Name;
        UnpackInfo.pDevice = pDevice;

        pDearchiver->UnpackShader(UnpackInfo, &pUnpackedShader);
        ASSERT_NE(pUnpackedShader, nullptr);
        EXPECT_EQ(pUnpackedShader->GetDesc(), CI.Desc);
        EXPECT_STREQ(pUnpackedShader->GetDesc().Name, CI.Desc.Name);
    };
    RefCntAutoPtr<IShader> pUnpackedVS, pUnpackedPS;
    ASSERT_NO_FATAL_FAILURE(UnpackShader(VertexShaderCI, pUnpackedVS));
    ASSERT_NO_FATAL_FAILURE(UnpackShader(PixelShaderCI, pUnpackedPS));

    // Asynchronous shader creation must retain the shader data after the dearchiver releases the archive.
    pDearchiver->Reset();
    EXPECT_EQ(pUnpackedVS->GetStatus(CompileAsync), SHADER_STATUS_READY);
    EXPECT_EQ(pUnpackedPS->GetStatus(CompileAsync), SHADER_STATUS_READY);
}

TEST(ArchiveTest, Shaders)
{
    ArchiveGraphicsShaders(false);
}

TEST(ArchiveTest, Shaders_Async)
{
    ArchiveGraphicsShaders(true);
}

// Verify that asynchronous shader creation can outlive the compressed archive.
TEST(ArchiveTest, Shaders_Compressed_Async)
{
    ArchiveGraphicsShaders(/*CompileAsync = */ true, ARCHIVE_COMPRESSION_MODE_FAST);
}

TEST(ArchiveTest, NestedLocalAndSystemIncludesOpenGL)
{
    constexpr ARCHIVE_DEVICE_DATA_FLAGS OpenGLDeviceFlags = ARCHIVE_DEVICE_DATA_FLAG_GL | ARCHIVE_DEVICE_DATA_FLAG_GLES;
    if ((GetDeviceBits() & OpenGLDeviceFlags) == 0)
        GTEST_SKIP() << "OpenGL is not supported by archiver";

    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();
    if (pArchiverFactory == nullptr)
        GTEST_SKIP() << "Archiver library is not loaded";

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerializationDeviceCreateInfo{}, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    constexpr Char MainSource[] =
        "#extension GL_GOOGLE_include_directive : enable\n"
        "#include \"Nested/Types.glsl\"\n"
        "layout(location = 0) out vec4 OutColor;\n"
        "void main()\n"
        "{\n"
        "    OutColor = GetLocalColor() + GetSystemColor() + GetFallbackColor() + GetLocalOnlyColor() + GetSystemOnlyColor();\n"
        "}\n";

    auto pShaderSourceFactory = CreateMemoryShaderSourceFactory(
        {
            {"Shaders/Main.glsl", MainSource},
            {"Shaders/Nested/Types.glsl",
             "#include \"Config.glsl\"\n"
             "#include <Config.glsl>\n"
             "#include \"Fallback.glsl\"\n"
             "#include \"LocalOnly.glsl\"\n"
             "#include <SystemOnly.glsl>\n"
             "vec4 GetLocalColor() { return vec4(float(LOCAL_VALUE), 0.0, 0.0, 0.0); }\n"
             "vec4 GetSystemColor() { return vec4(0.0, float(SYSTEM_VALUE), 0.0, 0.0); }\n"
             "vec4 GetFallbackColor() { return vec4(0.0, 0.0, float(FALLBACK_VALUE), 0.0); }\n"
             "vec4 GetLocalOnlyColor() { return vec4(float(LOCAL_ONLY_VALUE)); }\n"
             "vec4 GetSystemOnlyColor() { return vec4(float(SYSTEM_ONLY_VALUE)); }\n"},
            {"Shaders/Nested/Config.glsl",
             "#define LOCAL_VALUE 1\n"},
            {"Config.glsl",
             "#define SYSTEM_VALUE 1\n"},
            {"Fallback.glsl",
             "#define FALLBACK_VALUE 1\n"},
            {"Shaders/Nested/LocalOnly.glsl",
             "#define LOCAL_ONLY_VALUE 0\n"},
            {"LocalOnly.glsl",
             "#error The search path must not be used when the local source exists\n"},
            {"Shaders/Nested/SystemOnly.glsl",
             "#error A system include must not be resolved relative to its includer\n"},
            {"SystemOnly.glsl",
             "#define SYSTEM_ONLY_VALUE 0\n"},
        },
        false);
    ASSERT_NE(pShaderSourceFactory, nullptr);

    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc                       = {"Archive test nested OpenGL includes", SHADER_TYPE_PIXEL};
    ShaderCI.FilePath                   = "Shaders/Main.glsl";
    ShaderCI.EntryPoint                 = "main";
    ShaderCI.SourceLanguage             = SHADER_SOURCE_LANGUAGE_GLSL;
    ShaderCI.pShaderSourceStreamFactory = pShaderSourceFactory;

    RefCntAutoPtr<IShader> pSerializedShader;
    pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{OpenGLDeviceFlags}, &pSerializedShader);
    ASSERT_NE(pSerializedShader, nullptr);
    EXPECT_EQ(pSerializedShader->GetStatus(true), SHADER_STATUS_READY);
}

namespace HLSL
{

// Test shader source as string
const std::string ComputePSOTest_CS{R"(

VK_IMAGE_FORMAT("rgba8") RWTexture2D</*format=rgba8*/ float4> g_tex2DUAV : register(u0);

cbuffer cbConstants
{
    uint2 g_TexDim;
    uint2 g_TileDim;
}

StructuredBuffer<float> g_CoordinateScaleBuffer;

// Use output buffer to test https://github.com/KhronosGroup/SPIRV-Cross/issues/2613
RWStructuredBuffer<float> g_OutputBuffer;

[numthreads(16, 16, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= g_TexDim.x || DTid.y >= g_TexDim.y)
        return;

    g_tex2DUAV[DTid.xy] = float4(float2(DTid.xy % g_TileDim.xy) / float2(g_CoordinateScaleBuffer[DTid.x], g_CoordinateScaleBuffer[DTid.y]), 0.0, 1.0);
    g_OutputBuffer[DTid.x] = g_CoordinateScaleBuffer[DTid.x];
}

)"};

} // namespace HLSL


void CreateComputeShader(IRenderDevice*        pDevice,
                         ISerializationDevice* pSerializationDevice,
                         ShaderCreateInfo&     ShaderCI,
                         IShader**             ppCS,
                         IShader**             ppSerializedCS)
{
    const GPUTestingEnvironment* pEnv = GPUTestingEnvironment::GetInstance();

    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);

    ShaderCI.Desc       = {"Compute shader test", SHADER_TYPE_COMPUTE, true};
    ShaderCI.EntryPoint = "main";
    // Test shader source string
    ShaderCI.Source = HLSL::ComputePSOTest_CS.c_str();

    ShaderCI.CompileFlags |= SHADER_COMPILE_FLAG_HLSL_TO_SPIRV_VIA_GLSL;

    if (ppCS != nullptr)
        pDevice->CreateShader(ShaderCI, ppCS);

    if (ppSerializedCS != nullptr)
    {
        ARCHIVE_DEVICE_DATA_FLAGS DeviceBits = GetDeviceBits();
#if PLATFORM_MACOS
        // Compute shaders are not supported in OpenGL on macOS
        DeviceBits &= ~(ARCHIVE_DEVICE_DATA_FLAG_GL | ARCHIVE_DEVICE_DATA_FLAG_GLES);
#endif
        pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{DeviceBits}, ppSerializedCS);
    }
}

void TestComputePipeline(PSO_ARCHIVE_FLAGS ArchiveFlags, bool CompileAsync = false)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IDeviceContext*        pContext         = pEnv->GetDeviceContext();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    if (!pDevice->GetDeviceInfo().Features.ComputeShaders)
        GTEST_SKIP() << "Compute shaders are not supported by device";

    constexpr char PSO1Name[] = "ArchiveTest.ComputePipeline - PSO";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    ISwapChain*          pSwapChain = pEnv->GetSwapChain();
    const SwapChainDesc& SCDesc     = pSwapChain->GetDesc();

    ComputeShaderReference(pSwapChain);
    pContext->Flush();
    pContext->InvalidateState(); // because TakeSnapshot() clears state in D3D11

    RefCntAutoPtr<ITestingSwapChain> pTestingSwapChain{pSwapChain, IID_TestingSwapChain};
    if (!pTestingSwapChain)
    {
        GTEST_SKIP() << "Compute shader test requires testing swap chain";
    }

    SerializationDeviceCreateInfo SerDeviceCI;
    SerDeviceCI.DeviceInfo.Features.SeparablePrograms = pDevice->GetDeviceInfo().Features.SeparablePrograms;
    SerDeviceCI.NumAsyncShaderCompilationThreads      = CompileAsync ? 2 : 0;
    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS;
    RefCntAutoPtr<IPipelineResourceSignature> pSerializedPRS;
    {
        constexpr PipelineResourceDesc Resources[] = {
            {SHADER_TYPE_COMPUTE, "g_tex2DUAV", 1, SHADER_RESOURCE_TYPE_TEXTURE_UAV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC, PIPELINE_RESOURCE_FLAG_NONE, {WEB_GPU_BINDING_TYPE_WRITE_ONLY_TEXTURE_UAV, RESOURCE_DIM_TEX_2D, TEX_FORMAT_RGBA8_UNORM}},
            {SHADER_TYPE_COMPUTE, "cbConstants", 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
            {SHADER_TYPE_COMPUTE, "g_CoordinateScaleBuffer", 1, SHADER_RESOURCE_TYPE_BUFFER_SRV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
            {SHADER_TYPE_COMPUTE, "g_OutputBuffer", 1, SHADER_RESOURCE_TYPE_BUFFER_UAV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC},
        };

        PipelineResourceSignatureDesc PRSDesc;
        PRSDesc.Name         = "ArchiveTest.ComputePipeline - PRS";
        PRSDesc.Resources    = Resources;
        PRSDesc.NumResources = _countof(Resources);

        pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ResourceSignatureArchiveInfo{GetDeviceBits()}, &pSerializedPRS);
        ASSERT_NE(pSerializedPRS, nullptr);

        pDevice->CreatePipelineResourceSignature(PRSDesc, &pRefPRS);
        ASSERT_NE(pRefPRS, nullptr);
    }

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

    RefCntAutoPtr<IPipelineState> pRefPSO;
    {
        RefCntAutoPtr<IArchiver> pArchiver;
        pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
        ASSERT_NE(pArchiver, nullptr);

        ShaderCreateInfo ShaderCI;
        ShaderCI.CompileFlags = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;
        RefCntAutoPtr<IShader> pCS;
        RefCntAutoPtr<IShader> pSerializedCS;
        CreateComputeShader(pDevice, pSerializationDevice, ShaderCI, &pCS, &pSerializedCS);

        ASSERT_NE(pCS, nullptr);
        ASSERT_NE(pSerializedCS, nullptr);
        {
            ComputePipelineStateCreateInfo PSOCreateInfo;
            PSOCreateInfo.PSODesc.Name         = PSO1Name;
            PSOCreateInfo.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;
            PSOCreateInfo.pCS                  = pCS;
            PSOCreateInfo.Flags                = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

            IPipelineResourceSignature* Signatures[] = {pRefPRS};
            PSOCreateInfo.ResourceSignaturesCount    = _countof(Signatures);
            PSOCreateInfo.ppResourceSignatures       = Signatures;

            pDevice->CreateComputePipelineState(PSOCreateInfo, &pRefPSO);
            ASSERT_NE(pRefPSO, nullptr);
        }

        RefCntAutoPtr<IDataBlob> pArchive;
        RefCntAutoPtr<IDataBlob> pSignArchive;
        {
            ComputePipelineStateCreateInfo PSOCreateInfo;
            PSOCreateInfo.PSODesc.Name         = PSO1Name;
            PSOCreateInfo.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;
            PSOCreateInfo.pCS                  = pSerializedCS;
            PSOCreateInfo.Flags                = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

            IPipelineResourceSignature* Signatures[] = {pSerializedPRS};
            PSOCreateInfo.ResourceSignaturesCount    = _countof(Signatures);
            PSOCreateInfo.ppResourceSignatures       = Signatures;

            PipelineStateArchiveInfo ArchiveInfo;
            ArchiveInfo.DeviceFlags = GetDeviceBits();
#if PLATFORM_MACOS
            // Compute shaders are not supported in OpenGL on macOS
            ArchiveInfo.DeviceFlags &= ~(ARCHIVE_DEVICE_DATA_FLAG_GL | ARCHIVE_DEVICE_DATA_FLAG_GLES);
#endif
            ArchiveInfo.PSOFlags = ArchiveFlags;
            RefCntAutoPtr<IPipelineState> pSerializedPSO;
            pSerializationDevice->CreateComputePipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
            ASSERT_NE(pSerializedPSO, nullptr);
            ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
            EXPECT_FALSE(pArchiver->IsEmpty());
            EXPECT_EQ(pArchiver->GetPipelineState(PSOCreateInfo.PSODesc.PipelineType, PSOCreateInfo.PSODesc.Name), pSerializedPSO);
            EXPECT_EQ(pArchiver->GetPipelineState(PIPELINE_TYPE_COMPUTE, "Non-existing PSO name"), nullptr);

            {
                pArchiver->SerializeToBlob(ContentVersion, &pArchive);
                ASSERT_NE(pArchive, nullptr);
                EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pArchive));

                ArchiveStats Stats;
                ASSERT_TRUE(pArchiverFactory->GetArchiveStats(pArchive, Stats));
                EXPECT_EQ(Stats.NumComputePipelines, 1u);
                EXPECT_EQ(Stats.NumResourceSignatures, (ArchiveFlags & PSO_ARCHIVE_FLAG_DO_NOT_PACK_SIGNATURES) ? 0u : 1u);
            }

            if (ArchiveFlags & PSO_ARCHIVE_FLAG_DO_NOT_PACK_SIGNATURES)
            {
                pArchiver->Reset();
                EXPECT_TRUE(pArchiver->IsEmpty());
                ASSERT_TRUE(pArchiver->AddPipelineResourceSignature(pSerializedPRS));
                EXPECT_FALSE(pArchiver->IsEmpty());

                pArchiver->SerializeToBlob(ContentVersion, &pSignArchive);
                ASSERT_NE(pSignArchive, nullptr);
                EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pSignArchive));
            }
        }

        pDearchiver->LoadArchive(pArchive, ContentVersion);
        if (pSignArchive)
            pDearchiver->LoadArchive(pSignArchive, ContentVersion);
    }

    // Unpack PSO
    RefCntAutoPtr<IPipelineState> pUnpackedPSO;
    {
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.Name         = PSO1Name;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.PipelineType = PIPELINE_TYPE_COMPUTE;

        pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSO);
        ASSERT_NE(pUnpackedPSO, nullptr);
    }

    RefCntAutoPtr<IShaderResourceBinding> pSRB;
    pRefPRS->CreateShaderResourceBinding(&pSRB);
    ASSERT_NE(pSRB, nullptr);

    const auto Dispatch = [&](IPipelineState* pPSO, ITextureView* pTextureUAV) //
    {
        pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "g_tex2DUAV")->Set(pTextureUAV);
        pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "cbConstants")->Set(pConstantsCB);
        pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "g_CoordinateScaleBuffer")->Set(pCoordinateScaleBuffer->GetDefaultView(BUFFER_VIEW_SHADER_RESOURCE));
        pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "g_OutputBuffer")->Set(pOutputBuffer->GetDefaultView(BUFFER_VIEW_UNORDERED_ACCESS));

        pContext->SetPipelineState(pPSO);
        pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        DispatchComputeAttribs DispatchAttribs;
        DispatchAttribs.ThreadGroupCountX = (SCDesc.Width + 15) / 16;
        DispatchAttribs.ThreadGroupCountY = (SCDesc.Height + 15) / 16;
        pContext->DispatchCompute(DispatchAttribs);
    };

    ASSERT_EQ(pRefPSO->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);

    // Dispatch using reference PSO
    Dispatch(pRefPSO, pTestingSwapChain->GetCurrentBackBufferUAV());
    pSwapChain->Present();

    ASSERT_EQ(pUnpackedPSO->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);

    // Dispatch using unpacked PSO
    Dispatch(pUnpackedPSO, pTestingSwapChain->GetCurrentBackBufferUAV());
    pSwapChain->Present();
}

TEST(ArchiveTest, ComputePipeline)
{
    TestComputePipeline(PSO_ARCHIVE_FLAG_NONE);
}

TEST(ArchiveTest, ComputePipeline_NoReflection)
{
    TestComputePipeline(PSO_ARCHIVE_FLAG_STRIP_REFLECTION);
}

TEST(ArchiveTest, ComputePipeline_SplitArchive)
{
    TestComputePipeline(PSO_ARCHIVE_FLAG_DO_NOT_PACK_SIGNATURES);
}

TEST(ArchiveTest, ComputePipeline_NoReflection_SplitArchive)
{
    TestComputePipeline(PSO_ARCHIVE_FLAG_STRIP_REFLECTION | PSO_ARCHIVE_FLAG_DO_NOT_PACK_SIGNATURES);
}

TEST(ArchiveTest, ComputePipeline_Async)
{
    TestComputePipeline(PSO_ARCHIVE_FLAG_NONE, /*CompileAsync = */ true);
}

TEST(ArchiveTest, ComputePipeline_SplitArchive_Async)
{
    TestComputePipeline(PSO_ARCHIVE_FLAG_DO_NOT_PACK_SIGNATURES, /*CompileAsync = */ true);
}

void TestRayTracingPipeline(bool CompileAsync = false, bool UseCurrentDeviceArchiveFlags = false)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    if (!pEnv->SupportsRayTracing())
        GTEST_SKIP() << "Ray tracing shaders are not supported by device";

    constexpr char PSO1Name[] = "ArchiveTest.RayTracingPipeline - PSO";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    ISwapChain* pSwapChain = pEnv->GetSwapChain();

    RefCntAutoPtr<ITestingSwapChain> pTestingSwapChain{pSwapChain, IID_TestingSwapChain};
    if (!pTestingSwapChain)
    {
        GTEST_SKIP() << "Ray tracing shader test requires testing swap chain";
    }

    SerializationDeviceCreateInfo DeviceCI;
    DeviceCI.D3D12.ShaderVersion = Version{6, 5};
    DeviceCI.Vulkan.ApiVersion   = Version{1, 2};

    DeviceCI.AdapterInfo.RayTracing.CapFlags          = RAY_TRACING_CAP_FLAG_STANDALONE_SHADERS | RAY_TRACING_CAP_FLAG_INLINE_RAY_TRACING;
    DeviceCI.AdapterInfo.RayTracing.MaxRecursionDepth = 32;

    DeviceCI.NumAsyncShaderCompilationThreads = CompileAsync ? 2 : 0;

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(DeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    ARCHIVE_DEVICE_DATA_FLAGS DeviceBits = GetDeviceBits() & (ARCHIVE_DEVICE_DATA_FLAG_D3D12 | ARCHIVE_DEVICE_DATA_FLAG_VULKAN);
    if (UseCurrentDeviceArchiveFlags)
    {
        DeviceBits &= RenderDeviceTypeToArchiveDataFlag(pDevice->GetDeviceInfo().Type);
    }

    const SerializationDeviceInfo& SerializationInfo = pSerializationDevice->GetSerializationDeviceInfo();
    DeviceBits &= SerializationInfo.SupportedArchiveTargets;
    if (SerializationInfo.DXILCompilerVersion == Version{})
        DeviceBits &= ~ARCHIVE_DEVICE_DATA_FLAG_D3D12;
    if (SerializationInfo.SPIRVCompilerVersion == Version{})
        DeviceBits &= ~ARCHIVE_DEVICE_DATA_FLAG_VULKAN;

    if (DeviceBits == ARCHIVE_DEVICE_DATA_FLAG_NONE)
        GTEST_SKIP() << "No supported ray tracing archive target has the required shader compiler";

    RefCntAutoPtr<IPipelineState> pRefPSO;
    {
        RefCntAutoPtr<IArchiver> pArchiver;
        pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
        ASSERT_NE(pArchiver, nullptr);

        ShaderCreateInfo ShaderCI;
        ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
        ShaderCI.ShaderCompiler = SHADER_COMPILER_DXC;
        ShaderCI.HLSLVersion    = {6, 3};
        ShaderCI.EntryPoint     = "main";
        ShaderCI.CompileFlags   = CompileAsync ? SHADER_COMPILE_FLAG_ASYNCHRONOUS : SHADER_COMPILE_FLAG_NONE;

        // Create ray generation shader.
        RefCntAutoPtr<IShader> pRG;
        RefCntAutoPtr<IShader> pSerializedRG;
        {
            ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_GEN;
            ShaderCI.Desc.Name       = "Ray tracing RG";
            ShaderCI.Source          = HLSL::RayTracingTest1_RG.c_str();
            pDevice->CreateShader(ShaderCI, &pRG);
            ASSERT_NE(pRG, nullptr);
            pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{DeviceBits}, &pSerializedRG);
            ASSERT_NE(pSerializedRG, nullptr);
        }

        // Create ray miss shader.
        RefCntAutoPtr<IShader> pRMiss;
        RefCntAutoPtr<IShader> pSerializedRMiss;
        {
            ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_MISS;
            ShaderCI.Desc.Name       = "Miss shader";
            ShaderCI.Source          = HLSL::RayTracingTest1_RM.c_str();
            pDevice->CreateShader(ShaderCI, &pRMiss);
            ASSERT_NE(pRMiss, nullptr);
            pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{DeviceBits}, &pSerializedRMiss);
            ASSERT_NE(pSerializedRMiss, nullptr);
        }

        // Create ray closest hit shader.
        RefCntAutoPtr<IShader> pClosestHit;
        RefCntAutoPtr<IShader> pSerializedClosestHit;
        {
            ShaderCI.Desc.ShaderType = SHADER_TYPE_RAY_CLOSEST_HIT;
            ShaderCI.Desc.Name       = "Ray closest hit shader";
            ShaderCI.Source          = HLSL::RayTracingTest1_RCH.c_str();
            pDevice->CreateShader(ShaderCI, &pClosestHit);
            ASSERT_NE(pClosestHit, nullptr);
            pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{DeviceBits}, &pSerializedClosestHit);
            ASSERT_NE(pSerializedClosestHit, nullptr);
        }

        RayTracingPipelineStateCreateInfo PSOCreateInfo;

        PSOCreateInfo.PSODesc.Name         = "Ray tracing PSO";
        PSOCreateInfo.PSODesc.PipelineType = PIPELINE_TYPE_RAY_TRACING;
        PSOCreateInfo.Flags                = CompileAsync ? PSO_CREATE_FLAG_ASYNCHRONOUS : PSO_CREATE_FLAG_NONE;

        PSOCreateInfo.RayTracingPipeline.MaxRecursionDepth       = 1;
        PSOCreateInfo.PSODesc.ResourceLayout.DefaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;

        {
            const RayTracingGeneralShaderGroup     GeneralShaders[]     = {{"Main", pRG}, {"Miss", pRMiss}};
            const RayTracingTriangleHitShaderGroup TriangleHitShaders[] = {{"HitGroup", pClosestHit}};

            PSOCreateInfo.pGeneralShaders        = GeneralShaders;
            PSOCreateInfo.GeneralShaderCount     = _countof(GeneralShaders);
            PSOCreateInfo.pTriangleHitShaders    = TriangleHitShaders;
            PSOCreateInfo.TriangleHitShaderCount = _countof(TriangleHitShaders);

            pDevice->CreateRayTracingPipelineState(PSOCreateInfo, &pRefPSO);
            ASSERT_NE(pRefPSO, nullptr);
        }
        {
            const RayTracingGeneralShaderGroup     GeneralSerializedShaders[]     = {{"Main", pSerializedRG}, {"Miss", pSerializedRMiss}};
            const RayTracingTriangleHitShaderGroup TriangleHitSerializedShaders[] = {{"HitGroup", pSerializedClosestHit}};

            PSOCreateInfo.pGeneralShaders        = GeneralSerializedShaders;
            PSOCreateInfo.GeneralShaderCount     = _countof(GeneralSerializedShaders);
            PSOCreateInfo.pTriangleHitShaders    = TriangleHitSerializedShaders;
            PSOCreateInfo.TriangleHitShaderCount = _countof(TriangleHitSerializedShaders);
            PSOCreateInfo.PSODesc.Name           = PSO1Name;

            PipelineStateArchiveInfo ArchiveInfo;
            ArchiveInfo.DeviceFlags = DeviceBits;
            RefCntAutoPtr<IPipelineState> pSerializedPSO;
            pSerializationDevice->CreateRayTracingPipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
            ASSERT_NE(pSerializedPSO, nullptr);
            ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
            EXPECT_EQ(pArchiver->GetPipelineState(PSOCreateInfo.PSODesc.PipelineType, PSOCreateInfo.PSODesc.Name), pSerializedPSO);
            EXPECT_EQ(pArchiver->GetPipelineState(PIPELINE_TYPE_RAY_TRACING, "Non-existing PSO name"), nullptr);
        }
        RefCntAutoPtr<IDataBlob> pArchive;
        pArchiver->SerializeToBlob(ContentVersion, &pArchive);
        ASSERT_NE(pArchive, nullptr);

        ArchiveStats Stats;
        ASSERT_TRUE(pArchiverFactory->GetArchiveStats(pArchive, Stats));
        EXPECT_EQ(Stats.NumRayTracingPipelines, 1u);

        EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pArchive));
        pDearchiver->LoadArchive(pArchive, ContentVersion);
    }

    // Unpack PSO
    RefCntAutoPtr<IPipelineState> pUnpackedPSO;
    {
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.Name         = PSO1Name;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.PipelineType = PIPELINE_TYPE_RAY_TRACING;

        pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSO);
        ASSERT_NE(pUnpackedPSO, nullptr);
    }

    // Create BLAS & TLAS
    RefCntAutoPtr<IBottomLevelAS> pBLAS;
    RefCntAutoPtr<ITopLevelAS>    pTLAS;
    IDeviceContext*               pContext       = pEnv->GetDeviceContext();
    const Uint32                  HitGroupStride = 1;
    {
        const auto& Vertices = TestingConstants::TriangleClosestHit::Vertices;

        RefCntAutoPtr<IBuffer> pVertexBuffer;
        {
            BufferDesc BuffDesc;
            BuffDesc.Name      = "Triangle vertices";
            BuffDesc.BindFlags = BIND_RAY_TRACING;
            BuffDesc.Size      = sizeof(Vertices);
            pDevice->CreateBuffer(BuffDesc, nullptr, &pVertexBuffer);
            ASSERT_NE(pVertexBuffer, nullptr);

            pContext->UpdateBuffer(pVertexBuffer, 0, sizeof(Vertices), Vertices, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        }

        // Create & Build BLAS
        {
            BLASBuildTriangleData Triangle;
            Triangle.GeometryName         = "Triangle";
            Triangle.pVertexBuffer        = pVertexBuffer;
            Triangle.VertexStride         = sizeof(Vertices[0]);
            Triangle.VertexOffset         = 0;
            Triangle.VertexCount          = _countof(Vertices);
            Triangle.VertexValueType      = VT_FLOAT32;
            Triangle.VertexComponentCount = 3;
            Triangle.Flags                = RAYTRACING_GEOMETRY_FLAG_OPAQUE;
            Triangle.PrimitiveCount       = Triangle.VertexCount / 3;

            BLASTriangleDesc TriangleDesc;
            TriangleDesc.GeometryName         = Triangle.GeometryName;
            TriangleDesc.MaxVertexCount       = Triangle.VertexCount;
            TriangleDesc.VertexValueType      = Triangle.VertexValueType;
            TriangleDesc.VertexComponentCount = Triangle.VertexComponentCount;
            TriangleDesc.MaxPrimitiveCount    = Triangle.PrimitiveCount;
            TriangleDesc.IndexType            = Triangle.IndexType;

            BottomLevelASDesc ASDesc;
            ASDesc.Name          = "Triangle BLAS";
            ASDesc.pTriangles    = &TriangleDesc;
            ASDesc.TriangleCount = 1;

            pDevice->CreateBLAS(ASDesc, &pBLAS);
            ASSERT_NE(pBLAS, nullptr);

            // Create scratch buffer
            RefCntAutoPtr<IBuffer> ScratchBuffer;

            BufferDesc BuffDesc;
            BuffDesc.Name      = "BLAS Scratch Buffer";
            BuffDesc.Usage     = USAGE_DEFAULT;
            BuffDesc.BindFlags = BIND_RAY_TRACING;
            BuffDesc.Size      = std::max(pBLAS->GetScratchBufferSizes().Build, pBLAS->GetScratchBufferSizes().Update);

            pDevice->CreateBuffer(BuffDesc, nullptr, &ScratchBuffer);
            ASSERT_NE(ScratchBuffer, nullptr);

            BuildBLASAttribs Attribs;
            Attribs.pBLAS                       = pBLAS;
            Attribs.BLASTransitionMode          = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
            Attribs.GeometryTransitionMode      = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
            Attribs.pTriangleData               = &Triangle;
            Attribs.TriangleDataCount           = 1;
            Attribs.pScratchBuffer              = ScratchBuffer;
            Attribs.ScratchBufferTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;

            pContext->BuildBLAS(Attribs);
        }

        // Create & Build TLAS
        {
            TLASBuildInstanceData Instance;
            Instance.InstanceName = "Instance";
            Instance.pBLAS        = pBLAS;
            Instance.Flags        = RAYTRACING_INSTANCE_NONE;

            // Create TLAS
            TopLevelASDesc TLASDesc;
            TLASDesc.Name             = "TLAS";
            TLASDesc.MaxInstanceCount = 1;

            pDevice->CreateTLAS(TLASDesc, &pTLAS);
            ASSERT_NE(pTLAS, nullptr);

            // Create scratch buffer
            RefCntAutoPtr<IBuffer> ScratchBuffer;

            BufferDesc BuffDesc;
            BuffDesc.Name      = "TLAS Scratch Buffer";
            BuffDesc.Usage     = USAGE_DEFAULT;
            BuffDesc.BindFlags = BIND_RAY_TRACING;
            BuffDesc.Size      = pTLAS->GetScratchBufferSizes().Build;

            pDevice->CreateBuffer(BuffDesc, nullptr, &ScratchBuffer);
            ASSERT_NE(ScratchBuffer, nullptr);

            // create instance buffer
            RefCntAutoPtr<IBuffer> InstanceBuffer;

            BuffDesc.Name      = "TLAS Instance Buffer";
            BuffDesc.Usage     = USAGE_DEFAULT;
            BuffDesc.BindFlags = BIND_RAY_TRACING;
            BuffDesc.Size      = TLAS_INSTANCE_DATA_SIZE;

            pDevice->CreateBuffer(BuffDesc, nullptr, &InstanceBuffer);
            ASSERT_NE(InstanceBuffer, nullptr);

            // Build
            BuildTLASAttribs Attribs;
            Attribs.pTLAS                        = pTLAS;
            Attribs.pInstances                   = &Instance;
            Attribs.InstanceCount                = 1;
            Attribs.HitGroupStride               = HitGroupStride;
            Attribs.BindingMode                  = HIT_GROUP_BINDING_MODE_PER_GEOMETRY;
            Attribs.TLASTransitionMode           = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
            Attribs.BLASTransitionMode           = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
            Attribs.pInstanceBuffer              = InstanceBuffer;
            Attribs.InstanceBufferTransitionMode = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
            Attribs.pScratchBuffer               = ScratchBuffer;
            Attribs.ScratchBufferTransitionMode  = RESOURCE_STATE_TRANSITION_MODE_TRANSITION;

            pContext->BuildTLAS(Attribs);
        }
    }

    const auto CreateSBT = [&](RefCntAutoPtr<IShaderBindingTable>& pSBT, IPipelineState* pPSO) //
    {
        ShaderBindingTableDesc SBTDesc;
        SBTDesc.Name = "SBT";
        SBTDesc.pPSO = pPSO;

        pDevice->CreateSBT(SBTDesc, &pSBT);
        ASSERT_NE(pSBT, nullptr);

        pSBT->BindRayGenShader("Main");
        pSBT->BindMissShader("Miss", 0);
        pSBT->BindHitGroupForGeometry(pTLAS, "Instance", "Triangle", 0, "HitGroup");

        pContext->UpdateSBT(pSBT);
    };

    ASSERT_EQ(pUnpackedPSO->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);
    ASSERT_EQ(pRefPSO->GetStatus(CompileAsync), PIPELINE_STATE_STATUS_READY);

    RefCntAutoPtr<IShaderResourceBinding> pRayTracingSRB;
    pRefPSO->CreateShaderResourceBinding(&pRayTracingSRB, true);
    ASSERT_NE(pRayTracingSRB, nullptr);

    RefCntAutoPtr<IShaderBindingTable> pRefPSO_SBT;
    CreateSBT(pRefPSO_SBT, pRefPSO);

    RefCntAutoPtr<IShaderBindingTable> pUnpackedPSO_SBT;
    CreateSBT(pUnpackedPSO_SBT, pUnpackedPSO);

    pRayTracingSRB->GetVariableByName(SHADER_TYPE_RAY_GEN, "g_TLAS")->Set(pTLAS);

    const SwapChainDesc& SCDesc    = pSwapChain->GetDesc();
    const auto           TraceRays = [&](IPipelineState* pPSO, ITextureView* pTextureUAV, IShaderBindingTable* pSBT) //
    {
        pRayTracingSRB->GetVariableByName(SHADER_TYPE_RAY_GEN, "g_ColorBuffer")->Set(pTextureUAV);

        pContext->SetPipelineState(pPSO);
        pContext->CommitShaderResources(pRayTracingSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        TraceRaysAttribs Attribs;
        Attribs.DimensionX = SCDesc.Width;
        Attribs.DimensionY = SCDesc.Height;
        Attribs.pSBT       = pSBT;

        pContext->TraceRays(Attribs);
    };

    // Reference
    TraceRays(pRefPSO, pTestingSwapChain->GetCurrentBackBufferUAV(), pRefPSO_SBT);

    ITexture* pTexUAV = pTestingSwapChain->GetCurrentBackBufferUAV()->GetTexture();
    pContext->TransitionResourceState({pTexUAV, RESOURCE_STATE_UNKNOWN, RESOURCE_STATE_COPY_SOURCE, STATE_TRANSITION_FLAG_UPDATE_STATE});

    pContext->Flush();

    pTestingSwapChain->TakeSnapshot(pTexUAV);

    // Unpacked
    TraceRays(pUnpackedPSO, pTestingSwapChain->GetCurrentBackBufferUAV(), pUnpackedPSO_SBT);

    pSwapChain->Present();
}

TEST(ArchiveTest, RayTracingPipeline)
{
    TestRayTracingPipeline();
}

TEST(ArchiveTest, RayTracingPipeline_CurrentDevice)
{
    TestRayTracingPipeline(/*CompileAsync = */ false, /*UseCurrentDeviceArchiveFlags = */ true);
}

TEST(ArchiveTest, RayTracingPipeline_Async)
{
    TestRayTracingPipeline(/*CompileAsync = */ true);
}

TEST(ArchiveTest, ResourceSignatureBindings)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();

    if (!pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerializationDeviceCreateInfo{}, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    for (ARCHIVE_DEVICE_DATA_FLAGS AllDeviceBits = GetDeviceBits() & ~(ARCHIVE_DEVICE_DATA_FLAG_METAL_IOS | ARCHIVE_DEVICE_DATA_FLAG_WEBGPU); AllDeviceBits != 0;)
    {
        const ARCHIVE_DEVICE_DATA_FLAGS DeviceBit  = ExtractLSB(AllDeviceBits);
        const RENDER_DEVICE_TYPE        DeviceType = ArchiveDataFlagToRenderDeviceType(DeviceBit);

        const SHADER_TYPE VS_PS = SHADER_TYPE_PIXEL | SHADER_TYPE_VERTEX;
        const SHADER_TYPE PS    = SHADER_TYPE_PIXEL;
        const SHADER_TYPE VS    = SHADER_TYPE_VERTEX;

        // PRS 1
        RefCntAutoPtr<IPipelineResourceSignature> pPRS1;
        {
            const SHADER_RESOURCE_VARIABLE_TYPE VarType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;

            std::vector<PipelineResourceDesc> Resources =
                {
                    // clang-format off
                    {PS,    "g_DiffuseTexs",  100, SHADER_RESOURCE_TYPE_TEXTURE_SRV,      VarType, PIPELINE_RESOURCE_FLAG_RUNTIME_ARRAY},
                    {PS,    "g_NormalTexs",   100, SHADER_RESOURCE_TYPE_TEXTURE_SRV,      VarType, PIPELINE_RESOURCE_FLAG_RUNTIME_ARRAY},
                    {VS_PS, "ConstBuff_1",      1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VarType},
                    {VS_PS, "PerObjectConst",   8, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VarType},
                    {PS,    "g_SubpassInput",   1, SHADER_RESOURCE_TYPE_INPUT_ATTACHMENT, VarType}
                    // clang-format on
                };

            if (DeviceType == RENDER_DEVICE_TYPE_D3D12 || DeviceType == RENDER_DEVICE_TYPE_VULKAN)
                Resources.emplace_back(PS, "g_TLAS", 1, SHADER_RESOURCE_TYPE_ACCEL_STRUCT, VarType);

            PipelineResourceSignatureDesc PRSDesc;
            PRSDesc.Name         = "PRS 1";
            PRSDesc.BindingIndex = 0;
            PRSDesc.Resources    = Resources.data();
            PRSDesc.NumResources = static_cast<Uint32>(Resources.size());

            const ImmutableSamplerDesc ImmutableSamplers[] = //
                {
                    {PS, "g_Sampler", SamplerDesc{}} //
                };
            PRSDesc.ImmutableSamplers    = ImmutableSamplers;
            PRSDesc.NumImmutableSamplers = _countof(ImmutableSamplers);

            pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ResourceSignatureArchiveInfo{DeviceBit}, &pPRS1);
            ASSERT_NE(pPRS1, nullptr);
        }

        // PRS 2
        RefCntAutoPtr<IPipelineResourceSignature> pPRS2;
        {
            const SHADER_RESOURCE_VARIABLE_TYPE VarType = SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;

            const PipelineResourceDesc Resources[] = //
                {
                    // clang-format off
                    {PS,    "g_RWTex2D",   2, SHADER_RESOURCE_TYPE_TEXTURE_UAV, VarType},
                    {VS_PS, "g_TexelBuff", 1, SHADER_RESOURCE_TYPE_BUFFER_SRV,  VarType, PIPELINE_RESOURCE_FLAG_FORMATTED_BUFFER}
                    // clang-format on
                };

            PipelineResourceSignatureDesc PRSDesc;
            PRSDesc.Name         = "PRS 2";
            PRSDesc.BindingIndex = 2;
            PRSDesc.Resources    = Resources;
            PRSDesc.NumResources = _countof(Resources);

            pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ResourceSignatureArchiveInfo{DeviceBit}, &pPRS2);
            ASSERT_NE(pPRS2, nullptr);
        }

        IPipelineResourceSignature* Signatures[] = {pPRS2, pPRS1};
        Char const* const           VBNames[]    = {"VBPosition", "VBTexcoord"};

        PipelineResourceBindingAttribs Info;
        Info.ppResourceSignatures    = Signatures;
        Info.ResourceSignaturesCount = _countof(Signatures);
        Info.ShaderStages            = SHADER_TYPE_ALL_GRAPHICS;
        Info.DeviceType              = DeviceType;

        if (DeviceType == RENDER_DEVICE_TYPE_METAL)
        {
            Info.NumVertexBuffers  = _countof(VBNames);
            Info.VertexBufferNames = VBNames;
        }

        Uint32                         NumBindings = 0;
        const PipelineResourceBinding* Bindings    = nullptr;
        pSerializationDevice->GetPipelineResourceBindings(Info, NumBindings, Bindings);
        ASSERT_NE(NumBindings, 0u);
        ASSERT_NE(Bindings, nullptr);

        const auto CompareBindings = [NumBindings, Bindings](const PipelineResourceBinding* RefBindings, Uint32 Count) //
        {
            EXPECT_EQ(NumBindings, Count);
            if (NumBindings != Count)
                return;

            struct Key
            {
                HashMapStringKey Name;
                SHADER_TYPE      Stages;

                Key(const char* _Name, SHADER_TYPE _Stages) :
                    Name{_Name}, Stages{_Stages} {}

                bool operator==(const Key& Rhs) const noexcept
                {
                    return Name == Rhs.Name && Stages == Rhs.Stages;
                }

                struct Hasher
                {
                    size_t operator()(const Key& key) const noexcept
                    {
                        size_t Hash = key.Name.GetHash();
                        HashCombine(Hash, key.Stages);
                        return Hash;
                    }
                };
            };

            std::unordered_map<Key, const PipelineResourceBinding*, Key::Hasher> BindingMap;
            for (Uint32 i = 0; i < NumBindings; ++i)
                BindingMap.emplace(Key{Bindings[i].Name, Bindings[i].ShaderStages}, Bindings + i);

            for (Uint32 i = 0; i < Count; ++i)
            {
                auto Iter = BindingMap.find(Key{RefBindings[i].Name, RefBindings[i].ShaderStages});
                EXPECT_TRUE(Iter != BindingMap.end());
                if (Iter == BindingMap.end())
                    continue;

                const PipelineResourceBinding& Lhs = *Iter->second;
                const PipelineResourceBinding& Rhs = RefBindings[i];

                EXPECT_EQ(Lhs.Register, Rhs.Register);
                EXPECT_EQ(Lhs.Space, Rhs.Space);
                EXPECT_EQ(Lhs.ArraySize, Rhs.ArraySize);
                EXPECT_EQ(Lhs.ResourceType, Rhs.ResourceType);
            }
        };

        constexpr Uint32 RuntimeArray = 0;
        switch (DeviceType)
        {
            case RENDER_DEVICE_TYPE_D3D11:
            {
                const PipelineResourceBinding RefBindings[] =
                    {
                        // clang-format off
                        {"g_DiffuseTexs",  SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,  0,   0, RuntimeArray},
                        {"g_NormalTexs",   SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,  0, 100, RuntimeArray},
                        {"g_SubpassInput", SHADER_RESOURCE_TYPE_INPUT_ATTACHMENT, PS,  0, 200, 1},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       PS,  0, 201, 1},
                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  PS,  0,   0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  PS,  0,   1, 8},
                        {"g_RWTex2D",      SHADER_RESOURCE_TYPE_TEXTURE_UAV,      PS,  0,   0, 2},
                        {"g_Sampler",      SHADER_RESOURCE_TYPE_SAMPLER,          PS,  0,   0, 1},

                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS,  0,   0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS,  0,   1, 8},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS,  0,   0, 1}
                        // clang-format on

                    };
                CompareBindings(RefBindings, _countof(RefBindings));
                break;
            }
            case RENDER_DEVICE_TYPE_D3D12:
            {
                const PipelineResourceBinding RefBindings[] =
                    {
                        // clang-format off
                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS_PS, 0, 0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS_PS, 0, 1, 8},
                        {"g_SubpassInput", SHADER_RESOURCE_TYPE_INPUT_ATTACHMENT, PS,    0, 0, 1},
                        {"g_TLAS",         SHADER_RESOURCE_TYPE_ACCEL_STRUCT,     PS,    0, 1, 1},
                        {"g_DiffuseTexs",  SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,    1, 0, RuntimeArray},
                        {"g_NormalTexs",   SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,    2, 0, RuntimeArray},
                        {"g_RWTex2D",      SHADER_RESOURCE_TYPE_TEXTURE_UAV,      PS,    3, 0, 2},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS_PS, 3, 0, 1}
                        // clang-format on
                    };
                CompareBindings(RefBindings, _countof(RefBindings));
                break;
            }
            case RENDER_DEVICE_TYPE_GL:
            case RENDER_DEVICE_TYPE_GLES:
            {
                const PipelineResourceBinding RefBindings[] =
                    {
                        // clang-format off
                        {"g_DiffuseTexs",  SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,  0,   0, RuntimeArray},
                        {"g_NormalTexs",   SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,  0, 100, RuntimeArray},
                        {"g_SubpassInput", SHADER_RESOURCE_TYPE_INPUT_ATTACHMENT, PS,  0, 200, 1},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       PS,  0, 201, 1},
                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  PS,  0,   0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  PS,  0,   1, 8},
                        {"g_RWTex2D",      SHADER_RESOURCE_TYPE_TEXTURE_UAV,      PS,  0,   0, 2},

                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS,  0,   0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS,  0,   1, 8},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS,  0, 201, 1},
                        // clang-format on
                    };
                CompareBindings(RefBindings, _countof(RefBindings));
                break;
            }
            case RENDER_DEVICE_TYPE_VULKAN:
            {
                const PipelineResourceBinding RefBindings[] =
                    {
                        // clang-format off
                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS_PS, 0, 0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS_PS, 0, 1, 8},
                        {"g_DiffuseTexs",  SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,    0, 2, RuntimeArray},
                        {"g_NormalTexs",   SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,    0, 3, RuntimeArray},
                        {"g_SubpassInput", SHADER_RESOURCE_TYPE_INPUT_ATTACHMENT, PS,    0, 4, 1},
                        {"g_TLAS",         SHADER_RESOURCE_TYPE_ACCEL_STRUCT,     PS,    0, 5, 1},
                        {"g_RWTex2D",      SHADER_RESOURCE_TYPE_TEXTURE_UAV,      PS,    1, 0, 2},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS_PS, 1, 1, 1}
                        // clang-format on
                    };
                CompareBindings(RefBindings, _countof(RefBindings));
                break;
            }
            case RENDER_DEVICE_TYPE_METAL:
            {
                const PipelineResourceBinding RefBindings[] =
                    {
                        // clang-format off
                        {"g_DiffuseTexs",  SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,  0,   0, RuntimeArray},
                        {"g_NormalTexs",   SHADER_RESOURCE_TYPE_TEXTURE_SRV,      PS,  0, 100, RuntimeArray},
                        {"g_SubpassInput", SHADER_RESOURCE_TYPE_INPUT_ATTACHMENT, PS,  0, 200, 1},
                        {"g_RWTex2D",      SHADER_RESOURCE_TYPE_TEXTURE_UAV,      PS,  0, 201, 2},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       PS,  0, 203, 1},
                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  PS,  0,   0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  PS,  0,   1, 8},

                        {"ConstBuff_1",    SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS,  0,   0, 1},
                        {"PerObjectConst", SHADER_RESOURCE_TYPE_CONSTANT_BUFFER,  VS,  0,   1, 8},
                        {"g_TexelBuff",    SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS,  0,   0, 1},
                        {"VBPosition",     SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS,  0,  29, 1},
                        {"VBTexcoord",     SHADER_RESOURCE_TYPE_BUFFER_SRV,       VS,  0,  30, 1}
                        // clang-format on
                    };
                CompareBindings(RefBindings, _countof(RefBindings));
                break;
            }
            default:
                GTEST_FAIL() << "Unsupported device type";
        }
    }
}

using TestSamplersParamType = std::tuple<bool, SHADER_SOURCE_LANGUAGE, bool>;
class TestSamplers : public testing::TestWithParam<TestSamplersParamType>
{};

TEST_P(TestSamplers, GraphicsPipeline)
{
    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    GPUTestingEnvironment* const pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice* const         pDevice          = pEnv->GetDevice();
    ISwapChain* const            pSwapChain       = pEnv->GetSwapChain();
    const RenderDeviceInfo&      deviceCaps       = pDevice->GetDeviceInfo();
    IArchiverFactory* const      pArchiverFactory = pEnv->GetArchiverFactory();

    const auto& Param = GetParam();

    const bool                   UseImtblSamplers = std::get<0>(Param);
    const SHADER_SOURCE_LANGUAGE ShaderLang       = std::get<1>(Param);
    const bool                   UseSignature     = std::get<2>(Param);

    if (ShaderLang != SHADER_SOURCE_LANGUAGE_HLSL && (deviceCaps.IsD3DDevice() || deviceCaps.IsWebGPUDevice()))
        GTEST_SKIP() << "GLSL-style combined samplers are not supported in Direct3D and WebGPU backends";

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    float ClearColor[] = {0.125, 0.75, 0.5, 0.5};
    RenderDrawCommandReference(pSwapChain, ClearColor);

    // Texture indices for vertex/shader bindings
    static constexpr size_t Tex2D_StaticIdx[] = {2, 10};
    static constexpr size_t Tex2D_MutIdx[]    = {0, 11};
    static constexpr size_t Tex2D_DynIdx[]    = {1, 9};

    static constexpr size_t Tex2DArr_StaticIdx[] = {7, 0};
    static constexpr size_t Tex2DArr_MutIdx[]    = {3, 5};
    static constexpr size_t Tex2DArr_DynIdx[]    = {9, 2};

    const Uint32 VSResArrId = 0;
    const Uint32 PSResArrId = deviceCaps.Features.SeparablePrograms ? 1 : 0;
    VERIFY_EXPR(deviceCaps.IsGLDevice() || PSResArrId != VSResArrId);


    // Prepare reference textures filled with different colors
    // Texture array sizes in the shader
    static constexpr Uint32 StaticTexArraySize  = 2;
    static constexpr Uint32 MutableTexArraySize = 4;
    static constexpr Uint32 DynamicTexArraySize = 3;

    ReferenceTextures RefTextures{
        3 + StaticTexArraySize + MutableTexArraySize + DynamicTexArraySize,
        128, 128,
        USAGE_DEFAULT,
        BIND_SHADER_RESOURCE,
        TEXTURE_VIEW_SHADER_RESOURCE //
    };

    static constexpr size_t Buff_StaticIdx[] = {2, 1};
    static constexpr size_t Buff_MutIdx[]    = {3, 0};
    static constexpr size_t Buff_DynIdx[]    = {5, 4};

    ReferenceBuffers RefBuffers{
        6,
        USAGE_DEFAULT,
        BIND_UNIFORM_BUFFER //
    };


    if (!UseImtblSamplers)
    {
        RefCntAutoPtr<ISampler> pSampler;
        pDevice->CreateSampler(SamplerDesc{}, &pSampler);
        for (Uint32 i = 0; i < RefTextures.GetTextureCount(); ++i)
            RefTextures.GetView(i)->SetSampler(pSampler);
    }

    constexpr char PSOName[] = "Archiver sampler test";
    constexpr char PRSName[] = "SamplerTest - PRS";

    SerializationDeviceCreateInfo SerDeviceCI;
    SerDeviceCI.DeviceInfo.Features.SeparablePrograms = pDevice->GetDeviceInfo().Features.SeparablePrograms;
    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    {
        RefCntAutoPtr<IArchiver> pArchiver;
        pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
        ASSERT_NE(pArchiver, nullptr);

        // clang-format off
        constexpr ImmutableSamplerDesc ImtblSamplers[] =
        {
            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "g_Tex2D_Static",    SamplerDesc{}},
            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "g_Tex2D_Mut",       SamplerDesc{}},
            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "g_Tex2D_Dyn",       SamplerDesc{}},
            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "g_Tex2DArr_Static", SamplerDesc{}},
            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "g_Tex2DArr_Mut",    SamplerDesc{}},
            {SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL, "g_Tex2DArr_Dyn",    SamplerDesc{}}
        };
        // clang-format on

        ShaderMacroHelper Macros;

        auto PrepareMacros = [&](Uint32 s) {
            Macros.Clear();

            if (ShaderLang == SHADER_SOURCE_LANGUAGE_GLSL)
                Macros.AddShaderMacro("float4", "vec4");

            Macros.AddShaderMacro("STATIC_TEX_ARRAY_SIZE", static_cast<int>(StaticTexArraySize));
            Macros.AddShaderMacro("MUTABLE_TEX_ARRAY_SIZE", static_cast<int>(MutableTexArraySize));
            Macros.AddShaderMacro("DYNAMIC_TEX_ARRAY_SIZE", static_cast<int>(DynamicTexArraySize));

            // Add macros that define reference colors

            RefTextures.ClearUsedValues();
            Macros.AddShaderMacro("Tex2D_Static_Ref", RefTextures.GetColor(Tex2D_StaticIdx[s]));
            Macros.AddShaderMacro("Tex2D_Mut_Ref", RefTextures.GetColor(Tex2D_MutIdx[s]));
            Macros.AddShaderMacro("Tex2D_Dyn_Ref", RefTextures.GetColor(Tex2D_DynIdx[s]));

            RefBuffers.ClearUsedValues();
            Macros.AddShaderMacro("Buff_Static_Ref", RefBuffers.GetValue(Buff_StaticIdx[s]));
            Macros.AddShaderMacro("Buff_Mut_Ref", RefBuffers.GetValue(Buff_MutIdx[s]));
            Macros.AddShaderMacro("Buff_Dyn_Ref", RefBuffers.GetValue(Buff_DynIdx[s]));

            for (Uint32 i = 0; i < StaticTexArraySize; ++i)
                Macros.AddShaderMacro((std::string{"Tex2DArr_Static_Ref"} + std::to_string(i)).c_str(), RefTextures.GetColor(Tex2DArr_StaticIdx[s] + i));

            for (Uint32 i = 0; i < MutableTexArraySize; ++i)
                Macros.AddShaderMacro((std::string{"Tex2DArr_Mut_Ref"} + std::to_string(i)).c_str(), RefTextures.GetColor(Tex2DArr_MutIdx[s] + i));

            for (Uint32 i = 0; i < DynamicTexArraySize; ++i)
                Macros.AddShaderMacro((std::string{"Tex2DArr_Dyn_Ref"} + std::to_string(i)).c_str(), RefTextures.GetColor(Tex2DArr_DynIdx[s] + i));

            return static_cast<ShaderMacroArray>(Macros);
        };

        RefCntAutoPtr<IShaderSourceInputStreamFactory> pShaderSourceFactory;
        pDevice->GetEngineFactory()->CreateDefaultShaderSourceStreamFactory("shaders/Archiver", &pShaderSourceFactory);

        ShaderCreateInfo ShaderCI;
        ShaderCI.pShaderSourceStreamFactory     = pShaderSourceFactory;
        ShaderCI.ShaderCompiler                 = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);
        ShaderCI.WebGPUEmulatedArrayIndexSuffix = "_";

        ShaderCI.SourceLanguage = ShaderLang;
        switch (ShaderLang)
        {
            case SHADER_SOURCE_LANGUAGE_HLSL:
                ShaderCI.FilePath = "Samplers.hlsl";
                // Immutable sampler arrays are not allowed in 5.1, and DXC only supports 6.0+
                ShaderCI.ShaderCompiler = SHADER_COMPILER_DEFAULT;
                // Note that due to bug in D3D12 WARP, we have to use SM5.0 with old compiler
                ShaderCI.HLSLVersion = ShaderVersion{5, 0};
                break;
            case SHADER_SOURCE_LANGUAGE_GLSL:
                ShaderCI.FilePath = "Samplers.glsl";
                break;
            default:
                UNEXPECTED("Unexpected shader language");
        }

        ARCHIVE_DEVICE_DATA_FLAGS PackFlags = GetDeviceBits();
        if (ShaderLang != SHADER_SOURCE_LANGUAGE_HLSL)
            PackFlags &= ~(ARCHIVE_DEVICE_DATA_FLAG_D3D11 | ARCHIVE_DEVICE_DATA_FLAG_D3D12 | ARCHIVE_DEVICE_DATA_FLAG_WEBGPU);

        RefCntAutoPtr<IShader> pSerializedVS;
        {
            PrepareMacros(VSResArrId);
            ShaderCI.Macros     = Macros;
            ShaderCI.Desc       = {"Archiver.Samplers - VS", SHADER_TYPE_VERTEX, true};
            ShaderCI.EntryPoint = ShaderLang == SHADER_SOURCE_LANGUAGE_GLSL ? "main" : "VSMain";

            pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{PackFlags}, &pSerializedVS);
            ASSERT_NE(pSerializedVS, nullptr);
        }

        RefCntAutoPtr<IShader> pSerializedPS;
        {
            PrepareMacros(PSResArrId);
            ShaderCI.Macros     = Macros;
            ShaderCI.Desc       = {"Archiver.Samplers - PS", SHADER_TYPE_PIXEL, true};
            ShaderCI.EntryPoint = ShaderLang == SHADER_SOURCE_LANGUAGE_GLSL ? "main" : "PSMain";

            pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{PackFlags}, &pSerializedPS);
            ASSERT_NE(pSerializedPS, nullptr);
        }

        std::vector<ShaderResourceVariableDesc> Vars;
        std::vector<PipelineResourceDesc>       Resources;
        std::vector<PipelineResourceDesc>       Samplers;
        std::unordered_set<std::string>         StringPool;

        auto AddResourceOrVar = [&](const char* Name, Uint32 ArraySize, SHADER_RESOURCE_TYPE ResType, SHADER_RESOURCE_VARIABLE_TYPE VarType) //
        {
            auto Add = [&](SHADER_TYPE Stage) {
                if (UseSignature)
                {
                    PIPELINE_RESOURCE_FLAGS Flags = PIPELINE_RESOURCE_FLAG_NONE;
                    if (ShaderLang == SHADER_SOURCE_LANGUAGE_GLSL && ResType == SHADER_RESOURCE_TYPE_TEXTURE_SRV)
                        Flags = PIPELINE_RESOURCE_FLAG_COMBINED_SAMPLER;
                    Resources.emplace_back(Stage, Name, ArraySize, ResType, VarType, Flags);

                    if (ShaderLang == SHADER_SOURCE_LANGUAGE_HLSL && ResType == SHADER_RESOURCE_TYPE_TEXTURE_SRV)
                    {
                        const auto it = StringPool.emplace(std::string{Name} + PipelineResourceSignatureDesc{}.CombinedSamplerSuffix).first;
                        Samplers.emplace_back(Stage, it->c_str(), ArraySize, SHADER_RESOURCE_TYPE_SAMPLER, VarType);
                    }
                }
                else
                {
                    Vars.emplace_back(Stage, Name, VarType);
                }
            };

            if (deviceCaps.Features.SeparablePrograms)
            {
                // Use separate variables for each stage
                Add(SHADER_TYPE_VERTEX);
                Add(SHADER_TYPE_PIXEL);
            }
            else
            {
                // Use one shared variable
                Add(SHADER_TYPE_VERTEX | SHADER_TYPE_PIXEL);
            }
        };

        // clang-format off
        AddResourceOrVar("UniformBuff_Stat",  1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, SHADER_RESOURCE_VARIABLE_TYPE_STATIC);
        AddResourceOrVar("UniformBuff_Mut",   1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE);
        AddResourceOrVar("UniformBuff_Dyn",   1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC);

        AddResourceOrVar("g_Tex2D_Static",    1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_STATIC);
        if (UseSignature)
            AddResourceOrVar("g_Tex2D_Mut",   1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE); // Default type
        AddResourceOrVar("g_Tex2D_Dyn",       1, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC);

        AddResourceOrVar("g_Tex2DArr_Static", 2, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_STATIC);
        AddResourceOrVar("g_Tex2DArr_Mut",    4, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE);
        AddResourceOrVar("g_Tex2DArr_Dyn",    3, SHADER_RESOURCE_TYPE_TEXTURE_SRV, SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC);
        // clang-format on

        GraphicsPipelineStateCreateInfo PSOCreateInfo;

        PipelineStateDesc&    PSODesc          = PSOCreateInfo.PSODesc;
        GraphicsPipelineDesc& GraphicsPipeline = PSOCreateInfo.GraphicsPipeline;

        PSODesc.Name = PSOName;

        RefCntAutoPtr<IPipelineResourceSignature> pSerializedPRSature;

        IPipelineResourceSignature* ppResourceSignatures[1] = {};
        if (UseSignature)
        {
            // Add samplers in the reverse order to make them use registers that are not
            // the same as texture registers.
            Resources.insert(Resources.end(), Samplers.rbegin(), Samplers.rend());

            PipelineResourceSignatureDesc PRSDesc;
            PRSDesc.Name                       = PRSName;
            PRSDesc.BindingIndex               = 0;
            PRSDesc.Resources                  = Resources.data();
            PRSDesc.NumResources               = StaticCast<Uint32>(Resources.size());
            PRSDesc.ImmutableSamplers          = UseImtblSamplers ? ImtblSamplers : nullptr;
            PRSDesc.NumImmutableSamplers       = UseImtblSamplers ? _countof(ImtblSamplers) : 0;
            PRSDesc.UseCombinedTextureSamplers = true;

            pSerializationDevice->CreatePipelineResourceSignature(PRSDesc, ResourceSignatureArchiveInfo{GetDeviceBits()}, &pSerializedPRSature);
            ASSERT_TRUE(pSerializedPRSature);

            ppResourceSignatures[0]               = pSerializedPRSature;
            PSOCreateInfo.ppResourceSignatures    = ppResourceSignatures;
            PSOCreateInfo.ResourceSignaturesCount = 1;
        }
        else
        {
            PipelineResourceLayoutDesc& ResourceLayout{PSODesc.ResourceLayout};
            ResourceLayout.DefaultVariableType  = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
            ResourceLayout.Variables            = Vars.data();
            ResourceLayout.NumVariables         = static_cast<Uint32>(Vars.size());
            ResourceLayout.ImmutableSamplers    = UseImtblSamplers ? ImtblSamplers : nullptr;
            ResourceLayout.NumImmutableSamplers = UseImtblSamplers ? _countof(ImtblSamplers) : 0;
        }

        PSOCreateInfo.pVS = pSerializedVS;
        PSOCreateInfo.pPS = pSerializedPS;

        GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        GraphicsPipeline.NumRenderTargets  = 1;
        GraphicsPipeline.RTVFormats[0]     = TEX_FORMAT_RGBA8_UNORM;
        GraphicsPipeline.DSVFormat         = TEX_FORMAT_UNKNOWN;

        GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

        PipelineStateArchiveInfo ArchiveInfo;
        ArchiveInfo.DeviceFlags = PackFlags;
        RefCntAutoPtr<IPipelineState> pSerializedPSO;
        pSerializationDevice->CreateGraphicsPipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
        ASSERT_NE(pSerializedPSO, nullptr);
        ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
        EXPECT_EQ(pArchiver->GetPipelineState(PSOCreateInfo.PSODesc.PipelineType, PSOCreateInfo.PSODesc.Name), pSerializedPSO);

        RefCntAutoPtr<IDataBlob> pArchive;
        pArchiver->SerializeToBlob(ContentVersion, &pArchive);
        ASSERT_NE(pArchive, nullptr);

        EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pArchive));
        pDearchiver->LoadArchive(pArchive, ContentVersion);
    }

    RefCntAutoPtr<IPipelineState> pPSO;
    {
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.Name         = PSOName;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.PipelineType = PIPELINE_TYPE_GRAPHICS;

        pDearchiver->UnpackPipelineState(UnpackInfo, &pPSO);
        ASSERT_NE(pPSO, nullptr);
    }

    RefCntAutoPtr<IPipelineResourceSignature> pSignature;
    if (UseSignature)
    {
        ResourceSignatureUnpackInfo UnpackInfo;
        UnpackInfo.Name    = PRSName;
        UnpackInfo.pDevice = pDevice;

        pDearchiver->UnpackResourceSignature(UnpackInfo, &pSignature);
        ASSERT_NE(pSignature, nullptr);
    }

    RefCntAutoPtr<IShaderResourceBinding> pSRB;
    if (pSignature)
        pSignature->CreateShaderResourceBinding(&pSRB, false);
    else
        pPSO->CreateShaderResourceBinding(&pSRB, false);
    ASSERT_NE(pSRB, nullptr);

    auto BindResources = [&](SHADER_TYPE ShaderType) {
        const Uint32 id = ShaderType == SHADER_TYPE_VERTEX ? VSResArrId : PSResArrId;

        if (pSignature)
        {
            pSignature->GetStaticVariableByName(ShaderType, "UniformBuff_Stat")->Set(RefBuffers.GetBuffer(Buff_StaticIdx[id]));
            pSignature->GetStaticVariableByName(ShaderType, "g_Tex2DArr_Static")->SetArray(RefTextures.GetViewObjects(Tex2DArr_StaticIdx[id]), 0, StaticTexArraySize);
            pSignature->GetStaticVariableByName(ShaderType, "g_Tex2D_Static")->Set(RefTextures.GetViewObjects(Tex2D_StaticIdx[id])[0]);
        }
        else
        {
            pPSO->GetStaticVariableByName(ShaderType, "UniformBuff_Stat")->Set(RefBuffers.GetBuffer(Buff_StaticIdx[id]));
            pPSO->GetStaticVariableByName(ShaderType, "g_Tex2DArr_Static")->SetArray(RefTextures.GetViewObjects(Tex2DArr_StaticIdx[id]), 0, StaticTexArraySize);
            pPSO->GetStaticVariableByName(ShaderType, "g_Tex2D_Static")->Set(RefTextures.GetViewObjects(Tex2D_StaticIdx[id])[0]);
        }

        pSRB->GetVariableByName(ShaderType, "UniformBuff_Mut")->Set(RefBuffers.GetBuffer(Buff_MutIdx[id]));
        pSRB->GetVariableByName(ShaderType, "g_Tex2DArr_Mut")->SetArray(RefTextures.GetViewObjects(Tex2DArr_MutIdx[id]), 0, MutableTexArraySize);
        pSRB->GetVariableByName(ShaderType, "g_Tex2D_Mut")->Set(RefTextures.GetViewObjects(Tex2D_MutIdx[id])[0]);

        pSRB->GetVariableByName(ShaderType, "UniformBuff_Dyn")->Set(RefBuffers.GetBuffer(Buff_DynIdx[id]));
        pSRB->GetVariableByName(ShaderType, "g_Tex2DArr_Dyn")->SetArray(RefTextures.GetViewObjects(Tex2DArr_DynIdx[id]), 0, DynamicTexArraySize);
        pSRB->GetVariableByName(ShaderType, "g_Tex2D_Dyn")->Set(RefTextures.GetViewObjects(Tex2D_DynIdx[id])[0]);
    };
    BindResources(SHADER_TYPE_VERTEX);
    BindResources(SHADER_TYPE_PIXEL);

    if (pSignature)
        pSignature->InitializeStaticSRBResources(pSRB);
    else
        pPSO->InitializeStaticSRBResources(pSRB);

    IDeviceContext* pContext = pEnv->GetDeviceContext();

    ITextureView* ppRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
    pContext->SetRenderTargets(1, ppRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->ClearRenderTarget(ppRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    pContext->SetPipelineState(pPSO);
    pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    DrawAttribs DrawAttrs{6, DRAW_FLAG_VERIFY_ALL};
    pContext->Draw(DrawAttrs);

    pSwapChain->Present();
}

INSTANTIATE_TEST_SUITE_P(ArchiveTest,
                         TestSamplers,
                         testing::Combine(
                             testing::Values<bool>(true, false),
                             testing::Values<SHADER_SOURCE_LANGUAGE>(SHADER_SOURCE_LANGUAGE_HLSL, SHADER_SOURCE_LANGUAGE_GLSL),
                             testing::Values<bool>(true, false)),
                         [](const testing::TestParamInfo<TestSamplersParamType>& info) //
                         {
                             const bool                   UseImtblSamplers = std::get<0>(info.param);
                             const SHADER_SOURCE_LANGUAGE ShaderLang       = std::get<1>(info.param);
                             const bool                   UseSignature     = std::get<2>(info.param);

                             std::stringstream name_ss;
                             if (ShaderLang == SHADER_SOURCE_LANGUAGE_HLSL)
                                 name_ss << "HLSL";
                             else if (ShaderLang == SHADER_SOURCE_LANGUAGE_GLSL)
                                 name_ss << "GLSL";
                             if (UseImtblSamplers)
                                 name_ss << "__ImtblSamplers";
                             if (UseSignature)
                                 name_ss << "__Signature";

                             return name_ss.str();
                         });



TEST(ArchiveTest, MergeArchives)
{
    GPUTestingEnvironment* pEnv             = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice          = pEnv->GetDevice();
    IArchiverFactory*      pArchiverFactory = pEnv->GetArchiverFactory();
    ISwapChain*            pSwapChain       = pEnv->GetSwapChain();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    RefCntAutoPtr<IDearchiver> pDearchiver;
    DearchiverCreateInfo       DearchiverCI{};
    pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
    if (!pDearchiver || !pArchiverFactory)
        GTEST_SKIP() << "Archiver library is not loaded";

    SerializationDeviceCreateInfo SerDeviceCI;
    SerDeviceCI.DeviceInfo.Features.SeparablePrograms = pDevice->GetDeviceInfo().Features.SeparablePrograms;
    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    RefCntAutoPtr<IArchiver> pArchiver;
    pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
    ASSERT_NE(pArchiver, nullptr);

    constexpr char PRS1Name[] = "ArchiveTest.MergeArchives - PRS 1";
    constexpr char PRS2Name[] = "ArchiveTest.MergeArchives - PRS 2";
    constexpr char RPName[]   = "ArchiveTest.MergeArchives - RP";
    constexpr char PSOName[]  = "ArchiveTest.MergeArchives - Graphics PSO";

    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_1;
    RefCntAutoPtr<IPipelineResourceSignature> pRefPRS_2;
    RefCntAutoPtr<IDataBlob>                  pPRSArchive1;
    RefCntAutoPtr<IDataBlob>                  pPRSArchive2;
    ArchivePRS(pPRSArchive1, PRS1Name, nullptr, pRefPRS_1, pRefPRS_2, GetDeviceBits());
    ArchivePRS(pPRSArchive2, nullptr, PRS2Name, pRefPRS_1, pRefPRS_2, GetDeviceBits());

    RefCntAutoPtr<IDataBlob> pShaderArchive1;
    ShaderCreateInfo         CsCI;
    {
        RefCntAutoPtr<IShader> pSerCS;
        CreateComputeShader(pDevice, pSerializationDevice, CsCI, nullptr, &pSerCS);
        ASSERT_NE(pSerCS, nullptr);

        EXPECT_TRUE(pArchiver->AddShader(pSerCS));

        pArchiver->SerializeToBlob(ContentVersion, &pShaderArchive1);
        ASSERT_NE(pShaderArchive1, nullptr);
        EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pShaderArchive1));

        pArchiver->Reset();
    }

    RefCntAutoPtr<IDataBlob> pShaderArchive2;
    ShaderCreateInfo         VsCI;
    ShaderCreateInfo         PsCI;
    RefCntAutoPtr<IShader>   pSerVS;
    RefCntAutoPtr<IShader>   pSerPS;
    {
        CreateGraphicsShaders(pDevice, pSerializationDevice, VsCI, nullptr, &pSerVS, PsCI, nullptr, &pSerPS);
        ASSERT_NE(pSerVS, nullptr);
        ASSERT_NE(pSerPS, nullptr);

        EXPECT_TRUE(pArchiver->AddShader(pSerVS));
        EXPECT_TRUE(pArchiver->AddShader(pSerPS));

        // Merge uncompressed compute shader data with compressed standalone and patched graphics shaders.
        ASSERT_TRUE(pArchiver->SerializeToBlob(ContentVersion, &pShaderArchive2, ARCHIVE_COMPRESSION_MODE_HIGH));
        ASSERT_NE(pShaderArchive2, nullptr);
        EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pShaderArchive2));

        pArchiver->Reset();
    }

    RefCntAutoPtr<IDataBlob>        pGraphicsArchive;
    RefCntAutoPtr<IRenderPass>      pRenderPass;
    GraphicsPipelineStateCreateInfo PSOCreateInfo;
    {
        RefCntAutoPtr<IRenderPass> pSerializedRenderPass;
        CreateTestRenderPass1(pDevice, pSerializationDevice, pSwapChain, RPName, &pRenderPass, &pSerializedRenderPass);

        PSOCreateInfo.PSODesc.Name = PSOName;

        GraphicsPipelineDesc& GraphicsPipeline{PSOCreateInfo.GraphicsPipeline};
        GraphicsPipeline.pRenderPass       = pSerializedRenderPass;
        GraphicsPipeline.PrimitiveTopology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        constexpr LayoutElement Elems[] =
            {
                LayoutElement{0, 0, 4, VT_FLOAT32},
                LayoutElement{1, 0, 3, VT_FLOAT32},
                LayoutElement{2, 0, 2, VT_FLOAT32} //
            };
        GraphicsPipeline.InputLayout.LayoutElements = Elems;
        GraphicsPipeline.InputLayout.NumElements    = _countof(Elems);

        GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

        PipelineStateArchiveInfo ArchiveInfo;
        ArchiveInfo.DeviceFlags = GetDeviceBits();

        PSOCreateInfo.pVS = pSerVS;
        PSOCreateInfo.pPS = pSerPS;
        RefCntAutoPtr<IPipelineState> pSerializedPSO;
        pSerializationDevice->CreateGraphicsPipelineState(PSOCreateInfo, ArchiveInfo, &pSerializedPSO);
        ASSERT_NE(pSerializedPSO, nullptr);

        EXPECT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));

        ASSERT_TRUE(pArchiver->SerializeToBlob(ContentVersion, &pGraphicsArchive, ARCHIVE_COMPRESSION_MODE_FAST));
        ASSERT_NE(pGraphicsArchive, nullptr);
        EXPECT_TRUE(pArchiverFactory->PrintArchiveContent(pGraphicsArchive));
    }


    RefCntAutoPtr<IDataBlob> pArchive;
    {
        const IDataBlob* ppArchives[] = {pPRSArchive1, pPRSArchive2, pShaderArchive1, pShaderArchive2, pGraphicsArchive};
        pArchiverFactory->MergeArchives(ppArchives, _countof(ppArchives), &pArchive);
        ASSERT_NE(pArchive, nullptr);
    }

    {
        ArchiveStats Stats;
        ASSERT_TRUE(pArchiverFactory->GetArchiveStats(pArchive, Stats));
        EXPECT_EQ(Stats.NumStandaloneShaders, 3u);
        EXPECT_EQ(Stats.NumGraphicsPipelines, 1u);
        EXPECT_EQ(Stats.NumRenderPasses, 1u);
        EXPECT_GT(Stats.UncompressedShaders.NumShaders, 0u);
        EXPECT_GT(Stats.CompressedShaders.NumShaders, 0u);

        // Merging the original inputs again must not append unreachable shader records.
        const IDataBlob*         ppArchives[] = {pArchive, pPRSArchive1, pPRSArchive2, pShaderArchive1, pShaderArchive2, pGraphicsArchive};
        RefCntAutoPtr<IDataBlob> pArchive2;
        ASSERT_TRUE(pArchiverFactory->MergeArchives(ppArchives, _countof(ppArchives), &pArchive2));
        ASSERT_NE(pArchive2, nullptr);
        ArchiveStats MergedStats;
        ASSERT_TRUE(pArchiverFactory->GetArchiveStats(pArchive2, MergedStats));
        EXPECT_EQ(MergedStats.UncompressedShaders.NumShaders, Stats.UncompressedShaders.NumShaders);
        EXPECT_EQ(MergedStats.UncompressedShaders.DataSize, Stats.UncompressedShaders.DataSize);
        EXPECT_EQ(MergedStats.CompressedShaders.NumShaders, Stats.CompressedShaders.NumShaders);
        EXPECT_EQ(MergedStats.CompressedShaders.DataSize, Stats.CompressedShaders.DataSize);
        EXPECT_EQ(MergedStats.OriginalShaderDataSize, Stats.OriginalShaderDataSize);
    }

    pPRSArchive1.Release();
    pPRSArchive2.Release();
    pShaderArchive1.Release();
    pShaderArchive2.Release();
    pGraphicsArchive.Release();

    ASSERT_TRUE(pDearchiver->LoadArchive(pArchive, ContentVersion));

    UnpackPRS(pArchive, PRS1Name, PRS2Name, pRefPRS_1, pRefPRS_2);

    auto UnpackShader = [](IRenderDevice* pDevice, IDearchiver* pDearchiver, const ShaderCreateInfo& CI) {
        RefCntAutoPtr<IShader> pUnpackedShader;

        ShaderUnpackInfo UnpackInfo;
        UnpackInfo.Name    = CI.Desc.Name;
        UnpackInfo.pDevice = pDevice;

        pDearchiver->UnpackShader(UnpackInfo, &pUnpackedShader);
        ASSERT_NE(pUnpackedShader, nullptr);
        EXPECT_EQ(pUnpackedShader->GetStatus(), SHADER_STATUS_READY);
        EXPECT_EQ(pUnpackedShader->GetDesc(), CI.Desc);
        EXPECT_STREQ(pUnpackedShader->GetDesc().Name, CI.Desc.Name);
    };

    UnpackShader(pDevice, pDearchiver, VsCI);
    UnpackShader(pDevice, pDearchiver, PsCI);
    UnpackShader(pDevice, pDearchiver, CsCI);

    {
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.Name         = PSOName;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.PipelineType = PIPELINE_TYPE_GRAPHICS;

        RefCntAutoPtr<IPipelineState> pUnpackedPSO;
        pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSO);
        ASSERT_NE(pUnpackedPSO, nullptr);
        EXPECT_EQ(pUnpackedPSO->GetStatus(), PIPELINE_STATE_STATUS_READY);
        EXPECT_EQ(pUnpackedPSO->GetDesc(), PSOCreateInfo.PSODesc);
    }
}


TEST(ArchiveTest, WGSLEntryPointRemapping)
{
    GPUTestingEnvironment* pEnv    = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice = pEnv->GetDevice();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice())
        GTEST_SKIP() << "WGSL entry point remapping requires WebGPU";

    IArchiverFactory* pArchiverFactory = pEnv->GetArchiverFactory();
    if (pArchiverFactory == nullptr)
        GTEST_SKIP() << "Archiver library is not loaded";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    SerializationDeviceCreateInfo       SerDeviceCI;
    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    // An archive must store Tint's generated entry point along with the patched
    // WGSL, including when reflection is stripped and unpacking skips remapping.
    const SHADER_TYPE ShaderTypes[] = {SHADER_TYPE_VERTEX, SHADER_TYPE_PIXEL, SHADER_TYPE_COMPUTE};
    const char*       ShaderNames[] = {"WGSLEntryPointRemapping - VS", "WGSLEntryPointRemapping - PS", "WGSLEntryPointRemapping - CS"};
    const char*       Sources[]     = {
        "@vertex fn f32() -> @builtin(position) vec4f { return vec4f(0.0, 0.0, 0.0, 1.0); }",
        "@fragment fn f32() -> @location(0) vec4f { return vec4f(1.0); }",
        "@compute @workgroup_size(1) fn f32() {}",
    };
    RefCntAutoPtr<IShader> Shaders[3];
    for (Uint32 i = 0; i < _countof(Shaders); ++i)
    {
        ShaderCreateInfo ShaderCI;
        ShaderCI.Desc           = {ShaderNames[i], ShaderTypes[i]};
        ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_WGSL;
        ShaderCI.Source         = Sources[i];
        ShaderCI.EntryPoint     = "f32";
        pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{ARCHIVE_DEVICE_DATA_FLAG_WEBGPU}, &Shaders[i]);
        ASSERT_NE(Shaders[i], nullptr);
    }

    for (PSO_ARCHIVE_FLAGS Flags : {PSO_ARCHIVE_FLAG_NONE, PSO_ARCHIVE_FLAG_STRIP_REFLECTION})
    {
        SCOPED_TRACE(static_cast<Uint32>(Flags));
        RefCntAutoPtr<IArchiver> pArchiver;
        pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
        ASSERT_NE(pArchiver, nullptr);

        PipelineStateArchiveInfo ArchiveInfo;
        ArchiveInfo.DeviceFlags = ARCHIVE_DEVICE_DATA_FLAG_WEBGPU;
        ArchiveInfo.PSOFlags    = Flags;

        GraphicsPipelineStateCreateInfo GraphicsCI;
        GraphicsCI.PSODesc.Name                                  = "WGSLEntryPointRemapping - Graphics";
        GraphicsCI.GraphicsPipeline.NumRenderTargets             = 1;
        GraphicsCI.GraphicsPipeline.RTVFormats[0]                = pEnv->GetSwapChain()->GetDesc().ColorBufferFormat;
        GraphicsCI.GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        GraphicsCI.GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;
        GraphicsCI.pVS                                           = Shaders[0];
        GraphicsCI.pPS                                           = Shaders[1];

        RefCntAutoPtr<IPipelineState> pGraphicsPSO;
        pSerializationDevice->CreateGraphicsPipelineState(GraphicsCI, ArchiveInfo, &pGraphicsPSO);
        ASSERT_NE(pGraphicsPSO, nullptr);
        ASSERT_TRUE(pArchiver->AddPipelineState(pGraphicsPSO));

        ComputePipelineStateCreateInfo ComputeCI;
        ComputeCI.PSODesc.Name         = "WGSLEntryPointRemapping - Compute";
        ComputeCI.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;
        ComputeCI.pCS                  = Shaders[2];

        RefCntAutoPtr<IPipelineState> pComputePSO;
        pSerializationDevice->CreateComputePipelineState(ComputeCI, ArchiveInfo, &pComputePSO);
        ASSERT_NE(pComputePSO, nullptr);
        ASSERT_TRUE(pArchiver->AddPipelineState(pComputePSO));

        RefCntAutoPtr<IDataBlob> pArchive;
        pArchiver->SerializeToBlob(ContentVersion, &pArchive);
        ASSERT_NE(pArchive, nullptr);

        RefCntAutoPtr<IDearchiver> pDearchiver;
        DearchiverCreateInfo       DearchiverCI;
        pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
        ASSERT_NE(pDearchiver, nullptr);
        ASSERT_TRUE(pDearchiver->LoadArchive(pArchive, ContentVersion));

        for (const PipelineStateDesc* pDesc : {&GraphicsCI.PSODesc, &ComputeCI.PSODesc})
        {
            SCOPED_TRACE(pDesc->Name);
            PipelineStateUnpackInfo UnpackInfo;
            UnpackInfo.Name         = pDesc->Name;
            UnpackInfo.pDevice      = pDevice;
            UnpackInfo.PipelineType = pDesc->PipelineType;

            RefCntAutoPtr<IPipelineState> pUnpackedPSO;
            pDearchiver->UnpackPipelineState(UnpackInfo, &pUnpackedPSO);
            ASSERT_NE(pUnpackedPSO, nullptr);
            EXPECT_EQ(pUnpackedPSO->GetStatus(), PIPELINE_STATE_STATUS_READY);
        }
    }
}


TEST(ArchiveTest, WGSLResourceAndSpecializationNames)
{
    GPUTestingEnvironment* pEnv    = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice = pEnv->GetDevice();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice())
        GTEST_SKIP() << "WGSL name preservation requires WebGPU";

    IArchiverFactory* pArchiverFactory = pEnv->GetArchiverFactory();
    if (pArchiverFactory == nullptr)
        GTEST_SKIP() << "Archiver library is not loaded";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;
    IDeviceContext*                    pContext   = pEnv->GetDeviceContext();
    ISwapChain*                        pSwapChain = pEnv->GetSwapChain();
    RefCntAutoPtr<ITestingSwapChain>   pTestingSwapChain{pSwapChain, IID_TestingSwapChain};
    ASSERT_NE(pTestingSwapChain, nullptr);

    ComputeShaderReference(pSwapChain);
    pContext->Flush();
    pContext->InvalidateState();

    SerializationDeviceCreateInfo       SerDeviceCI;
    RefCntAutoPtr<ISerializationDevice> pSerializationDevice;
    pArchiverFactory->CreateSerializationDevice(SerDeviceCI, &pSerializationDevice);
    ASSERT_NE(pSerializationDevice, nullptr);

    // All four application-facing names shadow WGSL predeclared types and are
    // renamed by Tint. Defaults intentionally produce a different image.
    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc           = {"WGSL archive names - CS", SHADER_TYPE_COMPUTE};
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_WGSL;
    ShaderCI.EntryPoint     = "main";
    ShaderCI.Source         = R"(
@group(0) @binding(4) var texture_2d: texture_storage_2d<rgba8unorm, write>;
override vec4f: f32 = -1.0;
override vec3f: f32 = -1.0;
@id(65535) override texture_storage_2d_array: f32 = -1.0;
@compute @workgroup_size(16, 16) fn main(@builtin(global_invocation_id) id: vec3u) {
    if (any(id.xy >= textureDimensions(texture_2d))) { return; }
    let uv = vec2<f32>(id.xy % vec2u(256u)) / 256.0;
    textureStore(texture_2d, id.xy, vec4<f32>(uv.x * vec4f, uv.y * vec3f, uv.x * texture_storage_2d_array, 1.0));
}
)";
    RefCntAutoPtr<IShader> pSerializedCS;
    pSerializationDevice->CreateShader(ShaderCI, ShaderArchiveInfo{ARCHIVE_DEVICE_DATA_FLAG_WEBGPU}, &pSerializedCS);
    ASSERT_NE(pSerializedCS, nullptr);

    const float                  One          = 1.0f;
    const float                  Zero         = 0.0f;
    const SpecializationConstant SpecConsts[] = {
        {"vec4f", SHADER_TYPE_COMPUTE, sizeof(One), &One},
        {"vec3f", SHADER_TYPE_COMPUTE, sizeof(One), &One},
        {"texture_storage_2d_array", SHADER_TYPE_COMPUTE, sizeof(Zero), &Zero},
    };

    for (Uint32 Pass = 0; Pass < 3; ++Pass)
    {
        SCOPED_TRACE(Pass);
        ComputePipelineStateCreateInfo PsoCI;
        PsoCI.PSODesc.Name               = "WGSL archive names - PSO";
        PsoCI.PSODesc.PipelineType       = PIPELINE_TYPE_COMPUTE;
        PsoCI.pCS                        = pSerializedCS;
        PsoCI.NumSpecializationConstants = _countof(SpecConsts);
        PsoCI.pSpecializationConstants   = SpecConsts;
        PipelineStateArchiveInfo ArchiveInfo;
        ArchiveInfo.DeviceFlags = ARCHIVE_DEVICE_DATA_FLAG_WEBGPU;

        RefCntAutoPtr<IPipelineState> pSerializedPSO;
        pSerializationDevice->CreateComputePipelineState(PsoCI, ArchiveInfo, &pSerializedPSO);
        ASSERT_NE(pSerializedPSO, nullptr);
        RefCntAutoPtr<IArchiver> pArchiver;
        pArchiverFactory->CreateArchiver(pSerializationDevice, &pArchiver);
        ASSERT_NE(pArchiver, nullptr);
        ASSERT_TRUE(pArchiver->AddPipelineState(pSerializedPSO));
        RefCntAutoPtr<IDataBlob> pArchive;
        pArchiver->SerializeToBlob(ContentVersion, &pArchive);
        ASSERT_NE(pArchive, nullptr);

        RefCntAutoPtr<IDearchiver> pDearchiver;
        DearchiverCreateInfo       DearchiverCI;
        pDevice->GetEngineFactory()->CreateDearchiver(DearchiverCI, &pDearchiver);
        ASSERT_NE(pDearchiver, nullptr);
        ASSERT_TRUE(pDearchiver->LoadArchive(pArchive, ContentVersion));
        PipelineStateUnpackInfo UnpackInfo;
        UnpackInfo.pDevice      = pDevice;
        UnpackInfo.Name         = PsoCI.PSODesc.Name;
        UnpackInfo.PipelineType = PIPELINE_TYPE_COMPUTE;
        RefCntAutoPtr<IPipelineState> pPSO;
        pDearchiver->UnpackPipelineState(UnpackInfo, &pPSO);
        ASSERT_NE(pPSO, nullptr);
        ASSERT_EQ(pPSO->GetStatus(), PIPELINE_STATE_STATUS_READY);

        IShaderResourceVariable* pOutput = pPSO->GetStaticVariableByName(SHADER_TYPE_COMPUTE, "texture_2d");
        ASSERT_NE(pOutput, nullptr);
        pOutput->Set(pTestingSwapChain->GetCurrentBackBufferUAV());
        RefCntAutoPtr<IShaderResourceBinding> pSRB;
        pPSO->CreateShaderResourceBinding(&pSRB, true);
        ASSERT_NE(pSRB, nullptr);
        pContext->SetPipelineState(pPSO);
        pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DispatchComputeAttribs Dispatch;
        Dispatch.ThreadGroupCountX = (pSwapChain->GetDesc().Width + 15) / 16;
        Dispatch.ThreadGroupCountY = (pSwapChain->GetDesc().Height + 15) / 16;
        pContext->DispatchCompute(Dispatch);
        pSwapChain->Present();

        // Re-archive the generated WGSL to verify that another rewrite retains
        // the original names instead of replacing them with Tint's identifiers.
        if (Pass < 2)
        {
            RefCntAutoPtr<ISerializedPipelineState> pSerialized{pSerializedPSO, IID_SerializedPipelineState};
            ASSERT_NE(pSerialized, nullptr);
            ShaderCreateInfo PatchedCI = pSerialized->GetPatchedShaderCreateInfo(ARCHIVE_DEVICE_DATA_FLAG_WEBGPU, 0);
            pSerializedCS.Release();
            pSerializationDevice->CreateShader(PatchedCI, ShaderArchiveInfo{ARCHIVE_DEVICE_DATA_FLAG_WEBGPU}, &pSerializedCS);
            ASSERT_NE(pSerializedCS, nullptr);
        }
    }
}

} // namespace
